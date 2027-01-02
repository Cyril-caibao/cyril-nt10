/*
 * reactos_registry.c — NT10 kernel registry tree, values, and handle table.
 * Selective config-manager port (key hierarchy, typed values, enumeration,
 * case-insensitive lookup, volatile in-memory hive seeded with boot data).
 */
#include "nt10.h"
#include "compat_abi.h"
#include "reactos_registry.h"
#include "reactos_port.h"

#define EXPORT __declspec(dllexport)
#define REG_HANDLE_BASE 0x7A000000ULL
#define REG_MAX_HANDLES 512
#define REG_CREATED_NEW_KEY 1u
#define REG_OPENED_EXISTING_KEY 2u
#define STATUS_OBJECT_NAME_NOT_FOUND_ 0xC0000034u
#define STATUS_NO_MORE_ENTRIES_ 0x8000001Au
#define STATUS_BUFFER_OVERFLOW_ 0x80000005u
#define STATUS_DIRECTORY_NOT_EMPTY_ 0xC0000101u
#define STATUS_ACCESS_DENIED_ 0xC0000022u
#define STATUS_INVALID_PARAMETER_ 0xC000000Du
#define STATUS_INVALID_HANDLE_ 0xC0000008u
#define STATUS_INSUFFICIENT_RESOURCES_ 0xC000009Au
#define STATUS_OBJECT_NAME_COLLISION_ 0xC0000035u

struct nt10_reg_key;
typedef struct reg_value {
    WCHAR *name;
    u32 name_len;
    u32 type;
    u32 data_len;
    u8 *data;
    struct reg_value *next;
} reg_value_t;

typedef struct nt10_reg_key {
    WCHAR *name;
    u32 name_len;
    struct nt10_reg_key *parent;
    struct nt10_reg_key *first_child;
    struct nt10_reg_key *next_sibling;
    reg_value_t *values;
    u32 subkey_count;
    u32 value_count;
    u32 flags;
    i64 last_write;
} reg_key_t;

static reg_key_t *g_reg_root;
static int g_reg_init;
static u64 g_reg_file_time = 133500000000000000ULL;
static u32 g_reg_key_total;
static u32 g_reg_value_total;
static struct { u8 used; u8 pad[7]; reg_key_t *key; u32 access; u32 pad2; } g_reg_handles[REG_MAX_HANDLES];

static WCHAR reg_lower(WCHAR c)
{
    if (c >= 'A' && c <= 'Z') return (WCHAR)(c + 32);
    return c;
}
static int reg_name_eq(const WCHAR *a, u32 alen, const WCHAR *b, u32 blen, u8 ci)
{
    u32 n;
    if (alen != blen) return 0;
    n = alen / 2;
    for (u32 i = 0; i < n; i++) {
        WCHAR ca = a[i], cb = b[i];
        if (ci) { ca = reg_lower(ca); cb = reg_lower(cb); }
        if (ca != cb) return 0;
    }
    return 1;
}
static WCHAR *reg_strdup(const WCHAR *s, u32 bytes)
{
    WCHAR *p = (WCHAR *)kmalloc(bytes + 2);
    if (!p) return NULL;
    if (bytes) memcpy(p, s, bytes);
    p[bytes / 2] = 0;
    return p;
}
static reg_key_t *reg_new_key(reg_key_t *parent, const WCHAR *name, u32 bytes)
{
    reg_key_t *k = (reg_key_t *)kmalloc(sizeof(reg_key_t));
    if (!k) return NULL;
    memset(k, 0, sizeof(*k));
    k->name = reg_strdup(name, bytes);
    if (!k->name) { kfree(k); return NULL; }
    k->name_len = bytes;
    k->parent = parent;
    k->last_write = g_reg_file_time;
    g_reg_key_total++;
    if (parent) {
        if (!parent->first_child) parent->first_child = k;
        else {
            reg_key_t *c = parent->first_child;
            while (c->next_sibling) c = c->next_sibling;
            c->next_sibling = k;
        }
        parent->subkey_count++;
    }
    return k;
}
static reg_key_t *reg_find_child(reg_key_t *parent, const WCHAR *name, u32 bytes, u8 ci)
{
    reg_key_t *c;
    if (!parent) return NULL;
    for (c = parent->first_child; c; c = c->next_sibling)
        if (reg_name_eq(c->name, c->name_len, name, bytes, ci)) return c;
    return NULL;
}
static reg_value_t *reg_find_value(reg_key_t *key, const WCHAR *name, u32 bytes)
{
    reg_value_t *v;
    if (!key) return NULL;
    for (v = key->values; v; v = v->next) {
        if (!bytes && !v->name) return v;
        if (v->name && reg_name_eq(v->name, v->name_len, name, bytes, 1)) return v;
    }
    return NULL;
}
static u32 reg_set_value_internal(reg_key_t *key, const WCHAR *name, u32 name_bytes,
                                  u32 type, const void *data, u32 data_len, u8 replace)
{
    reg_value_t *v, *nv;
    if (!key) return STATUS_INVALID_PARAMETER_;
    if (!name_bytes) { name = NULL; }
    else if (name_bytes & 1) return STATUS_INVALID_PARAMETER_;
    v = reg_find_value(key, name, name ? name_bytes : 0);
    if (v) {
        if (!replace) return STATUS_OBJECT_NAME_COLLISION_;
        if (data_len) {
            u8 *nd = (u8 *)kmalloc(data_len);
            if (!nd) return STATUS_INSUFFICIENT_RESOURCES_;
            if (data) memcpy(nd, data, data_len);
            else memset(nd, 0, data_len);
            if (v->data) kfree(v->data);
            v->data = nd;
        } else {
            if (v->data) kfree(v->data);
            v->data = NULL;
        }
        v->data_len = data_len;
        v->type = type;
        key->last_write = ++g_reg_file_time;
        return 0;
    }
    nv = (reg_value_t *)kmalloc(sizeof(reg_value_t));
    if (!nv) return STATUS_INSUFFICIENT_RESOURCES_;
    memset(nv, 0, sizeof(*nv));
    nv->type = type;
    nv->data_len = data_len;
    if (name && name_bytes) {
        nv->name = reg_strdup(name, name_bytes);
        if (!nv->name) { kfree(nv); return STATUS_INSUFFICIENT_RESOURCES_; }
        nv->name_len = name_bytes;
    }
    if (data_len) {
        nv->data = (u8 *)kmalloc(data_len);
        if (!nv->data) { if (nv->name) kfree(nv->name); kfree(nv); return STATUS_INSUFFICIENT_RESOURCES_; }
        if (data) memcpy(nv->data, data, data_len);
        else memset(nv->data, 0, data_len);
    }
    nv->next = key->values;
    key->values = nv;
    key->value_count++;
    g_reg_value_total++;
    key->last_write = ++g_reg_file_time;
    return 0;
}
static reg_key_t *reg_ensure_path2(reg_key_t *base, const WCHAR *path, u32 bytes, u8 ci,
                                   u32 *disposition, int create)
{
    reg_key_t *cur = base ? base : g_reg_root;
    u32 i = 0, n = bytes / 2;
    int created_any = 0;
    if (!g_reg_init) nt10_reg_init();
    if (!cur) return NULL;
    if (n && path[0] == '\\') { i = 1; cur = g_reg_root; }
    while (i < n) {
        u32 s;
        while (i < n && path[i] == '\\') i++;
        if (i >= n) break;
        s = i;
        while (i < n && path[i] != '\\') i++;
        {
            u32 clen = (i - s) * 2;
            reg_key_t *child;
            if (cur == g_reg_root && reg_name_eq(path + s, clen, g_reg_root->name, g_reg_root->name_len, 1))
                continue;
            child = reg_find_child(cur, path + s, clen, ci);
            if (!child) {
                if (!create) return NULL;
                child = reg_new_key(cur, path + s, clen);
                if (!child) return NULL;
                created_any = 1;
            }
            cur = child;
        }
    }
    if (disposition) *disposition = created_any ? REG_CREATED_NEW_KEY : REG_OPENED_EXISTING_KEY;
    return cur;
}
static void reg_seed_str(reg_key_t *k, const WCHAR *name, const WCHAR *val)
{
    u32 nlen = 0, vlen = 0;
    while (name[nlen]) nlen++;
    while (val[vlen]) vlen++;
    reg_set_value_internal(k, name, nlen * 2, 1 /* REG_SZ */, val, (vlen + 1) * 2, 1);
}
static void reg_seed_dword(reg_key_t *k, const WCHAR *name, u32 val)
{
    u32 nlen = 0;
    while (name[nlen]) nlen++;
    reg_set_value_internal(k, name, nlen * 2, 4 /* REG_DWORD */, &val, 4, 1);
}
void nt10_reg_init(void)
{
    static const WCHAR rn[] = {'R','e','g','i','s','t','r','y'};
    static const WCHAR machine[] = {'M','a','c','h','i','n','e'};
    static const WCHAR user[] = {'U','s','e','r'};
    static const WCHAR software[] = {'S','o','f','t','w','a','r','e'};
    static const WCHAR system[] = {'S','y','s','t','e','m'};
    static const WCHAR hardware[] = {'H','a','r','d','w','a','r','e'};
    static const WCHAR microsoft[] = {'M','i','c','r','o','s','o','f','t'};
    static const WCHAR wint[] = {'W','i','n','d','o','w','s',' ','N','T'};
    static const WCHAR cv[] = {'C','u','r','r','e','n','t','V','e','r','s','i','o','n'};
    static const WCHAR ccs[] = {'C','u','r','r','e','n','t','C','o','n','t','r','o','l','S','e','t'};
    static const WCHAR control[] = {'C','o','n','t','r','o','l'};
    static const WCHAR sessmgr[] = {'S','e','s','s','i','o','n',' ','M','a','n','a','g','e','r'};
    static const WCHAR env[] = {'E','n','v','i','r','o','n','m','e','n','t'};
    static const WCHAR pn[] = {'P','r','o','d','u','c','t','N','a','m','e',0};
    static const WCHAR curv[] = {'C','u','r','r','e','n','t','V','e','r','s','i','o','n',0};
    static const WCHAR cb[] = {'C','u','r','r','e','n','t','B','u','i','l','d',0};
    static const WCHAR it[] = {'I','n','s','t','a','l','l','a','t','i','o','n','T','y','p','e',0};
    static const WCHAR os[] = {'O','S',0};
    static const WCHAR osval[] = {'N','T','1','0',' ','K','e','r','n','e','l',0};
    static const WCHAR v10[] = {'1','0','.','0',0};
    static const WCHAR vbuild[] = {'1','9','0','4','5',0};
    static const WCHAR vclient[] = {'C','l','i','e','n','t',0};
    static const WCHAR osname[] = {'W','i','n','d','o','w','s','_','N','T',0};
    reg_key_t *k;
    if (g_reg_init) return;
    g_reg_init = 1;
    g_reg_root = reg_new_key(NULL, rn, sizeof(rn));
    if (!g_reg_root) return;
    reg_new_key(g_reg_root, machine, sizeof(machine));
    reg_new_key(g_reg_root, user, sizeof(user));
    k = reg_ensure_path2(g_reg_root, machine, sizeof(machine), 1, NULL, 1);
    reg_new_key(k, software, sizeof(software));
    reg_new_key(k, system, sizeof(system));
    reg_new_key(k, hardware, sizeof(hardware));
    k = reg_ensure_path2(g_reg_root, machine, sizeof(machine), 1, NULL, 1);
    k = reg_find_child(k, software, sizeof(software), 1);
    k = reg_new_key(k, microsoft, sizeof(microsoft));
    k = reg_new_key(k, wint, sizeof(wint));
    k = reg_new_key(k, cv, sizeof(cv));
    reg_seed_str(k, pn, osname);
    reg_seed_str(k, curv, v10);
    reg_seed_str(k, cb, vbuild);
    reg_seed_str(k, it, vclient);
    k = reg_ensure_path2(g_reg_root, machine, sizeof(machine), 1, NULL, 1);
    k = reg_find_child(k, system, sizeof(system), 1);
    k = reg_new_key(k, ccs, sizeof(ccs));
    k = reg_new_key(k, control, sizeof(control));
    k = reg_new_key(k, sessmgr, sizeof(sessmgr));
    k = reg_new_key(k, env, sizeof(env));
    reg_seed_str(k, os, osval);
    reg_seed_dword(k, cb, 19045);
    /* Round 40: seed host identity keys consumed by KernelBase GetComputerNameExW
     * (Tcpip\Parameters\Hostname) and the ComputerName control keys. */
    {
        static const WCHAR services[] = {'S','e','r','v','i','c','e','s'};
        static const WCHAR tcpip[] = {'T','c','p','i','p'};
        static const WCHAR params[] = {'P','a','r','a','m','e','t','e','r','s'};
        static const WCHAR hostname[] = {'H','o','s','t','n','a','m','e',0};
        static const WCHAR nvhostname[] = {'N','V',' ','H','o','s','t','n','a','m','e',0};
        static const WCHAR domain[] = {'D','o','m','a','i','n',0};
        static const WCHAR nvdomain[] = {'N','V',' ','D','o','m','a','i','n',0};
        static const WCHAR hostval[] = {'N','T','1','0',0};
        static const WCHAR domval[] = {'W','O','R','K','G','R','O','U','P',0};
        static const WCHAR compname[] = {'C','o','m','p','u','t','e','r','N','a','m','e'};
        static const WCHAR active[] = {'A','c','t','i','v','e','C','o','m','p','u','t','e','r','N','a','m','e'};
        static const WCHAR cnamev[] = {'C','o','m','p','u','t','e','r','N','a','m','e',0};
        reg_key_t *mach_k = reg_find_child(g_reg_root, machine, sizeof(machine), 1);
        reg_key_t *sys_k = mach_k ? reg_find_child(mach_k, system, sizeof(system), 1) : NULL;
        reg_key_t *ccs_k = sys_k ? reg_find_child(sys_k, ccs, sizeof(ccs), 1) : NULL;
        reg_key_t *srv = ccs_k ? reg_find_child(ccs_k, services, sizeof(services), 1) : NULL;
        if (!srv && ccs_k) srv = reg_new_key(ccs_k, services, sizeof(services));
        if (srv) {
            reg_key_t *tk = reg_new_key(srv, tcpip, sizeof(tcpip));
            reg_key_t *pk = tk ? reg_new_key(tk, params, sizeof(params)) : NULL;
            if (pk) {
                reg_seed_str(pk, hostname, hostval);
                reg_seed_str(pk, nvhostname, hostval);
                reg_seed_str(pk, domain, domval);
                reg_seed_str(pk, nvdomain, domval);
            }
        }
        {
            reg_key_t *ctrl = reg_find_child(ccs_k, control, sizeof(control), 1);
            reg_key_t *cn = ctrl ? reg_new_key(ctrl, compname, sizeof(compname)) : NULL;
            reg_key_t *ac = ctrl ? reg_new_key(ctrl, active, sizeof(active)) : NULL;
            if (cn) reg_seed_str(cn, cnamev, hostval);
            if (ac) reg_seed_str(ac, cnamev, hostval);
        }
    }
}
NT10_REG_KEY *nt10_reg_root(void) { if (!g_reg_init) nt10_reg_init(); return (NT10_REG_KEY *)g_reg_root; }
NT10_REG_KEY *nt10_reg_lookup(NT10_REG_KEY *base, const WCHAR *path, u32 path_bytes, u8 ci)
{ return (NT10_REG_KEY *)reg_ensure_path2((reg_key_t *)base, path, path_bytes, ci, NULL, 0); }
NT10_REG_KEY *nt10_reg_create(NT10_REG_KEY *base, const WCHAR *path, u32 path_bytes,
                              u8 ci, u32 *disposition)
{ return (NT10_REG_KEY *)reg_ensure_path2((reg_key_t *)base, path, path_bytes, ci, disposition, 1); }
u32 nt10_reg_delete_value(NT10_REG_KEY *key, const WCHAR *name, u32 name_bytes)
{
    reg_key_t *k = (reg_key_t *)key;
    reg_value_t **pp, *v;
    if (!k) return STATUS_INVALID_PARAMETER_;
    pp = &k->values;
    while ((v = *pp) != NULL) {
        if ((!name_bytes && !v->name) ||
            (v->name && reg_name_eq(v->name, v->name_len, name, name_bytes, 1))) {
            *pp = v->next;
            if (v->name) kfree(v->name);
            if (v->data) kfree(v->data);
            kfree(v);
            k->value_count--;
            if (g_reg_value_total) g_reg_value_total--;
            k->last_write = ++g_reg_file_time;
            return 0;
        }
        pp = &v->next;
    }
    return STATUS_OBJECT_NAME_NOT_FOUND_;
}
static void reg_free_tree(reg_key_t *k)
{
    reg_key_t *c = k->first_child, *n;
    reg_value_t *v = k->values, *vn;
    while (c) { n = c->next_sibling; reg_free_tree(c); c = n; }
    while (v) { vn = v->next; if (v->name) kfree(v->name); if (v->data) kfree(v->data); kfree(v); g_reg_value_total--; v = vn; }
    if (k->name) kfree(k->name);
    if (g_reg_key_total) g_reg_key_total--;
    kfree(k);
}
u32 nt10_reg_delete_key(NT10_REG_KEY *key, u8 recursive)
{
    reg_key_t *k = (reg_key_t *)key, *c;
    if (!k || !k->parent) return STATUS_ACCESS_DENIED_;
    if (k->first_child && !recursive) return STATUS_DIRECTORY_NOT_EMPTY_;
    /* unlink from parent */
    c = k->parent->first_child;
    if (c == k) k->parent->first_child = k->next_sibling;
    else {
        while (c && c->next_sibling != k) c = c->next_sibling;
        if (c) c->next_sibling = k->next_sibling;
    }
    if (k->parent->subkey_count) k->parent->subkey_count--;
    k->parent->last_write = ++g_reg_file_time;
    if (recursive) reg_free_tree(k);
    else {
        reg_key_t *ch = k->first_child;
        /* a key with no subkeys: free values/name/key */
        reg_value_t *v = k->values, *vn;
        while (v) { vn = v->next; if (v->name) kfree(v->name); if (v->data) kfree(v->data); kfree(v); g_reg_value_total--; v = vn; }
        if (k->name) kfree(k->name);
        if (g_reg_key_total) g_reg_key_total--;
        kfree(k);
        (void)ch;
    }
    return 0;
}
u32 nt10_reg_set_value(NT10_REG_KEY *key, const WCHAR *name, u32 name_bytes,
                       u32 type, const void *data, u32 data_len)
{
    if (!g_reg_init) nt10_reg_init();
    return reg_set_value_internal((reg_key_t *)key, name, name_bytes, type, data, data_len, 1);
}
u32 nt10_reg_value_info(NT10_REG_KEY *key, const WCHAR *name, u32 name_bytes,
                        u32 *type, u32 *data_len)
{
    reg_value_t *v;
    if (!g_reg_init) nt10_reg_init();
    v = reg_find_value((reg_key_t *)key, name, name_bytes);
    if (!v) return STATUS_OBJECT_NAME_NOT_FOUND_;
    if (type) *type = v->type;
    if (data_len) *data_len = v->data_len;
    return 0;
}
u32 nt10_reg_query_value_raw(NT10_REG_KEY *key, const WCHAR *name, u32 name_bytes,
                             u32 *type, void *buf, u32 buf_len, u32 *out_len)
{
    reg_value_t *v;
    if (!g_reg_init) nt10_reg_init();
    v = reg_find_value((reg_key_t *)key, name, name_bytes);
    if (!v) return STATUS_OBJECT_NAME_NOT_FOUND_;
    if (type) *type = v->type;
    if (out_len) *out_len = v->data_len;
    if (buf && buf_len >= v->data_len) {
        if (v->data_len && v->data) memcpy(buf, v->data, v->data_len);
        return 0;
    }
    if (!buf && !buf_len) return 0;
    return STATUS_BUFFER_OVERFLOW_;
}
u32 nt10_reg_enum_key(NT10_REG_KEY *key, u32 index, WCHAR *name_buf, u32 name_chars,
                      u32 *name_bytes, i64 *last_write)
{
    reg_key_t *c = ((reg_key_t *)key) ? ((reg_key_t *)key)->first_child : NULL;
    u32 i = 0;
    if (!g_reg_init) nt10_reg_init();
    while (c && i < index) { c = c->next_sibling; i++; }
    if (!c) return STATUS_NO_MORE_ENTRIES_;
    if (name_bytes) *name_bytes = c->name_len;
    if (name_buf && name_chars * 2 >= c->name_len) {
        memcpy(name_buf, c->name, c->name_len);
        if (name_chars * 2 > c->name_len) name_buf[c->name_len / 2] = 0;
    } else if (name_buf) return STATUS_BUFFER_OVERFLOW_;
    if (last_write) *last_write = c->last_write;
    return 0;
}
u32 nt10_reg_enum_value(NT10_REG_KEY *key, u32 index, WCHAR *name_buf, u32 name_chars,
                        u32 *name_bytes, u32 *type, const u8 **data, u32 *data_len)
{
    reg_value_t *v = ((reg_key_t *)key) ? ((reg_key_t *)key)->values : NULL;
    u32 i = 0;
    if (!g_reg_init) nt10_reg_init();
    while (v && i < index) { v = v->next; i++; }
    if (!v) return STATUS_NO_MORE_ENTRIES_;
    if (name_bytes) *name_bytes = v->name_len;
    if (name_buf && name_chars * 2 >= v->name_len) {
        if (v->name_len) memcpy(name_buf, v->name, v->name_len);
        if (name_chars * 2 > v->name_len) name_buf[v->name_len / 2] = 0;
    } else if (name_buf) return STATUS_BUFFER_OVERFLOW_;
    if (type) *type = v->type;
    if (data) *data = v->data;
    if (data_len) *data_len = v->data_len;
    return 0;
}
u32 nt10_reg_key_stats(NT10_REG_KEY *key, NT10_REG_STATS *st)
{
    reg_key_t *k = (reg_key_t *)key, *c;
    reg_value_t *v;
    u32 path_len = 0;
    if (!st || !k) return STATUS_INVALID_PARAMETER_;
    memset(st, 0, sizeof(*st));
    st->subkeys = k->subkey_count;
    st->values = k->value_count;
    st->max_name_len = k->name_len;
    st->max_class_len = 0;
    for (c = k->first_child; c; c = c->next_sibling)
        if (c->name_len > st->max_name_len) st->max_name_len = c->name_len;
    for (v = k->values; v; v = v->next) {
        if (v->name_len > st->max_value_name_len) st->max_value_name_len = v->name_len;
        if (v->data_len > st->max_value_data_len) st->max_value_data_len = v->data_len;
    }
    /* full path byte length */
    c = k;
    while (c) { path_len += c->name_len + 2; c = c->parent; }
    st->name_len = path_len;
    st->last_write = k->last_write;
    return 0;
}
u32 nt10_reg_key_full_path(NT10_REG_KEY *key, WCHAR *buf, u32 buf_bytes, u32 *out_bytes)
{
    reg_key_t *k = (reg_key_t *)key;
    reg_key_t *stack[64];
    u32 depth = 0, total = 0, pos = 0;
    if (!k) return STATUS_INVALID_PARAMETER_;
    while (k && depth < 64) { stack[depth++] = k; total += k->name_len + 2; k = k->parent; }
    if (out_bytes) *out_bytes = total;
    if (buf_bytes < total + 2) return STATUS_BUFFER_OVERFLOW_;
    buf[pos++] = '\\';
    for (u32 i = depth; i > 0; i--) {
        reg_key_t *n = stack[i - 1];
        memcpy(buf + pos, n->name, n->name_len);
        pos += n->name_len / 2;
        if (i > 1) buf[pos++] = '\\';
    }
    buf[pos] = 0;
    if (out_bytes) *out_bytes = pos * 2;
    return 0;
}
NT10_REG_KEY *nt10_reg_handle_key(u64 handle, u32 *access)
{
    u64 idx;
    if (handle < REG_HANDLE_BASE) return NULL;
    idx = (handle - REG_HANDLE_BASE) / 4;
    if ((handle - REG_HANDLE_BASE) % 4 || idx >= REG_MAX_HANDLES) return NULL;
    if (!g_reg_handles[idx].used) return NULL;
    if (access) *access = g_reg_handles[idx].access;
    return (NT10_REG_KEY *)g_reg_handles[idx].key;
}
u32 nt10_reg_handle_open(NT10_REG_KEY *key, u32 access, u64 *out_handle)
{
    if (!key || !out_handle) return STATUS_INVALID_PARAMETER_;
    if (!g_reg_init) nt10_reg_init();
    for (u32 i = 0; i < REG_MAX_HANDLES; i++) {
        if (!g_reg_handles[i].used) {
            g_reg_handles[i].used = 1;
            g_reg_handles[i].key = (reg_key_t *)key;
            g_reg_handles[i].access = access;
            *out_handle = REG_HANDLE_BASE + (u64)i * 4;
            return 0;
        }
    }
    return STATUS_INSUFFICIENT_RESOURCES_;
}
u32 nt10_reg_handle_close(u64 handle)
{
    u64 idx;
    if (handle < REG_HANDLE_BASE) return 0;
    idx = (handle - REG_HANDLE_BASE) / 4;
    if ((handle - REG_HANDLE_BASE) % 4 || idx >= REG_MAX_HANDLES) return 0;
    if (!g_reg_handles[idx].used) return 0;
    g_reg_handles[idx].used = 0;
    g_reg_handles[idx].key = NULL;
    return 1;
}
u32 nt10_reg_count_keys(void) { return g_reg_key_total; }
u32 nt10_reg_count_values(void) { return g_reg_value_total; }
