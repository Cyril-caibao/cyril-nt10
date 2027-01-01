/* compat_ob.c — NT10 object manager core (selective ReactOS ob port).
 *
 * Real managed object headers, type objects, reference counting, named
 * object namespace (root "\"), handle table, handle duplication and
 * ObQueryNameString.  Unmanaged legacy pointers remain accepted by the
 * reference/handle APIs so existing NT10 compat modules keep working.
 */
#include "nt10.h"
#include "compat_abi.h"

#define EXPORT __declspec(dllexport)
#ifndef NULL
#define NULL ((void *)0)
#endif
#define STATUS_SUCCESS                0u
#define STATUS_INVALID_PARAMETER      0xC000000Du
#define STATUS_INVALID_HANDLE         0xC0000008u
#define STATUS_OBJECT_NAME_NOT_FOUND  0xC0000034u
#define STATUS_NOT_IMPLEMENTED        0xC0000002u
#pragma code_seg("PAGEHDLS")

#define OB_HEADER_MAGIC 0x4F424A31u   /* "OBJ1" */
#define OB_TYPE_MAGIC   0x4F425431u   /* "OBT1" */
#define OB_HANDLE_BASE  0x6B000000ULL
#define OB_MAX_HANDLES  256
#define OB_MAX_PATH     512           /* bytes, incl. NUL */
#define STATUS_OBJECT_NAME_COLLISION 0xC0000035u
#define STATUS_OBJECT_TYPE_MISMATCH  0xC0000024u
#define STATUS_INSUFFICIENT_RESOURCES 0xC000009Au
#define STATUS_INFO_LENGTH_MISMATCH  0xC0000004u

typedef struct OB_TYPE {
    u32 magic;
    u32 index;
    WCHAR name[48];
    u32 name_len;
    u32 pad;
} OB_TYPE;

typedef struct OB_PUBLIC_ATTRIBUTES {
    u32 Length;
    u32 pad0;
    u64 RootDirectory;
    UNICODE_STRING *ObjectName;
    u32 Attributes;
    u32 pad1;
    void *SecurityDescriptor;
    void *SecurityQualityOfService;
} OB_PUBLIC_ATTRIBUTES;

typedef struct OB_HEADER {
    u32 magic;
    u32 flags;
    OB_TYPE *type;
    volatile i64 refs;
    u32 handle_count;
    u32 pad;
    u32 name_len;       /* bytes, full path without terminating NUL */
    u32 name_max;
    WCHAR *name_buf;    /* full object path, e.g. \Device\Foo */
    struct OB_HEADER *global_next;
    u64 reserved1;
    u64 reserved2;
} OB_HEADER;

#define OB_BODY_OFFSET ((u32)((sizeof(OB_HEADER) + 15) & ~(u64)15))

typedef struct OB_HANDLE_ENTRY {
    u8 used;
    u8 pad[7];
    void *obj;
    u32 access;
    u32 attributes;
} OB_HANDLE_ENTRY;

static OB_HEADER *g_ob_global_list;
static OB_TYPE *g_ob_default_type;
static OB_HANDLE_ENTRY g_ob_handles[OB_MAX_HANDLES];
static u32 g_ob_type_index = 1;

static inline u64 ob_irq_save(void)
{
    u64 f;
    __asm__ __volatile__("pushfq; popq %0; cli" : "=r"(f) :: "memory");
    return f;
}
static inline void ob_irq_restore(u64 f)
{
    __asm__ __volatile__("pushq %0; popfq" :: "r"(f) : "memory");
}
static WCHAR ob_upper(WCHAR c)
{
    if (c >= 'a' && c <= 'z') return (WCHAR)(c - 'a' + 'A');
    return c;
}
static int ob_wcs_eq(const WCHAR *a, u32 alen, const WCHAR *b, u32 blen, int ci)
{
    u32 i, n;
    if (alen != blen) return 0;
    n = alen / 2;
    for (i = 0; i < n; i++) {
        WCHAR ca = a[i], cb = b[i];
        if (ci) { ca = ob_upper(ca); cb = ob_upper(cb); }
        if (ca != cb) return 0;
    }
    return 1;
}
static OB_HEADER *ob_header_of(const void *obj)
{
    OB_HEADER *h;
    if (!obj) return NULL;
    for (h = g_ob_global_list; h; h = h->global_next) {
        if ((u8 *)h + OB_BODY_OFFSET == (const u8 *)obj && h->magic == OB_HEADER_MAGIC)
            return h;
    }
    return NULL;
}
static OB_HEADER *ob_header_of_fast(const void *obj)
{
    OB_HEADER *h;
    u64 f = ob_irq_save();
    h = ob_header_of(obj);
    ob_irq_restore(f);
    return h;
}
static OB_TYPE *ob_default_type(void)
{
    if (!g_ob_default_type) {
        OB_TYPE *t = (OB_TYPE *)kmalloc(sizeof(OB_TYPE));
        UNICODE_STRING n;
        static WCHAR dn[] = {'N','t','1','0','D','e','f','a','u','l','t'};
        if (!t) return NULL;
        memset(t, 0, sizeof(*t));
        t->magic = OB_TYPE_MAGIC;
        t->index = g_ob_type_index++;
        n.Length = (USHORT)(sizeof(dn));
        n.MaximumLength = n.Length;
        n.Buffer = dn;
        t->name_len = n.Length;
        for (u32 i = 0; i < n.Length / 2 && i < 47; i++) t->name[i] = dn[i];
        g_ob_default_type = t;
    }
    return g_ob_default_type;
}
static OB_HEADER *ob_find_by_path_locked(const WCHAR *path, u32 len, OB_TYPE *type, int ci)
{
    OB_HEADER *h;
    for (h = g_ob_global_list; h; h = h->global_next) {
        if (type && h->type != type) continue;
        if (ob_wcs_eq(h->name_buf, h->name_len, path, len, ci)) return h;
    }
    return NULL;
}
static int ob_build_full_path_locked(void *root_handle, UNICODE_STRING *name,
                                     WCHAR **out_buf, u32 *out_len)
{
    u32 prefix_len = 0, need, i;
    const WCHAR *prefix = NULL;
    WCHAR *buf;
    OB_HANDLE_ENTRY *re = NULL;

    if (!name || !name->Buffer || !name->Length || (name->Length & 1)) return 0;
    if (name->Length > OB_MAX_PATH - 4) return 0;

    if (name->Buffer[0] == '\\') {
        prefix_len = 0;
    } else if (root_handle) {
        u64 idx;
        if ((u64)root_handle < OB_HANDLE_BASE) return 0;
        idx = ((u64)root_handle - OB_HANDLE_BASE) / 4;
        if ((((u64)root_handle - OB_HANDLE_BASE) % 4) || idx >= OB_MAX_HANDLES) return 0;
        re = &g_ob_handles[idx];
        if (!re->used) return 0;
        {
            OB_HEADER *rh = ob_header_of(re->obj);
            if (rh && rh->name_buf) { prefix = rh->name_buf; prefix_len = rh->name_len; }
            else return 0;
        }
    } else {
        static const WCHAR slash[1] = {'\\'};
        prefix = slash;
        prefix_len = 2;
    }

    need = prefix_len + (prefix_len && name->Buffer[0] != '\\' ? 2 : 0) + name->Length + 2;
    if (need > OB_MAX_PATH) return 0;
    buf = (WCHAR *)kmalloc(need);
    if (!buf) return 0;
    for (i = 0; i < prefix_len / 2; i++) buf[i] = prefix[i];
    i = prefix_len / 2;
    if (prefix_len && name->Buffer[0] != '\\') buf[i++] = '\\';
    for (u32 j = 0; j < name->Length / 2; j++) buf[i + j] = name->Buffer[j];
    i += name->Length / 2;
    buf[i] = 0;
    *out_buf = buf;
    *out_len = (i * 2);
    return 1;
}

/* ---------------- object type objects ---------------- */
EXPORT u32 ObCreateObjectType(UNICODE_STRING *name, void *attr, void *ctx, void **out)
{
    OB_TYPE *t;
    u32 i;
    (void)attr; (void)ctx;
    if (!out) return STATUS_INVALID_PARAMETER;
    *out = NULL;
    if (!name || !name->Buffer || !name->Length) return STATUS_INVALID_PARAMETER;
    t = (OB_TYPE *)kmalloc(sizeof(OB_TYPE));
    if (!t) return STATUS_INSUFFICIENT_RESOURCES;
    memset(t, 0, sizeof(*t));
    t->magic = OB_TYPE_MAGIC;
    t->index = g_ob_type_index++;
    t->name_len = name->Length;
    for (i = 0; i < name->Length / 2 && i < 47; i++) t->name[i] = name->Buffer[i];
    *out = t;
    return STATUS_SUCCESS;
}
EXPORT u32 ObCreateObjectTypeEx(UNICODE_STRING *name, void *attr, u32 flags, void *ctx, void **out)
{
    (void)flags;
    return ObCreateObjectType(name, attr, ctx, out);
}
EXPORT void *ObGetObjectType(void *obj)
{
    OB_HEADER *h = ob_header_of_fast(obj);
    return h ? h->type : NULL;
}

/* ---------------- reference counting ---------------- */
static void ob_destroy_locked(OB_HEADER *h)
{
    OB_HEADER **pp = &g_ob_global_list;
    while (*pp) {
        if (*pp == h) { *pp = h->global_next; break; }
        pp = &(*pp)->global_next;
    }
    if (h->name_buf) kfree(h->name_buf);
    h->magic = 0;
    kfree(h);
}
EXPORT u64 ObReferenceObject(void *obj)
{
    OB_HEADER *h;
    u64 f = ob_irq_save();
    h = ob_header_of(obj);
    if (h) h->refs++;
    ob_irq_restore(f);
    return (u64)obj;
}
EXPORT void ObDereferenceObject(void *obj)
{
    OB_HEADER *h;
    u64 f = ob_irq_save();
    h = ob_header_of(obj);
    if (h) {
        if (--h->refs <= 0) ob_destroy_locked(h);
    }
    ob_irq_restore(f);
}
EXPORT u64 ObfReferenceObject(void *obj) { return ObReferenceObject(obj); }
EXPORT void ObfDereferenceObject(void *obj) { ObDereferenceObject(obj); }
EXPORT u64 ObfReferenceObjectWithTag(void *obj, u32 tag) { (void)tag; return ObReferenceObject(obj); }
EXPORT void ObfDereferenceObjectWithTag(void *obj, u32 tag) { (void)tag; ObDereferenceObject(obj); }
EXPORT void ObDereferenceObjectDeferDelete(void *obj) { ObDereferenceObject(obj); }
EXPORT void ObDereferenceObjectDeferDeleteWithTag(void *obj, u32 tag) { (void)tag; ObDereferenceObject(obj); }
EXPORT u64 ObReferenceObjectSafe(void *obj) { return ObReferenceObject(obj); }
EXPORT u64 ObReferenceObjectSafeWithTag(void *obj, u32 tag) { (void)tag; return ObReferenceObject(obj); }

/* ---------------- handle table ---------------- */
static int ob_handle_valid(u64 handle, u32 *idx_out)
{
    u64 idx;
    if (handle < OB_HANDLE_BASE) return 0;
    idx = (handle - OB_HANDLE_BASE) / 4;
    if ((handle - OB_HANDLE_BASE) % 4 || idx >= OB_MAX_HANDLES) return 0;
    if (!g_ob_handles[idx].used) return 0;
    if (idx_out) *idx_out = (u32)idx;
    return 1;
}
static u64 ob_handle_alloc_locked(void *obj, u32 access, u32 attrs, int add_ref)
{
    u32 i;
    for (i = 0; i < OB_MAX_HANDLES; i++) {
        if (!g_ob_handles[i].used) {
            OB_HEADER *h = ob_header_of(obj);
            g_ob_handles[i].used = 1;
            g_ob_handles[i].obj = obj;
            g_ob_handles[i].access = access;
            g_ob_handles[i].attributes = attrs;
            if (h) {
                if (add_ref) h->refs++;
                h->handle_count++;
            }
            return OB_HANDLE_BASE + (u64)i * 4;
        }
    }
    return 0;
}
EXPORT u32 ObInsertObject(void *obj, void *passed_state, u32 access, u32 bias,
                          void **new_obj, u64 *handle_out)
{
    u64 f, handle;
    (void)passed_state; (void)bias;
    if (!obj) return STATUS_INVALID_PARAMETER;
    f = ob_irq_save();
    handle = ob_handle_alloc_locked(obj, access, 0, 1);
    if (!handle) { ob_irq_restore(f); return STATUS_INSUFFICIENT_RESOURCES; }
    if (new_obj) {
        OB_HEADER *h = ob_header_of(obj);
        if (h) h->refs++;
        *new_obj = obj;
    }
    ob_irq_restore(f);
    if (handle_out) *handle_out = handle;
    return STATUS_SUCCESS;
}
EXPORT u32 ObReferenceObjectByHandle(void *handle, u32 access, void *type, u8 mode,
                                     void **obj, void *info)
{
    u32 idx = 0;
    OB_HANDLE_ENTRY *e;
    OB_HEADER *h;
    u64 f;
    (void)access; (void)mode;
    if (obj) *obj = NULL;
    f = ob_irq_save();
    if (!ob_handle_valid((u64)handle, &idx)) { ob_irq_restore(f); return STATUS_INVALID_HANDLE; }
    e = &g_ob_handles[idx];
    h = ob_header_of(e->obj);
    if (type && h && h->type != (OB_TYPE *)type) { ob_irq_restore(f); return STATUS_OBJECT_TYPE_MISMATCH; }
    if (h) h->refs++;
    if (obj) *obj = e->obj;
    if (info) {
        struct { u32 attrs; u32 granted; } *hi = (void *)info;
        hi->attrs = e->attributes;
        hi->granted = e->access;
    }
    ob_irq_restore(f);
    return STATUS_SUCCESS;
}
EXPORT u32 ObReferenceObjectByHandleWithTag(void *handle, u32 access, void *type, u8 mode,
                                            u32 tag, void **obj, void *info)
{
    (void)tag;
    return ObReferenceObjectByHandle(handle, access, type, mode, obj, info);
}
EXPORT u32 ObReferenceObjectByPointer(void *obj, u32 access, void *type, u8 mode)
{
    OB_HEADER *h;
    u64 f = ob_irq_save();
    (void)access; (void)mode;
    if (!obj) { ob_irq_restore(f); return STATUS_INVALID_PARAMETER; }
    h = ob_header_of(obj);
    if (h) {
        if (type && h->type != (OB_TYPE *)type) { ob_irq_restore(f); return STATUS_OBJECT_TYPE_MISMATCH; }
        h->refs++;
    }
    ob_irq_restore(f);
    return STATUS_SUCCESS;
}
EXPORT u32 ObReferenceObjectByPointerWithTag(void *obj, u32 access, void *type, u8 mode, u32 tag)
{
    (void)tag;
    return ObReferenceObjectByPointer(obj, access, type, mode);
}
EXPORT u32 ObCloseHandle(void *handle, u8 mode)
{
    u32 idx = 0;
    OB_HANDLE_ENTRY *e;
    OB_HEADER *h;
    int destroy = 0;
    u64 f;
    (void)mode;
    f = ob_irq_save();
    if (!ob_handle_valid((u64)handle, &idx)) { ob_irq_restore(f); return STATUS_INVALID_HANDLE; }
    e = &g_ob_handles[idx];
    h = ob_header_of(e->obj);
    if (h) {
        if (h->handle_count) h->handle_count--;
        if (--h->refs <= 0) destroy = 1;
    }
    e->used = 0; e->obj = NULL; e->access = 0; e->attributes = 0;
    if (destroy && h) ob_destroy_locked(h);
    ob_irq_restore(f);
    return STATUS_SUCCESS;
}
EXPORT u32 ObOpenObjectByPointer(void *obj, u32 handle_attrs, void *passed_state,
                                 u32 access_mask, void *type, u8 mode, u64 *handle_out)
{
    u64 f, handle;
    (void)passed_state; (void)mode;
    if (!obj || !handle_out) return STATUS_INVALID_PARAMETER;
    f = ob_irq_save();
    if (type) {
        OB_HEADER *h = ob_header_of(obj);
        if (h && h->type != (OB_TYPE *)type) { ob_irq_restore(f); return STATUS_OBJECT_TYPE_MISMATCH; }
    }
    handle = ob_handle_alloc_locked(obj, access_mask, handle_attrs, 1);
    ob_irq_restore(f);
    if (!handle) return STATUS_INSUFFICIENT_RESOURCES;
    *handle_out = handle;
    return STATUS_SUCCESS;
}
EXPORT u32 ObOpenObjectByPointerWithTag(void *obj, u32 attrs, void *passed_state,
                                        u32 access, void *type, u8 mode, u64 *handle_out, u32 tag)
{
    (void)tag;
    return ObOpenObjectByPointer(obj, attrs, passed_state, access, type, mode, handle_out);
}

/* ---------------- namespace lookup ---------------- */
static void *ob_lookup_path_locked(UNICODE_STRING *name, OB_TYPE *type, u32 *attrs_in, u32 *out_len)
{
    WCHAR *full = NULL;
    u32 full_len = 0;
    OB_HEADER *h = NULL;
    int ci = 1;
    if (!name || !name->Buffer || !name->Length) return NULL;
    if (attrs_in && *attrs_in & 0x40) ci = 1; /* OBJ_CASE_INSENSITIVE */
    /* Names in this simplified namespace are compared case-insensitively,
     * matching the usual Windows object directory default. */
    if (!ob_build_full_path_locked(0, name, &full, &full_len)) return NULL;
    h = ob_find_by_path_locked(full, full_len, type, ci);
    kfree(full);
    if (!h) return NULL;
    if (out_len) *out_len = h->name_len;
    return (u8 *)h + OB_BODY_OFFSET;
}
EXPORT u32 ObOpenObjectByName(void *attrib, void *type, u8 mode, void *passed_access_state,
                              u32 desired_access, void *parse_context, u64 *handle_out)
{
    OB_PUBLIC_ATTRIBUTES *oa = (OB_PUBLIC_ATTRIBUTES *)attrib;
    UNICODE_STRING full_name;
    WCHAR *full = NULL;
    u32 full_len = 0;
    void *obj;
    u64 f, handle;
    (void)mode; (void)passed_access_state; (void)parse_context;
    if (!attrib || !handle_out || !oa->ObjectName) return STATUS_INVALID_PARAMETER;
    *handle_out = 0;
    f = ob_irq_save();
    if (!ob_build_full_path_locked((void *)oa->RootDirectory, oa->ObjectName, &full, &full_len)) {
        ob_irq_restore(f);
        return STATUS_INVALID_PARAMETER;
    }
    {
        OB_HEADER *h = ob_find_by_path_locked(full, full_len, (OB_TYPE *)type, 1);
        kfree(full);
        if (!h) { ob_irq_restore(f); return STATUS_OBJECT_NAME_NOT_FOUND; }
        obj = (u8 *)h + OB_BODY_OFFSET;
        handle = ob_handle_alloc_locked(obj, desired_access, 0, 1);
    }
    ob_irq_restore(f);
    if (!handle) return STATUS_INSUFFICIENT_RESOURCES;
    *handle_out = handle;
    (void)full_name;
    return STATUS_SUCCESS;
}
EXPORT u32 ObOpenObjectByNameEx(void *attrib, void *type, u8 mode, void *passed_access_state,
                                u32 desired_access, void *parse_context, u32 flags, u64 *handle_out)
{
    (void)flags;
    return ObOpenObjectByName(attrib, type, mode, passed_access_state, desired_access,
                              parse_context, handle_out);
}
EXPORT u32 ObReferenceObjectByName(UNICODE_STRING *name, u32 attrs, void *passed_access_state,
                                   u32 desired_access, void *type, u8 mode, void *parse_context,
                                   void **out)
{
    void *obj;
    u64 f;
    (void)passed_access_state; (void)desired_access; (void)mode; (void)parse_context;
    if (out) *out = NULL;
    if (!name || !out) return STATUS_INVALID_PARAMETER;
    f = ob_irq_save();
    obj = ob_lookup_path_locked(name, (OB_TYPE *)type, &attrs, NULL);
    if (obj) {
        OB_HEADER *h = ob_header_of(obj);
        if (h) h->refs++;
    }
    ob_irq_restore(f);
    if (!obj) return STATUS_OBJECT_NAME_NOT_FOUND;
    *out = obj;
    return STATUS_SUCCESS;
}
EXPORT u32 ObDuplicateObject(void *src_proc, void *src_handle, void *tgt_proc,
                             void *tgt_handle_out, u32 access, u32 attrs, u32 options,
                             u8 prev_mode)
{
    u32 idx = 0;
    OB_HANDLE_ENTRY *src;
    u64 f, nh = 0;
    (void)src_proc; (void)tgt_proc; (void)options; (void)prev_mode;
    f = ob_irq_save();
    if (!ob_handle_valid((u64)src_handle, &idx)) { ob_irq_restore(f); return STATUS_INVALID_HANDLE; }
    src = &g_ob_handles[idx];
    nh = ob_handle_alloc_locked(src->obj, access ? access : src->access, attrs, 1);
    ob_irq_restore(f);
    if (!nh) return STATUS_INSUFFICIENT_RESOURCES;
    if (tgt_handle_out) *(u64 *)tgt_handle_out = nh;
    return STATUS_SUCCESS;
}
EXPORT u8 ObFindHandleForObject(void *proc, void *obj, void *type, void *info, void **out)
{
    u32 i;
    u64 f;
    (void)proc; (void)info;
    if (out) *out = NULL;
    f = ob_irq_save();
    for (i = 0; i < OB_MAX_HANDLES; i++) {
        if (!g_ob_handles[i].used || g_ob_handles[i].obj != obj) continue;
        if (type) {
            OB_HEADER *h = ob_header_of(obj);
            if (h && h->type != (OB_TYPE *)type) continue;
        }
        if (out) *out = (void *)(OB_HANDLE_BASE + (u64)i * 4);
        ob_irq_restore(f);
        return 1;
    }
    ob_irq_restore(f);
    return 0;
}

/* ---------------- object allocation / name query ---------------- */
EXPORT u32 ObCreateObject(u8 object_attributes_access_mode, void *type, void *attrib,
                          u8 access_mode, void *parse_context, u32 object_size,
                          u32 paged_charge, u32 nonpaged_charge, void **out)
{
    OB_PUBLIC_ATTRIBUTES *oa = (OB_PUBLIC_ATTRIBUTES *)attrib;
    OB_HEADER *h;
    WCHAR *full = NULL;
    u32 full_len = 0;
    u64 f;
    (void)object_attributes_access_mode; (void)access_mode; (void)parse_context;
    (void)paged_charge; (void)nonpaged_charge;
    if (!out) return STATUS_INVALID_PARAMETER;
    *out = NULL;
    if (!object_size) return STATUS_INVALID_PARAMETER;

    if (attrib && oa->ObjectName && oa->ObjectName->Length) {
        f = ob_irq_save();
        if (!ob_build_full_path_locked((void *)oa->RootDirectory, oa->ObjectName, &full, &full_len)) {
            ob_irq_restore(f);
            return STATUS_INVALID_PARAMETER;
        }
        if (ob_find_by_path_locked(full, full_len, NULL, 1)) {
            kfree(full);
            ob_irq_restore(f);
            return STATUS_OBJECT_NAME_COLLISION;
        }
        ob_irq_restore(f);
    }

    h = (OB_HEADER *)kmalloc(OB_BODY_OFFSET + object_size);
    if (!h) { if (full) kfree(full); return STATUS_INSUFFICIENT_RESOURCES; }
    memset(h, 0, OB_BODY_OFFSET + object_size);
    h->magic = OB_HEADER_MAGIC;
    h->type = type ? (OB_TYPE *)type : ob_default_type();
    h->refs = 1;
    h->name_buf = full;
    h->name_len = full_len;
    h->name_max = full_len;

    f = ob_irq_save();
    if (full && ob_find_by_path_locked(full, full_len, NULL, 1)) {
        ob_irq_restore(f);
        kfree(full);
        kfree(h);
        return STATUS_OBJECT_NAME_COLLISION;
    }
    h->global_next = g_ob_global_list;
    g_ob_global_list = h;
    ob_irq_restore(f);
    *out = (u8 *)h + OB_BODY_OFFSET;
    return STATUS_SUCCESS;
}
EXPORT u32 ObQueryNameString(void *obj, void *name_info, u32 len, u32 *ret_len)
{
    OB_HEADER *h = ob_header_of_fast(obj);
    u32 nlen = h ? h->name_len : 0;
    u32 need = 16 + nlen + 2;
    if (ret_len) *ret_len = need;
    if (!name_info || len < need) return STATUS_INFO_LENGTH_MISMATCH;
    memset(name_info, 0, 16 + nlen + 2);
    {
        UNICODE_STRING *us = (UNICODE_STRING *)name_info;
        us->Length = (USHORT)nlen;
        us->MaximumLength = (USHORT)(nlen + 2);
        us->Buffer = (WCHAR *)((u8 *)name_info + 16);
        if (nlen && h && h->name_buf)
            for (u32 i = 0; i < nlen / 2; i++) us->Buffer[i] = h->name_buf[i];
        us->Buffer[nlen / 2] = 0;
    }
    return STATUS_SUCCESS;
}
EXPORT u32 ObQueryNameInfo(void *obj, void *info)
{
    OB_HEADER *h = ob_header_of_fast(obj);
    if (info) {
        memset(info, 0, 16);
        if (h) *(u32 *)info = h->name_len;
    }
    return STATUS_SUCCESS;
}
EXPORT u32 ObQueryObjectAuditingByHandle(void *h, u8 *generate_on_close)
{
    u32 idx = 0;
    if (generate_on_close) *generate_on_close = 0;
    return ob_handle_valid((u64)h, &idx) ? STATUS_SUCCESS : STATUS_INVALID_HANDLE;
}
EXPORT u8 ObIsKernelHandle(void *handle, u8 mode)
{
    (void)mode;
    return (u64)handle >= 0x10000;
}
EXPORT u32 ObGetFilterVersion(void) { return 1; }
EXPORT void ObSetHandleAttributes(void *handle, void *attrs, u8 mode)
{
    (void)handle; (void)attrs; (void)mode;
}
EXPORT void ObMakeTemporaryObject(void *obj) { (void)obj; }
EXPORT u64 ObGetObjectSecurity(void *obj, void **sd, u64 *a3)
{
    (void)obj; (void)a3;
    if (sd) *sd = 0;
    return STATUS_NOT_IMPLEMENTED;
}
EXPORT u64 ObReleaseObjectSecurity(void *sd, u64 a2) { (void)sd; (void)a2; return 0; }
EXPORT u64 ObReferenceSecurityDescriptor(void *sd, u32 tag) { (void)tag; return (u64)sd; }
EXPORT u64 ObDereferenceSecurityDescriptor(void *sd, u32 tag) { (void)sd; (void)tag; return 0; }
EXPORT u64 ObAssignSecurity(void *sd, void *obj, void *type) { (void)sd; (void)obj; (void)type; return STATUS_NOT_IMPLEMENTED; }
EXPORT u64 ObCheckObjectAccess(void *obj, void *ctx, u8 a3, u8 a4, void **a5)
{ (void)obj; (void)ctx; (void)a3; (void)a4; if (a5) *a5 = 0; return STATUS_NOT_IMPLEMENTED; }
EXPORT u64 ObCheckCreateObjectAccess(void *obj, u32 a2, void *ctx, void *a4, u8 a5, void **a6)
{ (void)obj; (void)a2; (void)ctx; (void)a4; (void)a5; if (a6) *a6 = 0; return STATUS_NOT_IMPLEMENTED; }
EXPORT u64 ObDeleteCapturedInsertInfo(void *info) { (void)info; return 0; }
EXPORT u64 ObRegisterCallbacks(void *reg, void **handle) { (void)reg; if (handle) *handle = 0; return STATUS_NOT_IMPLEMENTED; }
EXPORT void ObUnRegisterCallbacks(void *handle) { (void)handle; }
EXPORT u64 ObWaitForSingleObject(void *handle, u32 ms, u8 alertable, u8 mode)
{ (void)handle; (void)ms; (void)alertable; (void)mode; return STATUS_NOT_IMPLEMENTED; }
EXPORT u64 ObWaitForMultipleObjects(u32 count, void *handles, u32 ms, u8 alertable, u8 mode, void *state)
{
    (void)count; (void)handles; (void)ms; (void)alertable; (void)mode; (void)state;
    return STATUS_NOT_IMPLEMENTED;
}

#pragma code_seg()
