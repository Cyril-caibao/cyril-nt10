#ifndef NT10_LWIP_SHIM_STDLIB_H
#define NT10_LWIP_SHIM_STDLIB_H
#include <stddef.h>
void *malloc(size_t n);
void free(void *p);
int atoi(const char *s);
unsigned int lwip_port_rand(void);
#define rand() lwip_port_rand()
#define abs(x) ((x) < 0 ? -(x) : (x))
#endif
