/* reactos_env_sync.c — selective ReactOS ports (round 13):
 *   - Environment block APIs adapted from ReactOS sdk/lib/rtl/env.c
 *     (RtlCreateEnvironment / Destroy / Query / Expand / SetVariable /
 *      SetCurrentEnvironment).  NT10 allocates env blocks from the kernel
 *      pool instead of NtAllocateVirtualMemory; the block format is the
 *      standard UTF-16 double-NUL NAME=VALUE block.
 *   - Critical-section and SRW-lock API surface adapted from ReactOS
 *     sdk/lib/rtl/critical.c and srw.c for NT10's single-ring3-thread model.
 *     Critical sections support recursion and owner tracking; SRW locks use
 *     an atomic opaque word with exclusive/shared/try semantics.  Wait paths
 *     spin instead of blocking on dispatcher objects (documented limit).
 *
 * License: GPL-2.0-or-later (same as ReactOS port notice in this repo).
 */
#include "nt10.h"
#include "compat_abi.h"

#define EXPORT __declspec(dllexport)

#define STATUS_VARIABLE_NOT_FOUND 0xC0000100u
#define STATUS_INVALID_SID        0xC0000078u
#define STATUS_NO_MEMORY          0xC0000017u

static void r13_cpu_relax(void);

/* ---------------- small wide-string helpers ---------------- */
static u64 r13_wlen(const WCHAR *s)
{
    u64 n = 0;
    if (!s) return 0;
    while (s[n]) n++;
    return n;
}

static int r13_weq_ci(const WCHAR *a, const WCHAR *b, u64 n)
{
    u64 i;
    for (i = 0; i < n; i++) {
        u32 ca = a[i], cb = b[i];
        if (ca >= 'a' && ca <= 'z') ca -= 32;
        if (cb >= 'a' && cb <= 'z') cb -= 32;
        if (ca != cb) return 0;
    }
    return 1;
}

static int r13_starts_ci(const WCHAR *s, const WCHAR *prefix)
{
    u64 n = r13_wlen(prefix), i;
    for (i = 0; i < n; i++) {
        if (!s[i]) return 0;
        WCHAR a = s[i], b = prefix[i];
        if (a >= 'a' && a <= 'z') a -= 32;
        if (b >= 'a' && b <= 'z') b -= 32;
        if (a != b) return 0;
    }
    return 1;
}

static void r13_wcopy(WCHAR *dst, const WCHAR *src, u64 n)
{
    u64 i;
    for (i = 0; i < n; i++) dst[i] = src[i];
}

/* ---------------- environment block registry ---------------- */
#define ENV_MAX_RECS 64
typedef struct { WCHAR *ptr; u64 cap; } env_rec_t;
static env_rec_t g_env_recs[ENV_MAX_RECS];

static void env_reg_add(WCHAR *p, u64 cap)
{
    int i;
    for (i = 0; i < ENV_MAX_RECS; i++) {
        if (!g_env_recs[i].ptr) { g_env_recs[i].ptr = p; g_env_recs[i].cap = cap; return; }
    }
}

static env_rec_t *env_reg_find(WCHAR *p)
{
    int i;
    for (i = 0; i < ENV_MAX_RECS; i++)
        if (g_env_recs[i].ptr == p) return &g_env_recs[i];
    return 0;
}

static u64 env_reg_cap(WCHAR *p)
{
    env_rec_t *r = env_reg_find(p);
    return r ? r->cap : 0;
}

static void env_reg_forget(WCHAR *p)
{
    env_rec_t *r = env_reg_find(p);
    if (r) { r->ptr = 0; r->cap = 0; }
}

static WCHAR *env_block_alloc(u64 cap)
{
    WCHAR *p;
    if (cap < 256) cap = 256;
    p = (WCHAR *)kmalloc(cap);
    if (!p) return 0;
    memset(p, 0, (u64)cap);
    env_reg_add(p, cap);
    return p;
}

static void env_block_free(WCHAR *p)
{
    env_rec_t *r;
    if (!p) return;
    r = env_reg_find(p);
    if (!r) return; /* externally owned block: do not kfree */
    r->ptr = 0; r->cap = 0;
    kfree(p);
}

/* Total WCHARs through and including the final terminator.  Empty block = 1. */
static u64 env_block_len(const WCHAR *env)
{
    const WCHAR *p = env;
    if (!env) return 0;
    while (*p) {
        u64 n = r13_wlen(p);
        p += n + 1;
    }
    return (u64)(p - env) + 1;
}

static WCHAR *env_current_from_peb(void)
{
    u64 peb = ps_get_peb();
    u64 pp;
    if (!peb) return 0;
    pp = *(volatile u64 *)(peb + 0x20);
    if (!pp) return 0;
    return (WCHAR *)(*(volatile u64 *)(pp + 0x80));
}

static void env_set_current_peb(WCHAR *env)
{
    u64 peb = ps_get_peb();
    u64 pp;
    if (!peb) return;
    pp = *(volatile u64 *)(peb + 0x20);
    if (!pp) return;
    *(volatile u64 *)(pp + 0x80) = (u64)env;
}

EXPORT u32 RtlCreateEnvironment(u8 Inherit, WCHAR **OutEnvironment)
{
    u64 cap = 4096;
    WCHAR *blk;
    WCHAR *cur;
    if (!OutEnvironment) return STATUS_INVALID_PARAMETER;
    *OutEnvironment = 0;
    cur = Inherit ? env_current_from_peb() : 0;
    if (cur) {
        u64 need = env_block_len(cur) * 2 + 2;
        if (need > cap) cap = (need + 4095) & ~4095ULL;
    }
    blk = env_block_alloc(cap);
    if (!blk) return STATUS_NO_MEMORY;
    if (cur) {
        u64 n = env_block_len(cur);
        if (n * 2 + 2 > cap) n = (cap - 2) / 2;
        r13_wcopy(blk, cur, n);
        blk[n] = 0;
    }
    *OutEnvironment = blk;
    return STATUS_SUCCESS;
}

EXPORT void RtlDestroyEnvironment(WCHAR *Environment)
{
    env_block_free(Environment);
}

EXPORT u32 RtlQueryEnvironmentVariable(void *Environment,
                                       WCHAR *Name, u64 NameLength,
                                       WCHAR *Value, u64 ValueLength,
                                       u64 *ReturnLength)
{
    WCHAR *env = (WCHAR *)Environment;
    WCHAR *e;
    if (ReturnLength) *ReturnLength = 0;
    if (!Name || !NameLength) return STATUS_INVALID_PARAMETER;
    if (!env) env = env_current_from_peb();
    if (!env) return STATUS_VARIABLE_NOT_FOUND;
    e = env;
    while (*e) {
        WCHAR *name = e;
        WCHAR *val;
        WCHAR *vend;
        u64 nlen;
        while (*e && *e != '=') e++;
        if (*e != '=') { e += r13_wlen(e) + 1; continue; }
        nlen = (u64)(e - name);
        val = e + 1;
        vend = val;
        while (*vend) vend++;
        if (nlen == NameLength && r13_weq_ci(name, Name, nlen)) {
            u64 vlen = (u64)(vend - val);
            if (ReturnLength) *ReturnLength = vlen;
            if (vlen < ValueLength) {
                if (Value) {
                    r13_wcopy(Value, val, vlen);
                    Value[vlen] = 0;
                }
                return STATUS_SUCCESS;
            }
            if (Value && ValueLength) Value[0] = 0;
            if (ReturnLength) *ReturnLength = vlen + 1;
            return STATUS_BUFFER_TOO_SMALL;
        }
        e = vend + 1;
    }
    return STATUS_VARIABLE_NOT_FOUND;
}

EXPORT u32 RtlQueryEnvironmentVariable_U(void *Environment,
                                         UNICODE_STRING *Name,
                                         UNICODE_STRING *Value)
{
    u32 st;
    u64 ret = 0;
    if (!Name || !Value) return STATUS_INVALID_PARAMETER;
    st = RtlQueryEnvironmentVariable(Environment, Name->Buffer,
                                     Name->Length / 2,
                                     Value->Buffer,
                                     Value->MaximumLength / 2, &ret);
    if (ret > 0xFFFF) return STATUS_UNSUCCESSFUL;
    if (st == STATUS_BUFFER_TOO_SMALL) ret--;
    Value->Length = (USHORT)(ret * 2);
    return st;
}

/* Build a new env block in dst.  Copies [0, start), replaces [start, start+old_ent)
 * with NAME=VALUE\0 (when new_name_len != 0), copies the tail including the
 * final terminator.  Returns total WCHARs written including final NUL. */
static u64 env_build_block(WCHAR *dst, const WCHAR *src, u64 src_total,
                           u64 start, u64 old_ent,
                           const WCHAR *new_name, u64 new_name_len,
                           const WCHAR *new_val, u64 new_val_len)
{
    u64 o = 0, tail_start, tail_len, i;
    for (i = 0; i < start; i++) dst[o++] = src[i];
    if (new_name && new_name_len) {
        for (i = 0; i < new_name_len; i++) dst[o++] = new_name[i];
        dst[o++] = (WCHAR)'=';
        for (i = 0; i < new_val_len; i++) dst[o++] = new_val[i];
        dst[o++] = 0;
    }
    tail_start = start + old_ent;
    tail_len = 0;
    if (src_total) {
        if (tail_start >= src_total) tail_start = src_total - 1;
        tail_len = src_total - tail_start;
        for (i = 0; i < tail_len; i++) dst[o++] = src[tail_start + i];
    }
    /* A well-formed block ends with an entry NUL followed by a final NUL.
     * When there is no source tail (new/empty block) append the final NUL. */
    if (tail_len == 0) dst[o++] = 0;
    if (o < 2) dst[o++] = 0;
    return o;
}

EXPORT u32 RtlSetEnvironmentVariable(WCHAR **Environment,
                                     UNICODE_STRING *Name,
                                     UNICODE_STRING *Value)
{
    WCHAR *env = 0;
    int from_peb = 0;
    u64 env_total = 0, start = 0, old_ent = 0, found = 0, append_at;
    u64 nlen = 0, vlen = 0, need_chars, need_bytes;
    WCHAR *new_blk = 0, *dst;
    const WCHAR *new_name = 0, *new_val = 0;
    u32 st = STATUS_SUCCESS;

    if (!Name || Name->Length < 2 || !Name->Buffer) return STATUS_INVALID_PARAMETER;
    nlen = Name->Length / 2;
    for (u64 i = 1; i < nlen; i++)
        if (Name->Buffer[i] == '=') return STATUS_INVALID_PARAMETER;
    if (Value && Value->Buffer) {
        vlen = Value->Length / 2;
        new_val = Value->Buffer;
    }

    if (Environment) {
        env = *Environment;
    } else {
        /* ReactOS semantics: Environment == NULL edits the PEB environment;
         * Environment != NULL with *Environment == NULL creates a new block
         * and stores it through the out pointer. */
        env = env_current_from_peb();
        from_peb = 1;
    }

    if (env && *env) {
        WCHAR *e = env;
        env_total = env_block_len(env);
        while (*e) {
            WCHAR *name = e;
            while (*e && *e != '=') e++;
            if (*e != '=') { e += r13_wlen(e) + 1; continue; }
            u64 n = (u64)(e - name);
            WCHAR *vend = e + 1;
            while (*vend) vend++;
            u64 elen = (u64)(vend - e) + 1; /* includes NUL */
            if (n == nlen && r13_weq_ci(name, Name->Buffer, n)) {
                found = 1;
                start = (u64)(name - env);
                old_ent = elen;
                break;
            }
            e = vend + 1;
        }
        if (!found) {
            start = env_total - 1; /* before final NUL, after last entry's NUL */
            old_ent = 0;
        }
    } else {
        env_total = 0;
        start = 0;
        old_ent = 0;
    }

    /* If Value is NULL/empty and variable didn't exist: nothing to do. */
    if (!new_val && !found) return STATUS_SUCCESS;
    if (new_val && !Value->Buffer) new_val = 0;

    {
        const WCHAR *nn = new_val ? Name->Buffer : 0;
        u64 nnl = new_val ? nlen : 0;
        u64 nvl = new_val ? vlen : 0;
        u64 tail_len = 0;
        u64 ncap;
        if (env_total) {
            if (start + old_ent < env_total) tail_len = env_total - (start + old_ent);
            else tail_len = 1;
        }
        need_chars = start + (new_val ? (nlen + 1 + vlen + 1) : 0) + tail_len;
        if (tail_len == 0) need_chars += 1;
        if (need_chars < 2) need_chars = 2;
        need_bytes = need_chars * 2 + 4;
        ncap = (need_bytes + 4095) & ~4095ULL;
        new_blk = env_block_alloc(ncap);
        if (!new_blk) return STATUS_NO_MEMORY;
        dst = new_blk;
        env_build_block(dst, env, env_total, start, old_ent, nn, nnl, new_val, nvl);
        if (env) {
            WCHAR *old = env;
            env_block_free(old);
        }
        if (Environment) *Environment = new_blk;
        if (from_peb) env_set_current_peb(new_blk);
    }
    return st;
}

/* PEB lock: ReactOS uses Peb->FastPebLock; NT10 uses a kernel-side atomic
 * lock (single ring3 thread today) so environment updates remain serialized. */
static volatile u32 g_r13_peb_lock;
EXPORT void RtlAcquirePebLock(void)
{
    while (__atomic_exchange_n(&g_r13_peb_lock, 1, __ATOMIC_ACQUIRE)) r13_cpu_relax();
}
EXPORT void RtlReleasePebLock(void)
{
    __atomic_store_n(&g_r13_peb_lock, 0, __ATOMIC_RELEASE);
}

EXPORT u8 RtlTryAcquirePebLock(void)
{
    return __atomic_exchange_n(&g_r13_peb_lock, 1, __ATOMIC_ACQUIRE) == 0 ? 1 : 0;
}

/* Length-taking variant used by original ntdll!RtlSetEnvironmentVariable:
 * REA round13 shows the Windows export is a thin wrapper passing
 * NameLength/ValueLength in characters to RtlSetEnvironmentVar. */
EXPORT u32 RtlSetEnvironmentVar(WCHAR **Environment, WCHAR *Name, u64 NameLength,
                                WCHAR *Value, u64 ValueLength)
{
    UNICODE_STRING n, v;
    if (!Name || !NameLength || NameLength > 0x7FFF) return STATUS_INVALID_PARAMETER;
    n.Buffer = Name;
    n.Length = (USHORT)(NameLength * 2);
    n.MaximumLength = n.Length;
    if (Value) {
        if (ValueLength > 0x7FFF) return STATUS_INVALID_PARAMETER;
        v.Buffer = Value;
        v.Length = (USHORT)(ValueLength * 2);
        v.MaximumLength = v.Length;
        return RtlSetEnvironmentVariable(Environment, &n, &v);
    }
    return RtlSetEnvironmentVariable(Environment, &n, 0);
}

EXPORT void RtlSetCurrentEnvironment(WCHAR *NewEnvironment, WCHAR **OldEnvironment)
{
    WCHAR *old = env_current_from_peb();
    if (OldEnvironment) *OldEnvironment = old;
    env_set_current_peb(NewEnvironment);
}

EXPORT u32 RtlSetEnvironmentStrings(WCHAR *NewEnvironment, u32 NewEnvironmentSize)
{
    (void)NewEnvironment; (void)NewEnvironmentSize;
    return STATUS_NOT_IMPLEMENTED;
}

EXPORT u32 RtlExpandEnvironmentStrings(void *Environment,
                                       const WCHAR *SourceBuffer, u64 SourceLength,
                                       WCHAR *Destination, u64 DestMax,
                                       u64 *Length)
{
    const WCHAR *src = SourceBuffer;
    WCHAR *dst = Destination;
    u64 rem = SourceLength, drem = DestMax, out = 0;
    u32 ret = STATUS_SUCCESS;

    while (rem) {
        if (*src != '%') {
            const WCHAR *run = src;
            u64 n = 0;
            while (n < rem && src[n] != '%') n++;
            if (drem) {
                u64 cp = n;
                if (cp > drem) { cp = drem; ret = STATUS_BUFFER_TOO_SMALL; }
                r13_wcopy(dst, run, cp);
                dst += cp; drem -= cp; out += cp;
            } else ret = STATUS_BUFFER_TOO_SMALL;
            src += n; rem -= n;
        } else {
            u64 tail = rem - 1;
            const WCHAR *end = src + 1;
            while (tail && *end != '%') { end++; tail--; }
            if (tail) {
                UNICODE_STRING var, val;
                u32 st;
                var.Buffer = (WCHAR *)(src + 1);
                var.Length = (USHORT)((u64)(end - (src + 1)) * 2);
                var.MaximumLength = var.Length;
                val.Buffer = drem ? dst : 0;
                val.Length = 0;
                val.MaximumLength = (USHORT)(drem * 2);
                st = RtlQueryEnvironmentVariable_U(Environment, &var, &val);
                if (st == STATUS_SUCCESS || st == STATUS_BUFFER_TOO_SMALL) {
                    u64 vch = val.Length / 2;
                    if (st == STATUS_SUCCESS) {
                        dst += vch; out += vch; drem -= vch;
                    } else {
                        ret = STATUS_BUFFER_TOO_SMALL;
                        drem = 0;
                    }
                    src = end + 1;
                    rem = (u64)((SourceBuffer + SourceLength) - src);
                    continue;
                } else {
                    u64 lit = (u64)(end - src) + 1;
                    if (drem) {
                        u64 cp = lit;
                        if (cp > drem) { cp = drem; ret = STATUS_BUFFER_TOO_SMALL; }
                        r13_wcopy(dst, src, cp);
                        dst += cp; drem -= cp; out += cp;
                    } else ret = STATUS_BUFFER_TOO_SMALL;
                    src += lit; rem -= lit;
                    continue;
                }
            } else {
                if (drem) {
                    u64 cp = rem;
                    if (cp > drem) { cp = drem; ret = STATUS_BUFFER_TOO_SMALL; }
                    r13_wcopy(dst, src, cp);
                    dst += cp; drem -= cp; out += cp;
                } else ret = STATUS_BUFFER_TOO_SMALL;
                src += rem; rem = 0;
            }
        }
    }
    if (drem) {
        *dst = 0;
        out++;
    } else {
        ret = STATUS_BUFFER_TOO_SMALL;
    }
    if (Length) *Length = out;
    return ret;
}

EXPORT u32 RtlExpandEnvironmentStrings_U(void *Environment,
                                         UNICODE_STRING *SourceString,
                                         UNICODE_STRING *DestinationString,
                                         u32 *ReturnLength)
{
    u64 result = 0;
    u32 st;
    if (!SourceString || !DestinationString) return STATUS_INVALID_PARAMETER;
    st = RtlExpandEnvironmentStrings(Environment,
                                     SourceString->Buffer, SourceString->Length / 2,
                                     DestinationString->Buffer, DestinationString->MaximumLength / 2,
                                     &result);
    if (result > 0xFFFF) { st = STATUS_UNSUCCESSFUL; result = 0; }
    if (st == STATUS_SUCCESS)
        DestinationString->Length = (USHORT)(result * 2 - 2);
    if (ReturnLength) *ReturnLength = (u32)(result * 2);
    return st;
}

/* ---------------- critical section ---------------- */
typedef struct {
    void *DebugInfo;      /* +0x00 */
    i32 LockCount;        /* +0x08 : -1 unlocked, >=0 owner holds */
    i32 RecursionCount;   /* +0x0C */
    u64 OwningThread;     /* +0x10 */
    u64 LockSemaphore;    /* +0x18 */
    u64 SpinCount;        /* +0x20 */
} r13_cs_t;

static u64 r13_current_tid(void)
{
    u64 teb = ps_get_teb();
    if (teb) return *(volatile u64 *)(teb + 0x48);
    return 1;
}

static void r13_cpu_relax(void) { __asm__ __volatile__("pause"); }

EXPORT u32 RtlInitializeCriticalSectionEx(void *CriticalSection, u32 SpinCount, u32 Flags)
{
    r13_cs_t *cs = (r13_cs_t *)CriticalSection;
    (void)Flags;
    if (!cs) return STATUS_INVALID_PARAMETER;
    memset(cs, 0, sizeof(*cs));
    cs->LockCount = -1;
    cs->SpinCount = SpinCount & 0x00FFFFFFu;
    return STATUS_SUCCESS;
}

EXPORT u32 RtlInitializeCriticalSection(void *CriticalSection)
{
    return RtlInitializeCriticalSectionEx(CriticalSection, 0, 0);
}

EXPORT u32 RtlInitializeCriticalSectionAndSpinCount(void *CriticalSection, u32 SpinCount)
{
    return RtlInitializeCriticalSectionEx(CriticalSection, SpinCount, 0);
}

EXPORT u32 RtlSetCriticalSectionSpinCount(void *CriticalSection, u32 SpinCount)
{
    r13_cs_t *cs = (r13_cs_t *)CriticalSection;
    u32 old;
    if (!cs) return 0;
    old = (u32)cs->SpinCount;
    cs->SpinCount = SpinCount & 0x00FFFFFFu;
    return old;
}

EXPORT void RtlEnterCriticalSection(void *CriticalSection)
{
    r13_cs_t *cs = (r13_cs_t *)CriticalSection;
    u64 tid;
    if (!cs) return;
    tid = r13_current_tid();
    if (cs->OwningThread == tid && tid != 0) {
        cs->RecursionCount++;
        cs->LockCount++;
        return;
    }
    for (;;) {
        i32 expect = -1;
        if (__atomic_compare_exchange_n(&cs->LockCount, &expect, 0, 0,
                                        __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
            cs->OwningThread = tid;
            cs->RecursionCount = 1;
            return;
        }
        if (cs->OwningThread == tid && tid != 0) {
            cs->RecursionCount++;
            cs->LockCount++;
            return;
        }
        r13_cpu_relax();
    }
}

EXPORT u8 RtlTryEnterCriticalSection(void *CriticalSection)
{
    r13_cs_t *cs = (r13_cs_t *)CriticalSection;
    u64 tid;
    i32 expect = -1;
    if (!cs) return 0;
    tid = r13_current_tid();
    if (cs->OwningThread == tid && tid != 0) {
        cs->RecursionCount++;
        cs->LockCount++;
        return 1;
    }
    if (__atomic_compare_exchange_n(&cs->LockCount, &expect, 0, 0,
                                    __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
        cs->OwningThread = tid;
        cs->RecursionCount = 1;
        return 1;
    }
    return 0;
}

EXPORT void RtlLeaveCriticalSection(void *CriticalSection)
{
    r13_cs_t *cs = (r13_cs_t *)CriticalSection;
    u64 tid;
    if (!cs) return;
    tid = r13_current_tid();
    if (cs->OwningThread != tid) return;
    cs->RecursionCount--;
    cs->LockCount--;
    if (cs->RecursionCount <= 0) {
        cs->OwningThread = 0;
        cs->RecursionCount = 0;
        __atomic_store_n(&cs->LockCount, -1, __ATOMIC_RELEASE);
    }
}

EXPORT u8 RtlIsCriticalSectionLocked(void *CriticalSection)
{
    r13_cs_t *cs = (r13_cs_t *)CriticalSection;
    if (!cs) return 0;
    return cs->OwningThread != 0 ? 1 : 0;
}

EXPORT u8 RtlIsCriticalSectionLockedByThread(void *CriticalSection)
{
    r13_cs_t *cs = (r13_cs_t *)CriticalSection;
    u64 tid;
    if (!cs) return 0;
    tid = r13_current_tid();
    return (cs->OwningThread != 0 && cs->OwningThread == tid) ? 1 : 0;
}

EXPORT u32 RtlGetCriticalSectionRecursionCount(void *CriticalSection)
{
    r13_cs_t *cs = (r13_cs_t *)CriticalSection;
    if (!cs || cs->RecursionCount <= 0) return 0;
    return (u32)cs->RecursionCount;
}

EXPORT u64 RtlQueryCriticalSectionOwner(void *CriticalSection)
{
    r13_cs_t *cs = (r13_cs_t *)CriticalSection;
    if (!cs) return 0;
    return cs->OwningThread;
}

EXPORT void RtlDeleteCriticalSection(void *CriticalSection)
{
    r13_cs_t *cs = (r13_cs_t *)CriticalSection;
    if (!cs) return;
    cs->DebugInfo = 0;
    cs->OwningThread = 0;
    cs->LockSemaphore = 0;
    cs->RecursionCount = 0;
    __atomic_store_n(&cs->LockCount, -1, __ATOMIC_RELEASE);
}

/* ---------------- SRW lock (opaque 64-bit word) ---------------- */
#define R13_SRW_EXCL (1ULL << 63)

EXPORT void RtlInitializeSRWLock(void *SRWLock)
{
    if (SRWLock) __atomic_store_n((u64 *)SRWLock, 0, __ATOMIC_RELEASE);
}

EXPORT void RtlAcquireSRWLockExclusive(void *SRWLock)
{
    u64 *p = (u64 *)SRWLock;
    if (!p) return;
    for (;;) {
        u64 expect = 0;
        if (__atomic_compare_exchange_n(p, &expect, R13_SRW_EXCL, 0,
                                        __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
            return;
        r13_cpu_relax();
    }
}

EXPORT u8 RtlTryAcquireSRWLockExclusive(void *SRWLock)
{
    u64 *p = (u64 *)SRWLock;
    u64 expect = 0;
    if (!p) return 0;
    return __atomic_compare_exchange_n(p, &expect, R13_SRW_EXCL, 0,
                                       __ATOMIC_ACQUIRE, __ATOMIC_RELAXED) ? 1 : 0;
}

EXPORT void RtlReleaseSRWLockExclusive(void *SRWLock)
{
    u64 *p = (u64 *)SRWLock;
    if (p) __atomic_store_n(p, 0, __ATOMIC_RELEASE);
}

EXPORT void RtlAcquireSRWLockShared(void *SRWLock)
{
    u64 *p = (u64 *)SRWLock;
    if (!p) return;
    for (;;) {
        u64 v = __atomic_load_n(p, __ATOMIC_RELAXED);
        if (!(v & R13_SRW_EXCL)) {
            if (__atomic_compare_exchange_n(p, &v, v + 1, 0,
                                            __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
                return;
        }
        r13_cpu_relax();
    }
}

EXPORT u8 RtlTryAcquireSRWLockShared(void *SRWLock)
{
    u64 *p = (u64 *)SRWLock;
    u64 v;
    if (!p) return 0;
    v = __atomic_load_n(p, __ATOMIC_RELAXED);
    if (v & R13_SRW_EXCL) return 0;
    return __atomic_compare_exchange_n(p, &v, v + 1, 0,
                                       __ATOMIC_ACQUIRE, __ATOMIC_RELAXED) ? 1 : 0;
}

EXPORT void RtlReleaseSRWLockShared(void *SRWLock)
{
    u64 *p = (u64 *)SRWLock;
    if (p) __atomic_sub_fetch(p, 1, __ATOMIC_RELEASE);
}

/* ---------------- selftests ---------------- */
static int r13_test_env(void)
{
    WCHAR *env = 0, *big = 0;
    UNICODE_STRING name, val, out;
    WCHAR wname[8], wval[32], wout[64], wsrc[32];
    u32 st;
    int ok = 1;
    u64 ret = 0;

    st = RtlCreateEnvironment(0, &env);
    if (st != 0 || !env) return 0;

    t_unicode_init(&name, (const WCHAR *)0);
    /* A=1 */
    wname[0]='A'; wname[1]=0;
    wval[0]='1'; wval[1]=0;
    name.Buffer = wname; name.Length = 2; name.MaximumLength = 4;
    val.Buffer = wval; val.Length = 2; val.MaximumLength = 4;
    if (RtlSetEnvironmentVariable(&env, &name, &val) != 0) ok = 0;

    /* B=hello */
    wname[0]='B'; wname[1]=0; name.Length = 2;
    wval[0]='h'; wval[1]='e'; wval[2]='l'; wval[3]='l'; wval[4]='o'; wval[5]=0;
    val.Length = 10; val.MaximumLength = 12;
    if (RtlSetEnvironmentVariable(&env, &name, &val) != 0) ok = 0;

    /* query b (case-insensitive) */
    wname[0]='b'; wname[1]=0; name.Length = 2;
    out.Buffer = wout; out.Length = 0; out.MaximumLength = sizeof(wout);
    memset(wout, 0, sizeof(wout));
    st = RtlQueryEnvironmentVariable_U(env, &name, &out);
    if (st != 0 || out.Length != 10) ok = 0;
    if (wout[0] != 'h' || wout[4] != 'o' || wout[5] != 0) ok = 0;

    /* expand "x%B%-%A%" with %A% missing? A exists -> xhello-1 */
    {
        wsrc[0]='x'; wsrc[1]='%'; wsrc[2]='B'; wsrc[3]='%'; wsrc[4]='-'; wsrc[5]='%'; wsrc[6]='A'; wsrc[7]='%'; wsrc[8]=0;
        out.Buffer = wout; out.Length = 0; out.MaximumLength = sizeof(wout);
        memset(wout, 0, sizeof(wout));
        st = RtlExpandEnvironmentStrings_U(env, &(UNICODE_STRING){16, 18, 0, wsrc}, &out, 0);
        if (st != 0) ok = 0;
        if (out.Length != 16 || wout[0] != 'x' || wout[1] != 'h' || wout[5] != 'o' || wout[6] != '-' || wout[7] != '1' || wout[8] != 0) ok = 0;
    }
    /* unknown variable remains literal */
    wsrc[0]='%'; wsrc[1]='N'; wsrc[2]='O'; wsrc[3]='P'; wsrc[4]='E'; wsrc[5]='%'; wsrc[6]=0;
    out.Buffer = wout; out.Length = 0; out.MaximumLength = sizeof(wout);
    memset(wout, 0, sizeof(wout));
    st = RtlExpandEnvironmentStrings_U(env, &(UNICODE_STRING){12, 14, 0, wsrc}, &out, 0);
    if (st != 0 || out.Length != 12 || wout[0] != '%' || wout[5] != '%') ok = 0;

    /* grow path: set a long 3000-char value */
    big = (WCHAR *)kmalloc(3002 * 2);
    if (!big) ok = 0;
    if (big) {
        for (u32 i = 0; i < 3000; i++) big[i] = (WCHAR)('a' + (i % 26));
        big[3000] = 0;
        wname[0]='C'; wname[1]=0; name.Length = 2; name.Buffer = wname;
        val.Buffer = big; val.Length = 6000; val.MaximumLength = 6004;
        if (RtlSetEnvironmentVariable(&env, &name, &val) != 0) ok = 0;
        out.Buffer = wout; out.Length = 0; out.MaximumLength = 4;
        st = RtlQueryEnvironmentVariable_U(env, &name, &out);
        if (st != 0xC0000023u || out.Length != 6000) ok = 0;
        kfree(big);
    }

    /* delete A */
    wname[0]='A'; wname[1]=0; name.Length = 2; name.Buffer = wname;
    if (RtlSetEnvironmentVariable(&env, &name, 0) != 0) ok = 0;
    out.Buffer = wout; out.Length = 0; out.MaximumLength = sizeof(wout);
    st = RtlQueryEnvironmentVariable_U(env, &name, &out);
    if (st != STATUS_VARIABLE_NOT_FOUND) ok = 0;
    if (RtlQueryEnvironmentVariable(env, wname, 1, wout, sizeof(wout), &ret) != STATUS_VARIABLE_NOT_FOUND) ok = 0;

    /* length-taking wrapper + PEB lock roundtrip */
    {
        WCHAR dn[2], dv[4];
        dn[0]='D'; dn[1]=0; dv[0]='o'; dv[1]='k'; dv[2]=0;
        if (RtlSetEnvironmentVar(&env, dn, 1, dv, 2) != 0) ok = 0;
        out.Buffer = wout; out.Length = 0; out.MaximumLength = sizeof(wout);
        memset(wout, 0, sizeof(wout));
        if (RtlQueryEnvironmentVariable_U(env, &(UNICODE_STRING){2, 4, 0, dn}, &out) != 0) ok = 0;
        if (out.Length != 4 || wout[0] != 'o' || wout[1] != 'k' || wout[2] != 0) ok = 0;
        RtlAcquirePebLock();
        RtlReleasePebLock();
    }
    /* Environment != NULL with *Environment == NULL must allocate + store */
    {
        WCHAR *nullenv = 0;
        WCHAR en[2], ev[2];
        en[0]='E'; en[1]=0; ev[0]='1'; ev[1]=0;
        if (RtlSetEnvironmentVar(&nullenv, en, 1, ev, 1) != 0) ok = 0;
        if (!nullenv) ok = 0;
        if (ok) {
            out.Buffer = wout; out.Length = 0; out.MaximumLength = sizeof(wout);
            memset(wout, 0, sizeof(wout));
            if (RtlQueryEnvironmentVariable_U(nullenv, &(UNICODE_STRING){2, 4, 0, en}, &out) != 0) ok = 0;
            if (out.Length != 2 || wout[0] != '1' || wout[1] != 0) ok = 0;
        }
        if (nullenv) RtlDestroyEnvironment(nullenv);
    }
    RtlDestroyEnvironment(env);
    kprintf("[reactos-port] RTL environment block (create/query/expand/set/grow/delete) : %s\n",
            ok ? "PASS" : "FAIL");
    return ok;
}

static int r13_test_sync(void)
{
    u64 cs[6];
    u64 srw = 0;
    int ok = 1;
    memset(cs, 0xCC, sizeof(cs));
    if (RtlInitializeCriticalSectionEx(cs, 0x1234, 0) != 0) ok = 0;
    if (RtlTryEnterCriticalSection(cs) != 1) ok = 0;
    if (RtlTryEnterCriticalSection(cs) != 1) ok = 0; /* recursive */
    RtlLeaveCriticalSection(cs);
    RtlLeaveCriticalSection(cs);
    if (RtlTryEnterCriticalSection(cs) != 1) ok = 0;
    RtlLeaveCriticalSection(cs);
    if (RtlSetCriticalSectionSpinCount(cs, 0x2000) != 0x1234) ok = 0;
    RtlEnterCriticalSection(cs);
    RtlEnterCriticalSection(cs);
    RtlLeaveCriticalSection(cs);
    RtlLeaveCriticalSection(cs);
    if (RtlIsCriticalSectionLocked(cs) != 0) ok = 0;
    RtlEnterCriticalSection(cs);
    RtlEnterCriticalSection(cs);
    if (RtlIsCriticalSectionLocked(cs) != 1) ok = 0;
    if (RtlIsCriticalSectionLockedByThread(cs) != 1) ok = 0;
    if (RtlGetCriticalSectionRecursionCount(cs) != 2) ok = 0;
    if (RtlQueryCriticalSectionOwner(cs) == 0) ok = 0;
    RtlLeaveCriticalSection(cs);
    RtlLeaveCriticalSection(cs);
    if (RtlIsCriticalSectionLocked(cs) != 0) ok = 0;
    RtlDeleteCriticalSection(cs);
    if (RtlTryAcquirePebLock() != 1) ok = 0;
    if (RtlTryAcquirePebLock() != 0) ok = 0;
    RtlReleasePebLock();

    RtlInitializeSRWLock(&srw);
    if (srw != 0) ok = 0;
    if (RtlTryAcquireSRWLockShared(&srw) != 1) ok = 0;
    if (RtlTryAcquireSRWLockShared(&srw) != 1) ok = 0;
    if (RtlTryAcquireSRWLockExclusive(&srw) != 0) ok = 0;
    RtlReleaseSRWLockShared(&srw);
    RtlReleaseSRWLockShared(&srw);
    if (srw != 0) ok = 0;
    if (RtlTryAcquireSRWLockExclusive(&srw) != 1) ok = 0;
    if (RtlTryAcquireSRWLockShared(&srw) != 0) ok = 0;
    RtlReleaseSRWLockExclusive(&srw);
    RtlAcquireSRWLockExclusive(&srw);
    RtlReleaseSRWLockExclusive(&srw);
    RtlAcquireSRWLockShared(&srw);
    RtlReleaseSRWLockShared(&srw);
    if (srw != 0) ok = 0;

    kprintf("[reactos-port] RTL critical section + SRW lock primitives : %s\n",
            ok ? "PASS" : "FAIL");
    return ok;
}

int reactos_env_sync_selftest(void)
{
    int fail = 0;
    fail += r13_test_env() ? 0 : 1;
    fail += r13_test_sync() ? 0 : 1;
    return fail;
}
