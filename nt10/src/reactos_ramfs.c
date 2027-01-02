/* reactos_ramfs.c — built-in RAM file system driver for NT10, modeled on the
 * ReactOS file-system driver contract (DriverEntry -> IoCreateDevice ->
 * IoCreateSymbolicLink, IRP_MJ_* dispatch, FILE_OBJECT FsContext, cleanup /
 * close delete semantics, FILE_DIRECTORY_INFORMATION queries).
 * The volume is exposed as \Device\RamFs and \??\C:.
 */
#include "reactos_io.h"

#define EXPORT __declspec(dllexport)
extern void *memcpy(void *d, const void *s, u64 n);
extern void *memset(void *d, int c, u64 n);
extern void kfree(void *p);
extern u32 nt10_rootfs_entry_count(void);
extern int nt10_rootfs_get_entry(u32 idx, const char **name, u64 *size);

#define RF_MAX_NODES 2048
#define RF_NAME_MAX 64
#define STATUS_ACCESS_DENIED_RF 0xC0000022u
#define FILE_DELETE_ON_CLOSE_RF 0x00001000u

typedef struct _rf_node {
    int used;
    int is_dir;
    u32 id;
    u32 attrs;
    char name[RF_NAME_MAX];
    struct _rf_node *parent;
    u8 *payload;
    u64 size;
    u64 alloc;
    u32 owned;
    u32 refs;
    u32 delete_pending;
    u32 payload_kind;   /* 0 none, 1 python312.zip, 2 python312._pth */
} rf_node_t;

static rf_node_t g_rf_nodes[RF_MAX_NODES];
static rf_node_t *g_rf_root;
static u32 g_rf_next_id = 1;
static PDRIVER_OBJECT g_rf_drv;
static PDEVICE_OBJECT g_rf_dev;
static int g_rf_ready;

static u64 g_rf_pyzip;
static u64 g_rf_pyzip_sz;
static u64 g_rf_pypth;
static u64 g_rf_pypth_sz;
static const u8 *g_rf_tree;
static u64 g_rf_tree_sz;

static u64 g_rf_rz = 0;
static u64 g_rf_wz = 0;
static u64 g_rf_creates = 0;
static u64 g_rf_opens = 0;

#define RF_TIME0 0x01D0000000000000ULL

/* ------------------------------------------------------------------ */
/* tiny string helpers                                                */
/* ------------------------------------------------------------------ */
static u32 rf_len(const char *s)
{
    u32 n = 0;
    while (s && s[n]) n++;
    return n;
}

static int rf_eq(const char *a, const char *b)
{
    u32 i = 0;
    for (;; i++) {
        char ca = a[i], cb = b[i];
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca + 32);
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb + 32);
        if (ca != cb) return 0;
        if (!ca) return 1;
    }
}

static void rf_copy_low(char *dst, u32 cap, const char *src)
{
    u32 i = 0;
    if (!cap) return;
    for (; src && src[i] && i + 1 < cap; i++) {
        char c = src[i];
        if (c == '/') c = '\\';
        if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
        dst[i] = c;
    }
    dst[i] = 0;
}

static int rf_wild(const char *pat, u32 patlen, const char *s)
{
    u32 pi = 0, si = 0;
    u32 star = 0xFFFFFFFFu, mark = 0;
    while (s[si]) {
        if (pi < patlen && (pat[pi] == '?' || (pat[pi] | 32) == (s[si] | 32))) {
            pi++; si++;
        } else if (pi < patlen && pat[pi] == '*') {
            star = pi++; mark = si;
        } else if (star != 0xFFFFFFFFu) {
            pi = star + 1; si = ++mark;
        } else {
            return 0;
        }
    }
    while (pi < patlen && pat[pi] == '*') pi++;
    return pi == patlen;
}

static int rf_match_pattern(void *name, u32 namelen, const char *child)
{
    if (!name || namelen == 0) return 1;
    const char *p = (const char *)name;
    if (namelen == 1 && p[0] == '*') return 1;
    if (namelen == 3 && p[0] == '*' && p[1] == '.' && p[2] == '*') return 1;
    return rf_wild(p, namelen, child);
}

/* ------------------------------------------------------------------ */
/* node management                                                    */
/* ------------------------------------------------------------------ */
static rf_node_t *rf_node_alloc(rf_node_t *parent, const char *name, int is_dir)
{
    for (u32 i = 0; i < RF_MAX_NODES; i++) {
        rf_node_t *n = &g_rf_nodes[i];
        if (n->used) continue;
        memset(n, 0, sizeof(*n));
        n->used = 1;
        n->is_dir = is_dir ? 1 : 0;
        n->id = g_rf_next_id++;
        n->attrs = is_dir ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
        {
            u32 ni = 0;
            const char *ns = name ? name : "";
            for (; ns[ni] && ni + 1 < sizeof(n->name); ni++) {
                char c = ns[ni];
                if (c == '/') c = '\\';
                n->name[ni] = c;
            }
            n->name[ni] = 0;
        }
        n->parent = parent;
        return n;
    }
    return 0;
}

static rf_node_t *rf_find_child(rf_node_t *parent, const char *name)
{
    if (!parent || !name) return 0;
    for (u32 i = 0; i < RF_MAX_NODES; i++) {
        rf_node_t *n = &g_rf_nodes[i];
        if (!n->used || n->parent != parent) continue;
        if (rf_eq(n->name, name)) return n;
    }
    return 0;
}

static int rf_has_children(rf_node_t *n)
{
    for (u32 i = 0; i < RF_MAX_NODES; i++) {
        rf_node_t *c = &g_rf_nodes[i];
        if (c->used && c->parent == n) return 1;
    }
    return 0;
}

static void rf_node_free(rf_node_t *n)
{
    if (!n) return;
    if (n->owned && n->payload) kfree(n->payload);
    memset(n, 0, sizeof(*n));
}

static void rf_apply_payload(void)
{
    for (u32 i = 0; i < RF_MAX_NODES; i++) {
        rf_node_t *n = &g_rf_nodes[i];
        if (!n->used) continue;
        if (n->payload_kind == 1) {
            n->payload = (u8 *)g_rf_pyzip;
            n->size = g_rf_pyzip_sz;
            n->alloc = (n->size + 0xFFFULL) & ~0xFFFULL;
            n->owned = 0;
        } else if (n->payload_kind == 2) {
            n->payload = (u8 *)g_rf_pypth;
            n->size = g_rf_pypth_sz;
            n->alloc = (n->size + 0xFFFULL) & ~0xFFFULL;
            n->owned = 0;
        }
    }
}

/* Round-5: seed real files/dirs into the RAMFS from the NT10TR01 TLV tree
 * payload loaded by the UEFI loader (compat\tree.pak).  Each entry carries its
 * own data pointer inside the loaded blob; nodes are read-only (owned=0). */
static void rf_apply_tree(void)
{
    const u8 *p = g_rf_tree;
    u64 rem = g_rf_tree_sz, off = 0;
    u32 count, i;
    if (!p || rem < 16) return;
    if (p[0] != 'N' || p[1] != 'T' || p[2] != '1' || p[3] != '0' ||
        p[4] != 'T' || p[5] != 'R' || p[6] != '0' || p[7] != '1')
        return;
    count = (u32)p[8] | ((u32)p[9] << 8) | ((u32)p[10] << 16) | ((u32)p[11] << 24);
    off = 16;
    for (i = 0; i < count && off + 8 <= rem; i++) {
        u32 plen = (u32)p[off] | ((u32)p[off+1] << 8) | ((u32)p[off+2] << 16) | ((u32)p[off+3] << 24);
        u32 dlen = (u32)p[off+4] | ((u32)p[off+5] << 8) | ((u32)p[off+6] << 16) | ((u32)p[off+7] << 24);
        off += 8;
        if (!plen || plen > 250 || off + plen + dlen > rem) break;
        const char *path = (const char *)(p + off);
        const u8 *data = p + off + plen;
        off += plen + dlen;
        /* walk/create directory components */
        char comp[64];
        rf_node_t *cur = g_rf_root;
        u32 ci = 0, k, ok = 1;
        for (k = 0; k <= plen; k++) {
            char c = (k < plen) ? path[k] : 0;
            if (c == '/' || c == '\\' || c == 0) {
                if (ci == 0) continue;
                comp[ci] = 0; ci = 0;
                int last = (k >= plen);
                rf_node_t *child = rf_find_child(cur, comp);
                if (!child) {
                    child = rf_node_alloc(cur, comp, last ? 0 : 1);
                    if (!child) { ok = 0; break; }
                    if (!last) child->attrs = FILE_ATTRIBUTE_DIRECTORY;
                } else if (!last && !child->is_dir) { ok = 0; break; }
                cur = child;
            } else if (ci + 1 < sizeof(comp)) {
                comp[ci++] = c;
            }
        }
        if (ok && cur && !cur->is_dir) {
            cur->payload_kind = 0;
            cur->payload = (u8 *)data;
            cur->size = dlen;
            cur->alloc = (dlen + 0xFFFULL) & ~0xFFFULL;
            cur->owned = 0;
        }
    }
    kprintf("[ramfs] tree payload seeded entries=%u\n", count);
}

static rf_node_t *rf_seed_file(rf_node_t *dir, const char *name, u32 kind)
{
    rf_node_t *n = rf_node_alloc(dir, name, 0);
    if (n) n->payload_kind = kind;
    return n;
}

static void rf_seed(void)
{
    memset(g_rf_nodes, 0, sizeof(g_rf_nodes));
    g_rf_next_id = 1;
    g_rf_root = rf_node_alloc(0, "", 1);
    if (!g_rf_root) return;
    g_rf_root->attrs = FILE_ATTRIBUTE_DIRECTORY;
    rf_node_t *dir = rf_node_alloc(g_rf_root, "python312", 1);
    rf_node_t *tmp = rf_node_alloc(g_rf_root, "temp", 1);
    (void)tmp;
    rf_node_t *dirs[2];
    dirs[0] = g_rf_root;
    dirs[1] = dir;
    for (u32 d = 0; d < 2; d++) {
        rf_node_t *p = dirs[d];
        if (!p) continue;
        rf_seed_file(p, "python312.zip", 1);
        rf_seed_file(p, "python312._pth", 2);
        rf_seed_file(p, "python._pth", 2);
        rf_seed_file(p, "python.exe", 0);
        rf_seed_file(p, "python312.dll", 0);
        rf_seed_file(p, "python3.dll", 0);
        rf_seed_file(p, "vcruntime140.dll", 0);
        rf_seed_file(p, "vcruntime140_1.dll", 0);
        /* CPython extension modules preloaded via NT10PK01 pack: directory
         * entries let importlib FileFinder discover them; LoadLibraryExW is
         * hooked to return the mapped image base. */
        rf_seed_file(p, "_sqlite3.pyd", 0);
        rf_seed_file(p, "_ssl.pyd", 0);
        rf_seed_file(p, "_socket.pyd", 0);
        rf_seed_file(p, "select.pyd", 0);
        rf_seed_file(p, "_bz2.pyd", 0);
        rf_seed_file(p, "pyexpat.pyd", 0);
        rf_seed_file(p, "_hashlib.pyd", 0);
        rf_seed_file(p, "unicodedata.pyd", 0);
        rf_seed_file(p, "_ctypes.pyd", 0);
        rf_seed_file(p, "libffi-8.dll", 0);
        rf_seed_file(p, "sqlite3.dll", 0);
    }
    rf_apply_payload();
    rf_apply_tree();
}

/* normalize relative path and resolve existing node (NULL if not found) */
static rf_node_t *rf_resolve(const char *rel)
{
    if (!g_rf_root) return 0;
    if (!rel) return g_rf_root;
    char norm[260];
    rf_copy_low(norm, sizeof(norm), rel);
    /* trim leading/trailing backslashes */
    char *p = norm;
    while (*p == '\\') p++;
    u32 len = rf_len(p);
    while (len > 0 && p[len - 1] == '\\') p[--len] = 0;
    if (!len) return g_rf_root;
    rf_node_t *cur = g_rf_root;
    char comp[RF_NAME_MAX];
    while (*p) {
        u32 cl = 0;
        while (*p && *p != '\\') {
            if (cl + 1 < sizeof(comp)) comp[cl++] = *p;
            p++;
        }
        comp[cl] = 0;
        while (*p == '\\') p++;
        if (!comp[0] || (comp[0] == '.' && !comp[1])) continue;
        if (comp[0] == '.' && comp[1] == '.' && !comp[2]) {
            cur = cur->parent ? cur->parent : g_rf_root;
            continue;
        }
        rf_node_t *child = rf_find_child(cur, comp);
        if (!child) return 0;
        cur = child;
    }
    return cur;
}

/* find parent directory and last component; returns 1 if parent found */
static int rf_resolve_parent(const char *rel, rf_node_t **out_parent, char *base, u32 basecap)
{
    base[0] = 0;
    *out_parent = 0;
    if (!g_rf_root) return 0;
    char norm[260];
    rf_copy_low(norm, sizeof(norm), rel ? rel : "");
    char *p = norm;
    while (*p == '\\') p++;
    u32 len = rf_len(p);
    while (len > 0 && p[len - 1] == '\\') p[--len] = 0;
    if (!len) { *out_parent = g_rf_root; base[0] = 0; return 1; }
    rf_node_t *cur = g_rf_root;
    char last[RF_NAME_MAX];
    last[0] = 0;
    while (*p) {
        u32 cl = 0;
        while (*p && *p != '\\') {
            if (cl + 1 < sizeof(last)) last[cl++] = *p;
            p++;
        }
        last[cl] = 0;
        while (*p == '\\') p++;
        if (!*p) break; /* last component */
        if (!last[0] || (last[0] == '.' && !last[1])) continue;
        if (last[0] == '.' && last[1] == '.' && !last[2]) {
            cur = cur->parent ? cur->parent : g_rf_root;
            continue;
        }
        rf_node_t *child = rf_find_child(cur, last);
        if (!child) return 0;
        if (!child->is_dir) return 0;
        cur = child;
    }
    *out_parent = cur;
    rf_copy_low(base, basecap, last);
    return 1;
}

/* ------------------------------------------------------------------ */
/* helpers                                                            */
/* ------------------------------------------------------------------ */
static void rf_fo_rel(PFILE_OBJECT fo, char *out, u32 cap)
{
    out[0] = 0;
    if (!fo || !fo->NameBuffer) return;
    u32 i = 0;
    for (; fo->NameBuffer[i] && i + 1 < cap; i++) {
        u16 c = fo->NameBuffer[i];
        if (c >= 'A' && c <= 'Z') c = (u16)(c + 32);
        out[i] = (c == '/') ? '\\' : (char)c;
    }
    out[i] = 0;
}

static NTSTATUS rf_done(PIRP irp, NTSTATUS st, u64 info)
{
    irp->IoStatus.Status = st;
    irp->IoStatus.Information = info;
    IoCompleteRequest(irp, 0);
    return st;
}

static u64 rf_alloc_size(u64 size)
{
    return (size + 0xFFFULL) & ~0xFFFULL;
}

static rf_node_t *rf_fo_node(PFILE_OBJECT fo)
{
    return (fo && fo->FsContext) ? (rf_node_t *)fo->FsContext : 0;
}

/* ------------------------------------------------------------------ */
static NTSTATUS rf_dispatch_create(PDEVICE_OBJECT dev, PIRP irp)
{
    (void)dev;
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(irp);
    if (!sp || !sp->FileObject) return rf_done(irp, STATUS_INVALID_PARAMETER, 0);
    PFILE_OBJECT fo = sp->FileObject;
    char rel[240];
    rf_fo_rel(fo, rel, sizeof(rel));
    u32 access = sp->Parameters.Create.DesiredAccess;
    u32 share = sp->Parameters.Create.ShareAccess;
    u32 disp = sp->Parameters.Create.CreateDisposition;
    u32 opts = sp->Parameters.Create.Options;

    NTSTATUS sh = IoCheckShareAccess(access, share, fo, 0);
    if (!NT_SUCCESS(sh)) return rf_done(irp, sh, 0);

    /* root open */
    if (!rel[0]) {
        if (opts & FILE_NON_DIRECTORY_FILE) return rf_done(irp, STATUS_FILE_IS_A_DIRECTORY, 0);
        IoCheckShareAccess(access, share, fo, 1);
        IoSetShareAccess(access, share, fo, 0);
        fo->FsContext = g_rf_root;
        g_rf_root->refs++;
        g_rf_opens++;
        return rf_done(irp, STATUS_SUCCESS, FILE_OPENED);
    }

    rf_node_t *node = rf_resolve(rel);
    u32 info = FILE_OPENED;

    if (node) {
        /* existing object: disposition / option checks */
        if (node->is_dir && (opts & FILE_NON_DIRECTORY_FILE))
            return rf_done(irp, STATUS_FILE_IS_A_DIRECTORY, 0);
        if (!node->is_dir && (opts & FILE_DIRECTORY_FILE))
            return rf_done(irp, STATUS_NOT_A_DIRECTORY, 0);
        if (disp == FILE_CREATE)
            return rf_done(irp, STATUS_OBJECT_NAME_COLLISION, 0);
        if (disp == FILE_SUPERSEDE || disp == FILE_OVERWRITE || disp == FILE_OVERWRITE_IF) {
            if (node->is_dir)
                return rf_done(irp, STATUS_FILE_IS_A_DIRECTORY, 0);
            if (node->payload && !node->owned)
                return rf_done(irp, STATUS_ACCESS_DENIED_RF, 0);
            if (node->owned && node->payload) { kfree(node->payload); node->payload = 0; }
            node->size = 0;
            node->alloc = 0;
            node->owned = 0;
            info = (disp == FILE_SUPERSEDE) ? FILE_SUPERSEDED : FILE_OVERWRITTEN;
        }
        if (node->delete_pending) return rf_done(irp, STATUS_ACCESS_DENIED_RF, 0);
        if (!NT_SUCCESS(IoCheckShareAccess(access, share, fo, 1))) {
            /* should not happen because pre-check without self already succeeded */
            return rf_done(irp, STATUS_SHARING_VIOLATION, 0);
        }
        IoSetShareAccess(access, share, fo, 0);
        fo->FsContext = node;
        node->refs++;
        if (opts & FILE_DELETE_ON_CLOSE_RF) node->delete_pending = 1;
        if (info == FILE_OPENED) g_rf_opens++; else g_rf_creates++;
        return rf_done(irp, STATUS_SUCCESS, info);
    }

    /* object does not exist */
    if (disp == FILE_OPEN || disp == FILE_OVERWRITE)
        return rf_done(irp, STATUS_OBJECT_NAME_NOT_FOUND, 0);

    rf_node_t *parent = 0;
    char base[RF_NAME_MAX];
    if (!rf_resolve_parent(rel, &parent, base, sizeof(base)) || !parent || !parent->is_dir)
        return rf_done(irp, STATUS_OBJECT_PATH_NOT_FOUND, 0);
    if (!base[0]) return rf_done(irp, STATUS_OBJECT_NAME_INVALID, 0);
    if (rf_find_child(parent, base)) return rf_done(irp, STATUS_OBJECT_NAME_COLLISION, 0);

    int want_dir = (opts & FILE_DIRECTORY_FILE) ? 1 : 0;
    rf_node_t *nn = rf_node_alloc(parent, base, want_dir);
    if (!nn) return rf_done(irp, STATUS_INSUFFICIENT_RESOURCES, 0);
    if (want_dir) nn->attrs = FILE_ATTRIBUTE_DIRECTORY;
    else nn->attrs = FILE_ATTRIBUTE_NORMAL;
    IoCheckShareAccess(access, share, fo, 1);
    IoSetShareAccess(access, share, fo, 0);
    fo->FsContext = nn;
    nn->refs++;
    if (opts & FILE_DELETE_ON_CLOSE_RF) nn->delete_pending = 1;
    g_rf_creates++;
    return rf_done(irp, STATUS_SUCCESS, FILE_CREATED);
}

static NTSTATUS rf_dispatch_read(PDEVICE_OBJECT dev, PIRP irp)
{
    (void)dev;
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(irp);
    PFILE_OBJECT fo = sp ? sp->FileObject : 0;
    rf_node_t *n = rf_fo_node(fo);
    if (!n) return rf_done(irp, STATUS_INVALID_HANDLE, 0);
    if (n->is_dir) return rf_done(irp, STATUS_FILE_IS_A_DIRECTORY, 0);
    u32 len = sp->Parameters.Read.Length;
    i64 off = sp->Parameters.Read.ByteOffset;
    if (off < 0) off = fo->CurrentByteOffset;
    u8 *buf = (u8 *)irp->UserBuffer;
    u64 done = 0;
    if (len && buf && (u64)off < n->size) {
        done = len;
        if (done > n->size - (u64)off) done = n->size - (u64)off;
        memcpy(buf, n->payload + (u64)off, done);
    }
    g_rf_rz += done;
    return rf_done(irp, STATUS_SUCCESS, done);
}

static NTSTATUS rf_dispatch_write(PDEVICE_OBJECT dev, PIRP irp)
{
    (void)dev;
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(irp);
    PFILE_OBJECT fo = sp ? sp->FileObject : 0;
    rf_node_t *n = rf_fo_node(fo);
    if (!n) return rf_done(irp, STATUS_INVALID_HANDLE, 0);
    if (n->is_dir) return rf_done(irp, STATUS_FILE_IS_A_DIRECTORY, 0);
    u32 len = sp->Parameters.Write.Length;
    i64 off = sp->Parameters.Write.ByteOffset;
    if (off < 0) off = fo->CurrentByteOffset;
    u8 *buf = (u8 *)irp->UserBuffer;
    if (len == 0) return rf_done(irp, STATUS_SUCCESS, 0);
    if (!buf) return rf_done(irp, STATUS_INVALID_PARAMETER, 0);
    if (n->payload && !n->owned) return rf_done(irp, STATUS_ACCESS_DENIED_RF, 0);
    u64 end = (u64)off + len;
    if (end > 64ULL * 1024 * 1024) return rf_done(irp, STATUS_DISK_FULL, 0);
    if (end > n->size) {
        u64 new_alloc = rf_alloc_size(end);
        u8 *nb = (u8 *)kmalloc(new_alloc);
        if (!nb) return rf_done(irp, STATUS_INSUFFICIENT_RESOURCES, 0);
        memset(nb, 0, new_alloc);
        if (n->payload && n->size) memcpy(nb, n->payload, n->size);
        if (n->owned && n->payload) kfree(n->payload);
        n->payload = nb;
        n->owned = 1;
        n->alloc = new_alloc;
        n->size = end;
    }
    memcpy(n->payload + (u64)off, buf, len);
    if ((u64)off > 0 && end > n->size) n->size = end;
    if (end > n->size) n->size = end;
    g_rf_wz += len;
    return rf_done(irp, STATUS_SUCCESS, len);
}

static NTSTATUS rf_truncate(rf_node_t *n, u64 newsize)
{
    if (!n) return STATUS_INVALID_HANDLE;
    if (n->is_dir) return STATUS_FILE_IS_A_DIRECTORY;
    if (n->payload && !n->owned) {
        if (newsize == n->size) return STATUS_SUCCESS;
        return STATUS_ACCESS_DENIED_RF;
    }
    if (newsize > n->size) {
        u64 na = rf_alloc_size(newsize);
        u8 *nb = (u8 *)kmalloc(na);
        if (!nb) return STATUS_INSUFFICIENT_RESOURCES;
        memset(nb, 0, na);
        if (n->payload && n->size) memcpy(nb, n->payload, n->size);
        if (n->owned && n->payload) kfree(n->payload);
        n->payload = nb;
        n->owned = 1;
        n->alloc = na;
        n->size = newsize;
        return STATUS_SUCCESS;
    }
    n->size = newsize;
    if (n->owned) n->alloc = rf_alloc_size(newsize);
    return STATUS_SUCCESS;
}

static void rf_fill_basic(u8 *out, rf_node_t *n, PFILE_OBJECT fo)
{
    memset(out, 0, 40);
    *(u64 *)(out + 0) = RF_TIME0;
    *(u64 *)(out + 8) = RF_TIME0;
    *(u64 *)(out + 16) = RF_TIME0;
    *(u64 *)(out + 24) = RF_TIME0;
    *(u32 *)(out + 32) = n->attrs;
    (void)fo;
}

static NTSTATUS rf_query_information(PDEVICE_OBJECT dev, PIRP irp)
{
    (void)dev;
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(irp);
    u32 cls = sp->Parameters.QueryFile.FileInformationClass;
    u32 len = sp->Parameters.QueryFile.Length;
    PFILE_OBJECT fo = sp->FileObject;
    rf_node_t *n = rf_fo_node(fo);
    u8 *out = (u8 *)irp->UserBuffer;
    if (!n) return rf_done(irp, STATUS_INVALID_HANDLE, 0);
    if (!out) return rf_done(irp, STATUS_INVALID_PARAMETER, 0);
    switch (cls) {
    case FileBasicInformation:
        if (len < 40) return rf_done(irp, STATUS_INFO_LENGTH_MISMATCH, 0);
        rf_fill_basic(out, n, fo);
        return rf_done(irp, STATUS_SUCCESS, 40);
    case FileStandardInformation:
        if (len < 24) return rf_done(irp, STATUS_INFO_LENGTH_MISMATCH, 0);
        memset(out, 0, 24);
        *(u64 *)(out + 0) = n->alloc;
        *(u64 *)(out + 8) = n->size;
        *(u32 *)(out + 16) = 1;
        *(u8 *)(out + 20) = (u8)(fo && fo->DeletePending ? 1 : (n->delete_pending ? 1 : 0));
        *(u8 *)(out + 21) = (u8)(n->is_dir ? 1 : 0);
        return rf_done(irp, STATUS_SUCCESS, 24);
    case FileInternalInformation:
        if (len < 8) return rf_done(irp, STATUS_INFO_LENGTH_MISMATCH, 0);
        *(u64 *)out = n->id;
        return rf_done(irp, STATUS_SUCCESS, 8);
    case FileEaInformation:
        if (len < 4) return rf_done(irp, STATUS_INFO_LENGTH_MISMATCH, 0);
        *(u32 *)out = 0;
        return rf_done(irp, STATUS_SUCCESS, 4);
    case FileAccessInformation:
        if (len < 4) return rf_done(irp, STATUS_INFO_LENGTH_MISMATCH, 0);
        *(u32 *)out = (u32)((fo ? (fo->ReadAccess ? 1 : 0) : 0) | (fo && fo->WriteAccess ? 2 : 0) | (fo && fo->DeleteAccess ? 0x10000 : 0));
        return rf_done(irp, STATUS_SUCCESS, 4);
    case FileModeInformation:
        if (len < 4) return rf_done(irp, STATUS_INFO_LENGTH_MISMATCH, 0);
        *(u32 *)out = 0;
        return rf_done(irp, STATUS_SUCCESS, 4);
    case FileAlignmentInformation:
        if (len < 4) return rf_done(irp, STATUS_INFO_LENGTH_MISMATCH, 0);
        *(u32 *)out = 0;
        return rf_done(irp, STATUS_SUCCESS, 4);
    case FileNameInformation: {
        const char *pre = "\\Python312\\";
        char full[160];
        u32 p = 0;
        while (pre[p]) { full[p] = pre[p]; p++; }
        for (u32 i = 0; n->name[i] && p < 150; i++) full[p++] = n->name[i];
        u32 total = 4 + (p + 1) * 2;
        if (len < 4) return rf_done(irp, STATUS_INFO_LENGTH_MISMATCH, 0);
        *(u32 *)out = p * 2;
        if (len < total) {
            /* still return as much as fits, status BUFFER_TOO_SMALL */
            for (u32 i = 0; i < p && 4 + (i + 1) * 2 <= len; i++)
                *(u16 *)(out + 4 + (u64)i * 2) = (u16)(u8)full[i];
            return rf_done(irp, STATUS_BUFFER_TOO_SMALL, total);
        }
        for (u32 i = 0; i < p; i++) *(u16 *)(out + 4 + (u64)i * 2) = (u16)(u8)full[i];
        *(u16 *)(out + 4 + (u64)p * 2) = 0;
        return rf_done(irp, STATUS_SUCCESS, total);
    }
    case FilePositionInformation:
        if (len < 8) return rf_done(irp, STATUS_INFO_LENGTH_MISMATCH, 0);
        *(i64 *)out = fo->CurrentByteOffset;
        return rf_done(irp, STATUS_SUCCESS, 8);
    case FileAllInformation:
        if (len < 0x68) return rf_done(irp, STATUS_INFO_LENGTH_MISMATCH, 0);
        memset(out, 0, 0x68);
        *(u64 *)(out + 0) = RF_TIME0;
        *(u64 *)(out + 8) = RF_TIME0;
        *(u64 *)(out + 16) = RF_TIME0;
        *(u64 *)(out + 24) = RF_TIME0;
        *(u32 *)(out + 32) = n->attrs;
        *(u64 *)(out + 40) = n->alloc;
        *(u64 *)(out + 48) = n->size;
        *(u32 *)(out + 56) = 1;
        *(u8 *)(out + 60) = (u8)(fo && fo->DeletePending ? 1 : 0);
        *(u8 *)(out + 61) = (u8)(n->is_dir ? 1 : 0);
        *(u64 *)(out + 64) = n->id;
        *(u64 *)(out + 80) = (u64)fo->CurrentByteOffset;
        return rf_done(irp, STATUS_SUCCESS, 0x68);
    case 34: /* FileNetworkOpenInformation */
        if (len < 0x38) return rf_done(irp, STATUS_INFO_LENGTH_MISMATCH, 0);
        memset(out, 0, 0x38);
        *(u64 *)(out + 0) = RF_TIME0;
        *(u64 *)(out + 8) = RF_TIME0;
        *(u64 *)(out + 16) = RF_TIME0;
        *(u64 *)(out + 24) = RF_TIME0;
        *(u64 *)(out + 32) = n->alloc;
        *(u64 *)(out + 40) = n->size;
        *(u32 *)(out + 48) = n->attrs;
        return rf_done(irp, STATUS_SUCCESS, 0x38);
    case FileIdInformation:
        if (len < 24) return rf_done(irp, STATUS_INFO_LENGTH_MISMATCH, 0);
        memset(out, 0, 24);
        *(u64 *)(out + 0) = 0x1234ABCDULL;
        *(u64 *)(out + 8) = 0x1122334455667788ULL;
        *(u64 *)(out + 16) = n->id;
        return rf_done(irp, STATUS_SUCCESS, 24);
    default:
        return rf_done(irp, STATUS_NOT_SUPPORTED, 0);
    }
}

static NTSTATUS rf_set_information(PDEVICE_OBJECT dev, PIRP irp)
{
    (void)dev;
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(irp);
    u32 cls = sp->Parameters.SetFile.FileInformationClass;
    u32 len = sp->Parameters.SetFile.Length;
    PFILE_OBJECT fo = sp->FileObject;
    rf_node_t *n = rf_fo_node(fo);
    u8 *in = (u8 *)irp->UserBuffer;
    if (!n || !fo) return rf_done(irp, STATUS_INVALID_HANDLE, 0);
    switch (cls) {
    case FileBasicInformation:
        if (len < 40 || !in) return rf_done(irp, STATUS_INFO_LENGTH_MISMATCH, 0);
        if (*(u32 *)(in + 32)) {
            u32 a = *(u32 *)(in + 32);
            if (n->is_dir) a |= FILE_ATTRIBUTE_DIRECTORY;
            else a &= ~FILE_ATTRIBUTE_DIRECTORY;
            n->attrs = a;
        }
        return rf_done(irp, STATUS_SUCCESS, 0);
    case FilePositionInformation:
        if (len < 8 || !in) return rf_done(irp, STATUS_INFO_LENGTH_MISMATCH, 0);
        fo->CurrentByteOffset = *(i64 *)in;
        return rf_done(irp, STATUS_SUCCESS, 0);
    case FileEndOfFileInformation:
        if (len < 8 || !in) return rf_done(irp, STATUS_INFO_LENGTH_MISMATCH, 0);
        if (n->is_dir) return rf_done(irp, STATUS_FILE_IS_A_DIRECTORY, 0);
        {
            u64 newsz = *(u64 *)in;
            NTSTATUS st = rf_truncate(n, newsz);
            return rf_done(irp, st, 0);
        }
    case FileDispositionInformation:
        if (len < 1 || !in) return rf_done(irp, STATUS_INFO_LENGTH_MISMATCH, 0);
        {
            u8 del = (u8)(in[0] & 1);
            if (del) {
                if (n == g_rf_root) return rf_done(irp, STATUS_CANNOT_DELETE, 0);
                if (n->is_dir && rf_has_children(n)) return rf_done(irp, STATUS_DIRECTORY_NOT_EMPTY, 0);
            }
            fo->DeletePending = del;
            n->delete_pending = del;
            return rf_done(irp, STATUS_SUCCESS, 0);
        }
    default:
        return rf_done(irp, STATUS_NOT_SUPPORTED, 0);
    }
}

static NTSTATUS rf_query_volume(PDEVICE_OBJECT dev, PIRP irp)
{
    (void)dev;
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(irp);
    u32 cls = sp->Parameters.QueryVolume.FsInformationClass;
    u32 len = sp->Parameters.QueryVolume.Length;
    u8 *out = (u8 *)irp->UserBuffer;
    if (!out) return rf_done(irp, STATUS_INVALID_PARAMETER, 0);
    switch (cls) {
    case FileFsDeviceInformation:
        if (len < 8) return rf_done(irp, STATUS_INFO_LENGTH_MISMATCH, 0);
        *(u32 *)(out + 0) = FILE_DEVICE_DISK;
        *(u32 *)(out + 4) = 0;
        return rf_done(irp, STATUS_SUCCESS, 8);
    case FileFsVolumeInformation:
        if (len < 24) return rf_done(irp, STATUS_INFO_LENGTH_MISMATCH, 0);
        memset(out, 0, 24);
        *(u64 *)(out + 0) = RF_TIME0;
        *(u32 *)(out + 8) = 0x1234ABCDu;
        *(u32 *)(out + 12) = 0;
        *(u8 *)(out + 16) = 0;
        return rf_done(irp, STATUS_SUCCESS, 24);
    case FileFsSizeInformation:
        if (len < 24) return rf_done(irp, STATUS_INFO_LENGTH_MISMATCH, 0);
        *(u64 *)(out + 0) = 0x10000ULL;
        *(u64 *)(out + 8) = 0x8000ULL;
        *(u32 *)(out + 16) = 8;
        *(u32 *)(out + 20) = 512;
        return rf_done(irp, STATUS_SUCCESS, 24);
    case FileFsAttributeInformation: {
        static const char nm[] = "RAMFS";
        if (len < 12) return rf_done(irp, STATUS_INFO_LENGTH_MISMATCH, 0);
        memset(out, 0, 12);
        /* FILE_CASE_SENSITIVE_SEARCH | FILE_CASE_PRESERVED_NAMES | FILE_UNICODE_ON_DISK */
        *(u32 *)(out + 0) = 0x00000007u;
        *(u32 *)(out + 4) = 255;
        *(u32 *)(out + 8) = 10;
        if (len < 12 + 10) return rf_done(irp, STATUS_BUFFER_TOO_SMALL, 22);
        for (u32 i = 0; i < 5; i++) *(u16 *)(out + 12 + i * 2) = (u16)(u8)nm[i];
        return rf_done(irp, STATUS_SUCCESS, 22);
    }
    default:
        return rf_done(irp, STATUS_NOT_SUPPORTED, 0);
    }
}

/* ------------------------------------------------------------------ */
/* directory queries                                                  */
/* ------------------------------------------------------------------ */
static u32 rf_entry_header_size(u32 cls)
{
    switch (cls) {
    case FileDirectoryInformation: return 64;
    case FileFullDirectoryInformation: return 68;
    case FileBothDirectoryInformation: return 94;
    case FileNamesInformation: return 12;
    default: return 0;
    }
}

static void rf_fill_dir_entry(u8 *dst, rf_node_t *n, u32 cls)
{
    if (cls == FileNamesInformation) {
        u32 nl = rf_len(n->name);
        *(u32 *)(dst + 0) = 0;
        *(u32 *)(dst + 4) = n->id;
        *(u32 *)(dst + 8) = nl * 2;
        for (u32 i = 0; i < nl; i++) *(u16 *)(dst + 12 + i * 2) = (u16)(u8)n->name[i];
        return;
    }
    u32 hdr = rf_entry_header_size(cls);
    u32 nl = rf_len(n->name);
    *(u32 *)(dst + 0) = 0;
    *(u32 *)(dst + 4) = n->id;
    *(u64 *)(dst + 8) = RF_TIME0;
    *(u64 *)(dst + 16) = RF_TIME0;
    *(u64 *)(dst + 24) = RF_TIME0;
    *(u64 *)(dst + 32) = RF_TIME0;
    *(u64 *)(dst + 40) = n->is_dir ? 0 : n->size;
    *(u64 *)(dst + 48) = n->is_dir ? 0 : n->alloc;
    *(u32 *)(dst + 56) = n->attrs;
    *(u32 *)(dst + 60) = nl * 2;
    if (cls == FileFullDirectoryInformation || cls == FileBothDirectoryInformation)
        *(u32 *)(dst + 64) = 0; /* EaSize */
    if (cls == FileBothDirectoryInformation) {
        *(u8 *)(dst + 68) = 0; /* ShortNameLength */
        memset(dst + 70, 0, 24);
    }
    (void)hdr;
    u32 noff = (cls == FileBothDirectoryInformation) ? 94 : (cls == FileFullDirectoryInformation ? 68 : 64);
    for (u32 i = 0; i < nl; i++) *(u16 *)(dst + noff + i * 2) = (u16)(u8)n->name[i];
}

static NTSTATUS rf_directory_control(PDEVICE_OBJECT dev, PIRP irp)
{
    (void)dev;
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(irp);
    if (!sp || sp->MinorFunction != IRP_MN_QUERY_DIRECTORY)
        return rf_done(irp, STATUS_INVALID_DEVICE_REQUEST, 0);
    PFILE_OBJECT fo = sp->FileObject;
    rf_node_t *dir = rf_fo_node(fo);
    if (!dir) return rf_done(irp, STATUS_INVALID_HANDLE, 0);
    if (!dir->is_dir) return rf_done(irp, STATUS_NOT_A_DIRECTORY, 0);
    u32 cls = sp->Parameters.QueryDirectory.FileInformationClass;
    u32 len = sp->Parameters.QueryDirectory.Length;
    u8 *buf = (u8 *)irp->UserBuffer;
    if (!buf) return rf_done(irp, STATUS_INVALID_PARAMETER, 0);
    u32 hdr = rf_entry_header_size(cls);
    if (!hdr) return rf_done(irp, STATUS_INVALID_INFO_CLASS, 0);
    void *pat = sp->Parameters.QueryDirectory.FileName;
    u32 patlen = sp->Parameters.QueryDirectory.FileIndex;
    int restart = (sp->Flags & 1) ? 1 : 0;
    int single = (sp->Flags & 2) ? 1 : 0;
    u32 idx = restart ? 0 : (u32)(u64)fo->FsContext2;
    u32 off = 0;
    u32 prev_off = 0;
    int have_prev = 0;
    u32 written = 0;
    u32 last_off = 0, last_esz = 0;
    while (idx < RF_MAX_NODES) {
        rf_node_t *n = &g_rf_nodes[idx];
        if (!n->used || n->parent != dir || n->delete_pending) { idx++; continue; }
        if (!rf_match_pattern(pat, patlen, n->name)) { idx++; continue; }
        u32 nl = rf_len(n->name);
        u32 esz = hdr + nl * 2;
        u32 aligned = (esz + 7u) & ~7u;
        if (off + esz > len) {
            if (written == 0) {
                fo->FsContext2 = (void *)(u64)idx;
                return rf_done(irp, STATUS_INFO_LENGTH_MISMATCH, 0);
            }
            break;
        }
        if (have_prev) *(u32 *)(buf + prev_off) = off - prev_off;
        rf_fill_dir_entry(buf + off, n, cls);
        prev_off = off;
        have_prev = 1;
        last_off = off;
        last_esz = esz;
        off += aligned;
        written++;
        idx++;
        if (single) break;
        if (off + hdr > len) break;
    }
    fo->FsContext2 = (void *)(u64)idx;
    if (written == 0) {
        if (idx >= RF_MAX_NODES) return rf_done(irp, STATUS_NO_MORE_FILES, 0);
        return rf_done(irp, STATUS_NO_MORE_FILES, 0);
    }
    (void)last_off;
    return rf_done(irp, STATUS_SUCCESS, last_off + last_esz);
}

/* ------------------------------------------------------------------ */
static NTSTATUS rf_cleanup(PDEVICE_OBJECT dev, PIRP irp)
{
    (void)dev;
    return rf_done(irp, STATUS_SUCCESS, 0);
}

static NTSTATUS rf_close(PDEVICE_OBJECT dev, PIRP irp)
{
    (void)dev;
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(irp);
    PFILE_OBJECT fo = sp ? sp->FileObject : 0;
    if (fo && fo->FsContext) {
        rf_node_t *n = (rf_node_t *)fo->FsContext;
        if (fo->DeletePending) n->delete_pending = 1;
        if (n != g_rf_root && n->refs > 0) n->refs--;
        if (n != g_rf_root && n->delete_pending && n->refs == 0) {
            if (!n->is_dir || !rf_has_children(n)) {
                IoRemoveShareAccess(fo, 0);
                rf_node_free(n);
            }
        }
        fo->FsContext = 0;
    }
    return rf_done(irp, STATUS_SUCCESS, 0);
}

static NTSTATUS rf_flush(PDEVICE_OBJECT dev, PIRP irp)
{
    (void)dev;
    return rf_done(irp, STATUS_SUCCESS, 0);
}

static NTSTATUS rf_device_control(PDEVICE_OBJECT dev, PIRP irp)
{
    (void)dev;
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(irp);
    u32 code = sp->Parameters.DeviceIoControl.IoControlCode;
    u32 outlen = sp->Parameters.DeviceIoControl.OutputBufferLength;
    u8 *out = (u8 *)irp->AssociatedIrp.SystemBuffer;
    if (!out) out = (u8 *)irp->UserBuffer;
    if (code == IOCTL_RAMFS_QUERY_STATS) {
        typedef struct {
            u32 version, nodes, used_nodes, opens;
            u64 bytes, reads, writes, creates;
        } rf_stats_t;
        if (outlen < sizeof(rf_stats_t)) return rf_done(irp, STATUS_BUFFER_TOO_SMALL, sizeof(rf_stats_t));
        if (!out) return rf_done(irp, STATUS_INVALID_PARAMETER, 0);
        memset(out, 0, sizeof(rf_stats_t));
        u32 used = 0;
        u64 bytes = 0;
        for (u32 i = 0; i < RF_MAX_NODES; i++) {
            if (!g_rf_nodes[i].used) continue;
            used++;
            if (!g_rf_nodes[i].is_dir) bytes += g_rf_nodes[i].size;
        }
        ((rf_stats_t *)out)->version = 1;
        ((rf_stats_t *)out)->nodes = RF_MAX_NODES;
        ((rf_stats_t *)out)->used_nodes = used;
        ((rf_stats_t *)out)->bytes = bytes;
        ((rf_stats_t *)out)->reads = g_rf_rz;
        ((rf_stats_t *)out)->writes = g_rf_wz;
        ((rf_stats_t *)out)->creates = g_rf_creates;
        ((rf_stats_t *)out)->opens = g_rf_opens;
        return rf_done(irp, STATUS_SUCCESS, sizeof(rf_stats_t));
    }
    if (code == IOCTL_RAMFS_TRIM) {
        g_rf_rz = g_rf_wz = 0;
        return rf_done(irp, STATUS_SUCCESS, 0);
    }
    return rf_done(irp, STATUS_INVALID_DEVICE_REQUEST, 0);
}

static NTSTATUS rf_default(PDEVICE_OBJECT dev, PIRP irp)
{
    (void)dev;
    return rf_done(irp, STATUS_INVALID_DEVICE_REQUEST, 0);
}

/* ------------------------------------------------------------------ */
/* driver setup                                                       */
/* ------------------------------------------------------------------ */
static UNICODE_STRING rf_make_ustr(u16 *buf, const char *ascii)
{
    UNICODE_STRING u;
    u32 n = 0;
    while (ascii[n]) { buf[n] = (u16)(u8)ascii[n]; n++; }
    buf[n] = 0;
    u.Length = (USHORT)(n * 2);
    u.MaximumLength = (USHORT)((n + 1) * 2);
    u._pad = 0;
    u.Buffer = buf;
    return u;
}

static NTSTATUS rf_driver_entry(PDRIVER_OBJECT drv, UNICODE_STRING *name)
{
    (void)name;
    for (u32 i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; i++) drv->MajorFunction[i] = rf_default;
    drv->MajorFunction[IRP_MJ_CREATE] = rf_dispatch_create;
    drv->MajorFunction[IRP_MJ_CLOSE] = rf_close;
    drv->MajorFunction[IRP_MJ_CLEANUP] = rf_cleanup;
    drv->MajorFunction[IRP_MJ_READ] = rf_dispatch_read;
    drv->MajorFunction[IRP_MJ_WRITE] = rf_dispatch_write;
    drv->MajorFunction[IRP_MJ_QUERY_INFORMATION] = rf_query_information;
    drv->MajorFunction[IRP_MJ_SET_INFORMATION] = rf_set_information;
    drv->MajorFunction[IRP_MJ_QUERY_VOLUME_INFORMATION] = rf_query_volume;
    drv->MajorFunction[IRP_MJ_DIRECTORY_CONTROL] = rf_directory_control;
    drv->MajorFunction[IRP_MJ_FLUSH_BUFFERS] = rf_flush;
    drv->MajorFunction[IRP_MJ_DEVICE_CONTROL] = rf_device_control;
    drv->MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL] = rf_device_control;
    drv->MajorFunction[IRP_MJ_SHUTDOWN] = rf_flush;
    u16 nbuf[32];
    UNICODE_STRING dname = rf_make_ustr(nbuf, "\\device\\ramfs");
    PDEVICE_OBJECT dev = 0;
    NTSTATUS st = IoCreateDevice(drv, 0, &dname, FILE_DEVICE_DISK, 0, 0, &dev);
    if (!NT_SUCCESS(st)) return st;
    u16 lbuf[32], tbuf[32];
    UNICODE_STRING link = rf_make_ustr(lbuf, "\\??\\c:");
    UNICODE_STRING tgt = rf_make_ustr(tbuf, "\\device\\ramfs");
    st = IoCreateSymbolicLink(&link, &tgt);
    if (!NT_SUCCESS(st)) { IoDeleteDevice(dev); return st; }
    IoRegisterFileSystem(dev);
    g_rf_dev = dev;
    return st;
}

/* avoid referencing io_delete_dev_cleanup before declaration: implement directly */
void nt10_ramfs_init(void)
{
    if (g_rf_ready) return;
    g_rf_ready = 1;
    rf_seed();
    if (g_rf_dev) return;
    u16 dbuf[32];
    UNICODE_STRING dname = rf_make_ustr(dbuf, "\\driver\\ramfs");
    NTSTATUS st = IoCreateDriver(&dname, (void *)rf_driver_entry);
    if (!NT_SUCCESS(st)) {
        kprintf("[ramfs] IoCreateDriver failed status=0x%x\n", (u32)st);
        return;
    }
    kprintf("[ramfs] ready device=\\Device\\RamFs symlink=\\??\\C: nodes_seeded\n");
}

/* Synchronise the C:\python312 directory seed with the currently mapped
 * NT10PK01 rootfs pack. The RAMFS is created during early boot hooks, before
 * the UEFI loader's compat_rootfs blob has been registered, so entries that
 * only exist in rootfs.pak must be injected once the blob is available. */
void nt10_ramfs_refresh_rootfs(void)
{
    if (!g_rf_ready || !g_rf_root) return;
    rf_node_t *dir = rf_find_child(g_rf_root, "python312");
    if (!dir) {
        dir = rf_node_alloc(g_rf_root, "python312", 1);
        if (dir) dir->attrs = FILE_ATTRIBUTE_DIRECTORY;
    }
    if (!dir) return;
    u32 rc = nt10_rootfs_entry_count();
    for (u32 i = 0; i < rc; i++) {
        const char *rn = 0;
        u64 rsz = 0;
        if (!nt10_rootfs_get_entry(i, &rn, &rsz) || !rn || !rn[0]) continue;
        rf_node_t *n = rf_find_child(dir, rn);
        if (!n) {
            n = rf_seed_file(dir, rn, 0);
            if (n) {
                n->size = rsz;
                n->alloc = (rsz + 0xFFFULL) & ~0xFFFULL;
            }
        }
    }
}

void nt10_ramfs_set_payload(u64 zip, u64 zipsz, u64 pth, u64 pthsz)
{
    g_rf_pyzip = zip; g_rf_pyzip_sz = zipsz;
    g_rf_pypth = pth; g_rf_pypth_sz = pthsz;
    if (g_rf_root) rf_apply_payload();
}

void nt10_ramfs_set_tree(const u8 *tree, u64 treesz)
{
    g_rf_tree = tree; g_rf_tree_sz = treesz;
    if (g_rf_root && tree && treesz) rf_apply_tree();
}

/* Kernel-internal helpers used by registry hive persistence.  Paths are
 * RAMFS-relative (e.g. "nt10_hive.sav" or "Windows\\System32\\config\\SYSTEM"). */
int nt10_ramfs_read_file(const char *path, u8 **out, u64 *out_size)
{
    if (out) *out = 0;
    if (out_size) *out_size = 0;
    if (!g_rf_root) return 0;
    rf_node_t *n = rf_resolve(path);
    if (!n || n->is_dir || !n->size || !n->payload) return 0;
    u8 *b = (u8 *)kmalloc(n->size);
    if (!b) return 0;
    memcpy(b, n->payload, n->size);
    if (out) *out = b; else kfree(b);
    if (out_size) *out_size = n->size;
    return 1;
}

int nt10_ramfs_write_file(const char *path, const u8 *data, u64 size)
{
    if (!g_rf_root || !path || !path[0]) return 0;
    if (size > 64ULL * 1024 * 1024) return 0;
    rf_node_t *n = rf_resolve(path);
    if (!n) {
        rf_node_t *parent = 0;
        char base[RF_NAME_MAX];
        if (!rf_resolve_parent(path, &parent, base, sizeof(base)) || !parent || !base[0]) return 0;
        if (parent->is_dir == 0) return 0;
        n = rf_node_alloc(parent, base, 0);
        if (!n) return 0;
    }
    if (n->is_dir) return 0;
    if (n->payload && !n->owned) return 0; /* read-only tree payload */
    u64 alloc = rf_alloc_size(size);
    u8 *nb = 0;
    if (alloc) {
        nb = (u8 *)kmalloc(alloc);
        if (!nb) return 0;
        memset(nb, 0, alloc);
        if (data && size) memcpy(nb, data, size);
    }
    if (n->owned && n->payload) kfree(n->payload);
    n->payload = nb;
    n->owned = 1;
    n->alloc = alloc;
    n->size = size;
    return 1;
}
