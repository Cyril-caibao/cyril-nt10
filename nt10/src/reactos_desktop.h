/* reactos_desktop.h — Win32k/explorer desktop adaptation layer (not installed). */
#ifndef NT10_REACTOS_DESKTOP_H
#define NT10_REACTOS_DESKTOP_H
#include "compat_abi.h"

#define NT10_DESKTOP_ADAPTED_NOT_INSTALLED 1u
#define NT10_DESKTOP_ADAPTED_PRESENT       2u

typedef struct {
    u32 version;            /* adapter ABI version = 1 */
    u32 mode;               /* NT10_DESKTOP_ADAPTED_* */
    u32 session_count;      /* 1 console session adapted */
    u32 desktop_count;      /* 0: explorer/win32k not installed */
    u32 present_mask;       /* adapter pieces present */
    u32 missing_mask;       /* Win32k/GDI/USER/explorer pieces absent */
    char state[32];         /* "adapted-not-installed" */
} NT10_DESKTOP_ADAPTER_INFO;

#define NT10_DESKTOP_PRESENT_SESSION_ADAPTER 0x1u
#define NT10_DESKTOP_PRESENT_DESKTOP_OBTYPE 0x2u
#define NT10_DESKTOP_PRESENT_SYSCALL_GATE   0x4u
#define NT10_DESKTOP_MISSING_WIN32K         0x1u
#define NT10_DESKTOP_MISSING_GDI            0x2u
#define NT10_DESKTOP_MISSING_USER           0x4u
#define NT10_DESKTOP_MISSING_EXPLORER       0x8u

void reactos_desktop_init(void);
u32 reactos_desktop_state(void);
u32 reactos_desktop_get_adapter_info(NT10_DESKTOP_ADAPTER_INFO *out);
u32 reactos_desktop_attach(u32 session_id, u32 flags, u64 *out_cookie);
u64 reactos_desktop_syscall(u64 nr, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, u64 a6);
void reactos_desktop_stats(u32 *total, u32 *last_nr);
#endif
