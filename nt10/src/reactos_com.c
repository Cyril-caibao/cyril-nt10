/* reactos_com.c — NT10 kernel COM/WinRT activation core.
 *
 * Selective adaptation of the class registration / activation model in
 * ReactOS dll/win32/ole32 (compobj.c: CoRegisterClassObject,
 * CoGetClassObject, CoCreateInstance, CLSIDFromProgID, ProgIDFromCLSID)
 * plus the WinRT RoInitialize/RoGetActivationFactory activation-factory
 * registry.  This is the kernel-side object registry that the user-mode
 * ole32/combase/winrt API set stubs can later bridge to; it is not a full
 * Windows RPC/COM runtime.
 */
#include "nt10.h"
#include "reactos_com.h"

#define COM_MAX_CLASSES 24
#define COM_MAX_ACTIVATABLE 16
#define COM_PROGID_MAX 64
#define COM_NAME_MAX 64

typedef struct com_class_entry {
    int in_use;
    GUID clsid;
    char progid[COM_PROGID_MAX];
    com_create_instance_fn create;
    void *ctx;
    unsigned int cookie;
    int is_activatable;
} com_class_entry;

static com_class_entry g_classes[COM_MAX_CLASSES];
static unsigned int g_next_cookie = 1;
static int g_winrt_refs;

static int com_str_len(const char *s)
{
    int n = 0;
    if (!s) return 0;
    while (s[n]) n++;
    return n;
}
static int com_streq(const char *a, const char *b)
{
    if (!a || !b) return 0;
    while (*a && *b) {
        char ca = *a++, cb = *b++;
        if (ca >= 'a' && ca <= 'z') ca = (char)(ca - 32);
        if (cb >= 'a' && cb <= 'z') cb = (char)(cb - 32);
        if (ca != cb) return 0;
    }
    return *a == 0 && *b == 0;
}
static void com_strcpy(char *dst, const char *src, unsigned int cap)
{
    unsigned int i = 0;
    if (!dst || !cap) return;
    if (src) { while (src[i] && i + 1 < cap) { dst[i] = src[i]; i++; } }
    dst[i] = 0;
}

static int com_hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
static int com_parse_hex(const char *s, int digits, unsigned int *out)
{
    unsigned int v = 0;
    int i;
    for (i = 0; i < digits; i++) {
        int h = com_hexval(s[i]);
        if (h < 0) return 0;
        v = (v << 4) | (unsigned int)h;
    }
    *out = v;
    return 1;
}
static void com_format_hex(char *dst, unsigned int v, int digits)
{
    static const char hx[] = "0123456789ABCDEF";
    int i;
    for (i = digits - 1; i >= 0; i--) { dst[i] = hx[v & 0xf]; v >>= 4; }
}

int com_guid_from_string(const char *s, GUID *out)
{
    unsigned int d1, d2, d3, a, b;
    int i;
    if (!s || !out) return 0;
    if (*s == '{') s++;
    if (com_str_len(s) < 36) return 0;
    if (!com_parse_hex(s, 8, &d1) || s[8] != '-') return 0;
    if (!com_parse_hex(s + 9, 4, &d2) || s[13] != '-') return 0;
    if (!com_parse_hex(s + 14, 4, &d3) || s[18] != '-') return 0;
    if (!com_parse_hex(s + 19, 4, &a) || s[23] != '-') return 0;
    if (!com_parse_hex(s + 24, 4, &b)) return 0;
    out->Data1 = (ULONG)d1;
    out->Data2 = (USHORT)d2;
    out->Data3 = (USHORT)d3;
    out->Data4[0] = (BYTE)(a >> 8);
    out->Data4[1] = (BYTE)(a & 0xff);
    out->Data4[2] = (BYTE)(b >> 8);
    out->Data4[3] = (BYTE)(b & 0xff);
    for (i = 0; i < 4; i++) {
        unsigned int v;
        if (!com_parse_hex(s + 28 + i * 2, 2, &v)) return 0;
        out->Data4[4 + i] = (BYTE)v;
    }
    return 1;
}

int com_guid_to_string(const GUID *g, char *buf, unsigned int len)
{
    char tmp[40];
    int i;
    if (!g || !buf || len < 39) return 0;
    tmp[0] = '{';
    com_format_hex(tmp + 1, g->Data1, 8); tmp[9] = '-';
    com_format_hex(tmp + 10, g->Data2, 4); tmp[14] = '-';
    com_format_hex(tmp + 15, g->Data3, 4); tmp[19] = '-';
    com_format_hex(tmp + 20, g->Data4[0], 2);
    com_format_hex(tmp + 22, g->Data4[1], 2); tmp[24] = '-';
    for (i = 0; i < 6; i++) com_format_hex(tmp + 25 + i * 2, g->Data4[2 + i], 2);
    tmp[37] = '}'; tmp[38] = 0;
    com_strcpy(buf, tmp, len);
    return 1;
}

int com_guid_equal(const GUID *a, const GUID *b)
{
    int i;
    if (!a || !b) return 0;
    if (a->Data1 != b->Data1 || a->Data2 != b->Data2 || a->Data3 != b->Data3) return 0;
    for (i = 0; i < 8; i++) if (a->Data4[i] != b->Data4[i]) return 0;
    return 1;
}

static com_class_entry *com_find_by_clsid(const GUID *clsid)
{
    unsigned int i;
    for (i = 0; i < COM_MAX_CLASSES; i++)
        if (g_classes[i].in_use && !g_classes[i].is_activatable &&
            com_guid_equal(&g_classes[i].clsid, clsid))
            return &g_classes[i];
    return 0;
}
static com_class_entry *com_find_activatable(const char *name)
{
    unsigned int i;
    for (i = 0; i < COM_MAX_CLASSES; i++) {
        if (g_classes[i].in_use && g_classes[i].is_activatable &&
            com_streq(g_classes[i].progid, name))
            return &g_classes[i];
    }
    return 0;
}

int com_register_class(const GUID *clsid, const char *progid,
                       com_create_instance_fn create, void *ctx,
                       unsigned int *cookie_out)
{
    unsigned int i;
    com_class_entry *slot = 0;
    if (!clsid || !create) return COM_E_INVALIDARG;
    if (com_find_by_clsid(clsid)) return COM_E_UNEXPECTED;
    for (i = 0; i < COM_MAX_CLASSES; i++) {
        if (!g_classes[i].in_use) { slot = &g_classes[i]; break; }
    }
    if (!slot) return COM_E_OUTOFMEMORY;
    slot->in_use = 1;
    slot->clsid = *clsid;
    com_strcpy(slot->progid, progid ? progid : "", COM_PROGID_MAX);
    slot->create = create;
    slot->ctx = ctx;
    slot->is_activatable = 0;
    slot->cookie = g_next_cookie++;
    if (cookie_out) *cookie_out = slot->cookie;
    return S_OK;
}

int com_revoke_class(unsigned int cookie)
{
    unsigned int i;
    if (!cookie) return COM_E_INVALIDARG;
    for (i = 0; i < COM_MAX_CLASSES; i++) {
        if (g_classes[i].in_use && g_classes[i].cookie == cookie) {
            g_classes[i].in_use = 0;
            return S_OK;
        }
    }
    return COM_E_INVALIDARG;
}

int com_clsid_from_progid(const char *progid, GUID *clsid)
{
    unsigned int i;
    if (!progid || !clsid) return COM_E_INVALIDARG;
    for (i = 0; i < COM_MAX_CLASSES; i++) {
        if (g_classes[i].in_use && g_classes[i].progid[0] &&
            com_streq(g_classes[i].progid, progid)) {
            *clsid = g_classes[i].clsid;
            return S_OK;
        }
    }
    return COM_CLASS_E_CLASSNOTAVAILABLE;
}

int com_progid_from_clsid(const GUID *clsid, char *buf, unsigned int len)
{
    com_class_entry *e = com_find_by_clsid(clsid);
    if (!e || !buf || !len) return COM_CLASS_E_CLASSNOTAVAILABLE;
    if (!e->progid[0]) return COM_CLASS_E_CLASSNOTAVAILABLE;
    com_strcpy(buf, e->progid, len);
    return S_OK;
}

int com_get_class_object(const GUID *clsid, const GUID *iid, void **out)
{
    com_class_entry *e = com_find_by_clsid(clsid);
    if (!out) return COM_E_INVALIDARG;
    *out = 0;
    if (!e) return COM_CLASS_E_CLASSNOTAVAILABLE;
    return e->create(clsid, iid, out, e->ctx);
}

int com_create_instance(const GUID *clsid, const GUID *iid, void **out)
{
    return com_get_class_object(clsid, iid, out);
}

unsigned int com_class_count(void)
{
    unsigned int i, n = 0;
    for (i = 0; i < COM_MAX_CLASSES; i++)
        if (g_classes[i].in_use && !g_classes[i].is_activatable) n++;
    return n;
}

/* --- WinRT activation --- */
int com_winrt_initialize(void)
{
    g_winrt_refs++;
    return S_OK;
}
int com_winrt_uninitialize(void)
{
    if (g_winrt_refs > 0) g_winrt_refs--;
    return S_OK;
}
int com_winrt_is_initialized(void) { return g_winrt_refs > 0; }

int com_register_activatable_class(const char *class_name,
                                   com_create_instance_fn create, void *ctx)
{
    unsigned int i;
    com_class_entry *slot = 0;
    if (!class_name || !create) return COM_E_INVALIDARG;
    if (com_find_activatable(class_name)) return COM_E_UNEXPECTED;
    for (i = 0; i < COM_MAX_CLASSES; i++) {
        if (!g_classes[i].in_use) { slot = &g_classes[i]; break; }
    }
    if (!slot) return COM_E_OUTOFMEMORY;
    slot->in_use = 1;
    com_strcpy(slot->progid, class_name, COM_PROGID_MAX);
    slot->create = create;
    slot->ctx = ctx;
    slot->is_activatable = 1;
    slot->cookie = g_next_cookie++;
    {
        unsigned int j;
        for (j = 0; j < sizeof(slot->clsid); j++) ((unsigned char *)&slot->clsid)[j] = 0;
    }
    return S_OK;
}

int com_get_activation_factory(const char *class_name, const GUID *iid, void **out)
{
    com_class_entry *e;
    if (!out) return COM_E_INVALIDARG;
    *out = 0;
    if (!com_winrt_is_initialized()) return COM_E_UNEXPECTED;
    e = com_find_activatable(class_name);
    if (!e) return COM_CLASS_E_CLASSNOTAVAILABLE;
    return e->create(0, iid, out, e->ctx);
}

/* --- user-mode bridge table (opaque user IClassFactory / WinRT factory ptrs) --- */
#define COM_USER_MAX 32
typedef struct com_user_entry {
    int in_use;
    int is_winrt;
    GUID clsid;
    char progid[COM_PROGID_MAX];
    u64 factory;
    unsigned int cookie;
} com_user_entry;

static com_user_entry g_user_classes[COM_USER_MAX];
static unsigned int g_user_next_cookie = 0x4000;

static int com_user_streq(const char *a, const char *b) { return com_streq(a, b); }
static void com_user_zero_guid(GUID *g)
{
    unsigned int i;
    for (i = 0; i < sizeof(*g); i++) ((unsigned char *)g)[i] = 0;
}
static com_user_entry *com_user_find_clsid(const GUID *clsid)
{
    unsigned int i;
    for (i = 0; i < COM_USER_MAX; i++)
        if (g_user_classes[i].in_use && !g_user_classes[i].is_winrt &&
            com_guid_equal(&g_user_classes[i].clsid, clsid))
            return &g_user_classes[i];
    return 0;
}
static com_user_entry *com_user_find_name(const char *name, int is_winrt)
{
    unsigned int i;
    for (i = 0; i < COM_USER_MAX; i++)
        if (g_user_classes[i].in_use && g_user_classes[i].is_winrt == is_winrt &&
            g_user_classes[i].progid[0] && com_user_streq(g_user_classes[i].progid, name))
            return &g_user_classes[i];
    return 0;
}
int com_user_register_class(const GUID *clsid, const char *progid, u64 factory,
                            unsigned int *cookie_out)
{
    unsigned int i;
    com_user_entry *slot = 0;
    if (!clsid || !factory) return COM_E_INVALIDARG;
    for (i = 0; i < COM_USER_MAX; i++) {
        if (g_user_classes[i].in_use && !g_user_classes[i].is_winrt &&
            com_guid_equal(&g_user_classes[i].clsid, clsid)) {
            slot = &g_user_classes[i];
            break;
        }
    }
    if (!slot) {
        for (i = 0; i < COM_USER_MAX; i++)
            if (!g_user_classes[i].in_use) { slot = &g_user_classes[i]; break; }
    }
    if (!slot) return COM_E_OUTOFMEMORY;
    slot->in_use = 1;
    slot->is_winrt = 0;
    slot->clsid = *clsid;
    com_strcpy(slot->progid, progid ? progid : "", COM_PROGID_MAX);
    slot->factory = factory;
    if (!slot->cookie) slot->cookie = g_user_next_cookie++;
    if (cookie_out) *cookie_out = slot->cookie;
    return S_OK;
}
int com_user_revoke_class(unsigned int cookie)
{
    unsigned int i;
    if (!cookie) return COM_E_INVALIDARG;
    for (i = 0; i < COM_USER_MAX; i++) {
        if (g_user_classes[i].in_use && g_user_classes[i].cookie == cookie) {
            g_user_classes[i].in_use = 0;
            g_user_classes[i].cookie = 0;
            g_user_classes[i].factory = 0;
            return S_OK;
        }
    }
    return COM_E_INVALIDARG;
}
int com_user_clsid_from_progid(const char *progid, GUID *clsid)
{
    com_user_entry *e;
    int st;
    if (!progid || !clsid) return COM_E_INVALIDARG;
    st = com_clsid_from_progid(progid, clsid);
    if (st == S_OK) return S_OK;
    e = com_user_find_name(progid, 0);
    if (!e) return COM_CLASS_E_CLASSNOTAVAILABLE;
    *clsid = e->clsid;
    return S_OK;
}
int com_user_progid_from_clsid(const GUID *clsid, char *buf, unsigned int len)
{
    com_user_entry *e;
    int st;
    if (!clsid || !buf || !len) return COM_E_INVALIDARG;
    st = com_progid_from_clsid(clsid, buf, len);
    if (st == S_OK) return S_OK;
    e = com_user_find_clsid(clsid);
    if (!e || !e->progid[0]) return COM_CLASS_E_CLASSNOTAVAILABLE;
    com_strcpy(buf, e->progid, len);
    return S_OK;
}
int com_user_get_class_object(const GUID *clsid, u64 *factory_out)
{
    com_user_entry *e;
    if (!clsid || !factory_out) return COM_E_INVALIDARG;
    *factory_out = 0;
    e = com_user_find_clsid(clsid);
    if (!e) return COM_CLASS_E_CLASSNOTAVAILABLE;
    *factory_out = e->factory;
    return S_OK;
}
int com_user_winrt_register(const char *class_name, u64 factory)
{
    unsigned int i;
    com_user_entry *slot;
    if (!class_name || !class_name[0] || !factory) return COM_E_INVALIDARG;
    slot = com_user_find_name(class_name, 1);
    if (slot) { slot->factory = factory; return S_OK; }
    for (i = 0; i < COM_USER_MAX; i++) {
        if (!g_user_classes[i].in_use) {
            slot = &g_user_classes[i];
            slot->in_use = 1;
            slot->is_winrt = 1;
            com_user_zero_guid(&slot->clsid);
            com_strcpy(slot->progid, class_name, COM_PROGID_MAX);
            slot->factory = factory;
            slot->cookie = g_user_next_cookie++;
            return S_OK;
        }
    }
    return COM_E_OUTOFMEMORY;
}
int com_user_winrt_get_factory(const char *class_name, u64 *factory_out)
{
    com_user_entry *e;
    if (!class_name || !factory_out) return COM_E_INVALIDARG;
    *factory_out = 0;
    if (!com_winrt_is_initialized()) return COM_E_UNEXPECTED;
    e = com_user_find_name(class_name, 1);
    if (!e) return COM_CLASS_E_CLASSNOTAVAILABLE;
    *factory_out = e->factory;
    return S_OK;
}
unsigned int com_user_class_count(void)
{
    unsigned int i, n = 0;
    for (i = 0; i < COM_USER_MAX; i++)
        if (g_user_classes[i].in_use) n++;
    return n;
}

/* --- selftest --- */
static int g_test_object;
static int g_test_winrt_factory;
static int g_test_created;

static int com_test_create(const GUID *clsid, const GUID *iid, void **out, void *ctx)
{
    (void)clsid;
    if (!iid || iid->Data4[0] != 0x42) return COM_E_NOINTERFACE;
    if (!out) return COM_E_INVALIDARG;
    *out = ctx;
    g_test_created++;
    return S_OK;
}

int reactos_com_selftest(void)
{
    int ok = 1;
    GUID g1, g2, got, iid_good;
    char str[64];
    unsigned int cookie = 0;
    void *obj = 0;
    unsigned int gi;
    for (gi = 0; gi < sizeof(GUID); gi++) ((unsigned char *)&iid_good)[gi] = 0;
    iid_good.Data4[0] = 0x42;

    /* GUID text round trip */
    if (!com_guid_from_string("{12345678-9ABC-DEF0-1234-56789ABCDEF0}", &g1)) ok = 0;
    if (!com_guid_to_string(&g1, str, sizeof(str))) ok = 0;
    if (!com_guid_from_string(str, &g2) || !com_guid_equal(&g1, &g2)) ok = 0;
    if (str[0] != '{' || str[37] != '}') ok = 0;

    /* CLSID <-> ProgID registration + activation */
    got = g1;
    if (com_progid_from_clsid(&got, str, sizeof(str)) != COM_CLASS_E_CLASSNOTAVAILABLE) ok = 0;
    if (com_register_class(&got, "NT10.Test.Counter", com_test_create, &g_test_object, &cookie) != S_OK) ok = 0;
    if (com_class_count() != 1) ok = 0;
    if (com_clsid_from_progid("nt10.test.counter", &g2) != S_OK || !com_guid_equal(&g1, &g2)) ok = 0;
    got = g1;
    if (com_progid_from_clsid(&got, str, sizeof(str)) != S_OK || !com_streq(str, "NT10.Test.Counter")) ok = 0;
    {
        GUID iid_bad;
        unsigned int i;
        for (i = 0; i < sizeof(GUID); i++) ((unsigned char *)&iid_bad)[i] = 0;
        iid_bad.Data4[0] = 0x11;
        g_test_created = 0;
        if (com_create_instance(&g1, &iid_bad, &obj) != COM_E_NOINTERFACE) ok = 0;
        if (com_get_class_object(&g1, &iid_good, &obj) != S_OK || obj != &g_test_object) ok = 0;
        if (com_create_instance(&g1, &iid_good, &obj) != S_OK || obj != &g_test_object || g_test_created != 2) ok = 0;
    }
    if (com_revoke_class(cookie) != S_OK) ok = 0;
    if (com_create_instance(&g1, &g1, &obj) != COM_CLASS_E_CLASSNOTAVAILABLE) ok = 0;
    if (com_class_count() != 0) ok = 0;

    /* WinRT activation factory registry */
    if (com_get_activation_factory("NT10.Test.Runtime", &iid_good, &obj) != COM_E_UNEXPECTED) ok = 0;
    if (com_winrt_initialize() != S_OK || !com_winrt_is_initialized()) ok = 0;
    if (com_register_activatable_class("NT10.Test.Runtime", com_test_create, &g_test_winrt_factory) != S_OK) ok = 0;
    if (com_get_activation_factory("nt10.test.runtime", &iid_good, &obj) != S_OK || obj != &g_test_winrt_factory) ok = 0;
    if (com_get_activation_factory("NT10.Missing.Runtime", &iid_good, &obj) != COM_CLASS_E_CLASSNOTAVAILABLE) ok = 0;
    if (com_winrt_uninitialize() != S_OK || com_winrt_is_initialized()) ok = 0;
    if (com_get_activation_factory("NT10.Test.Runtime", &iid_good, &obj) != COM_E_UNEXPECTED) ok = 0;

    /* User-mode bridge table: opaque user factory pointers + ProgID + WinRT */
    {
        unsigned int ucookie = 0;
        u64 ufac = 0;
        GUID ug = g1;
        if (com_user_register_class(&ug, "NT10.User.Test", 0x123456789ULL, &ucookie) != S_OK) ok = 0;
        if (ucookie == 0 || com_user_class_count() != 1) ok = 0;
        if (com_user_clsid_from_progid("nt10.user.test", &g2) != S_OK || !com_guid_equal(&ug, &g2)) ok = 0;
        if (com_user_progid_from_clsid(&ug, str, sizeof(str)) != S_OK || !com_streq(str, "NT10.User.Test")) ok = 0;
        if (com_user_get_class_object(&ug, &ufac) != S_OK || ufac != 0x123456789ULL) ok = 0;
        if (com_user_revoke_class(ucookie) != S_OK || com_user_class_count() != 0) ok = 0;
        if (com_user_register_class(&ug, "NT10.User.Test", 0x123456789ULL, &ucookie) != S_OK) ok = 0;
        if (com_user_revoke_class(ucookie) != S_OK) ok = 0;
        if (com_winrt_initialize() != S_OK) ok = 0;
        if (com_user_winrt_register("NT10.User.Runtime", 0xABCDEFULL) != S_OK) ok = 0;
        if (com_user_winrt_get_factory("nt10.user.runtime", &ufac) != S_OK || ufac != 0xABCDEFULL) ok = 0;
        if (com_user_winrt_get_factory("NT10.User.Missing", &ufac) != COM_CLASS_E_CLASSNOTAVAILABLE) ok = 0;
        if (com_winrt_uninitialize() != S_OK) ok = 0;
        if (com_user_winrt_get_factory("NT10.User.Runtime", &ufac) != COM_E_UNEXPECTED) ok = 0;
        /* clear the test winrt user entry to keep the table clean */
        {
            unsigned int ui;
            for (ui = 0; ui < COM_USER_MAX; ui++)
                if (g_user_classes[ui].in_use && g_user_classes[ui].is_winrt &&
                    com_streq(g_user_classes[ui].progid, "NT10.User.Runtime"))
                    g_user_classes[ui].in_use = 0;
        }
    }

    kprintf("[reactos-port] COM/WinRT activation core + user bridge (GUID, COM registry/ProgID/CoCreateInstance, WinRT, opaque user factory table) : %s\n",
            ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
