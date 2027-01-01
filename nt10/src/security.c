/* security.c — 与 Win10 PE LoadConfig / GuardCF 对齐的安全 cookie、CFG 指针槽与
 * 真实 GFIDS 目标校验器。
 *
 * 自研代码：
 *  - __security_cookie / __security_cookie_complement / __stack_chk_guard 供
 *    -fstack-protector-strong 与 LoadConfig.SecurityCookie 使用；
 *  - __guard_check_icall_fptr / __guard_dispatch_icall_fptr 与兼容别名
 *    g_nt10_guard_* 指向 arch.S 中的 CFG 检查/分发入口；
 *  - g_nt10_image_base / g_nt10_gfids_table / g_nt10_gfids_count 由 pe10ify
 *    在最终映像中填入实际运行时基址（带 DIR64 重定位）、GFIDS 表 VA 与条目数；
 *  - nt10_cfg_is_valid_target() 在已排序的 GFIDS 表中二分查找 RVA，供检查入口
 *    与分发入口使用。内核 C 代码由 clang -cfguard 编译，所有编译器识别的
 *    间接调用都经 __guard_dispatch_icall_fptr 走真实 GFIDS 校验；GFIDS 表由
 *    lld-link /guard:cf 生成并由 pe10_post.py 重排为 5 字节 stride。 */
#include "nt10.h"

#define NT10_SECURITY_COOKIE 0x00002B992DDFA232ULL

__declspec(dllexport) u64 __security_cookie = NT10_SECURITY_COOKIE;
__declspec(dllexport) u64 __security_cookie_complement = ~NT10_SECURITY_COOKIE;
__declspec(dllexport) u64 __stack_chk_guard = NT10_SECURITY_COOKIE;

extern void nt10_guard_check_icall(void);
extern void nt10_guard_dispatch_icall(void);

/* Clang -cfguard instrumented indirect calls load the target thunk from
 * __guard_dispatch_icall_fptr; LoadConfig points at these pointer slots. */
u64 __guard_check_icall_fptr = (u64)&nt10_guard_check_icall;
u64 __guard_dispatch_icall_fptr = (u64)&nt10_guard_dispatch_icall;
__declspec(dllexport) u64 g_nt10_guard_check_fptr = (u64)&nt10_guard_check_icall;
__declspec(dllexport) u64 g_nt10_guard_dispatch_fptr = (u64)&nt10_guard_dispatch_icall;

/* pe10ify 会改写的运行时元数据（初值在链接时为 0 / preferred base）。 */
__declspec(dllexport) u64 g_nt10_image_base = 0x140000000ULL;
/* 非零初值把两个符号放进 .data（file-backed），pe10ify 会改写为实际表地址/条目数；
 * 若初值为 0 会被编译器放进 .bss，pe10ify 无法在文件里预置运行时指针。 */
__declspec(dllexport) u64 g_nt10_gfids_table = 1;
__declspec(dllexport) u64 g_nt10_gfids_count = 1;

/* 校验 target 是否位于本映像已排序 GFIDS 表的函数起始 RVA 中。 */
__declspec(dllexport) int nt10_cfg_is_valid_target(u64 target) {
    u64 base = g_nt10_image_base;
    u64 table = g_nt10_gfids_table;
    u64 count = g_nt10_gfids_count;
    u64 rva, lo, hi;
    if (!target || !base || !table || !count) return 0;
    if (target < base) return 0;
    rva = target - base;
    if (rva > 0xFFFFFFFFULL) return 0;
    lo = 0;
    hi = count;
    while (lo < hi) {
        u64 mid = (lo + hi) >> 1;
        const u8 *p = (const u8 *)(table + mid * 5);
        u32 er = (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
        if ((u64)er == rva) return 1;
        if ((u64)er < rva) lo = mid + 1;
        else hi = mid;
    }
    return 0;
}

/* 通过 CFG dispatch 槽调用的测试被调函数（必须是 GFIDS 成员）。 */
__declspec(dllexport) u64 nt10_cfg_callee(u64 arg) {
    return arg ^ 0x5A5AULL;
}

__attribute__((noreturn)) void __stack_chk_fail(void) {
    kprintf("[security] stack cookie check FAILED\n");
    for (;;) __asm__ __volatile__("cli; hlt");
}
