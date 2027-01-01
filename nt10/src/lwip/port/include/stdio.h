#ifndef NT10_LWIP_SHIM_STDIO_H
#define NT10_LWIP_SHIM_STDIO_H
#include <stddef.h>
int printf(const char *fmt, ...);
int snprintf(char *buf, size_t n, const char *fmt, ...);
int fflush(void *p);
#endif
