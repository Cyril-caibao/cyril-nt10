#define _WIN32K_ 1
#define LANGPACK 1
#define __REACTOS__ 1
#define _AMD64_ 1
#define _WIN32_WINNT 0x0502
#define DXGKDDI_INTERFACE_VERSION 0x1052
#define _NTOSKRNL_ 1
#define _NTSYSTEM_ 1
#define _NTHALDLL_ 1
#pragma clang attribute push(__attribute__((minsize)), apply_to=function)
#include "../reactos_win32ss_full/crt_math/__rem_pio2_large.c"

#pragma clang attribute pop
