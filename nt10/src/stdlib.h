#ifndef NT10_ROS_SHIM_STDLIB_H
#define NT10_ROS_SHIM_STDLIB_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
void *malloc(size_t n);
void *calloc(size_t n, size_t sz);
void *realloc(void *p, size_t n);
void free(void *p);
int abs(int x);
long labs(long x);
long long llabs(long long x);
int atoi(const char *s);
long strtol(const char *s, char **end, int base);
unsigned long strtoul(const char *s, char **end, int base);
void qsort(void *base, size_t num, size_t width, int (*cmp)(const void *, const void *));
unsigned int lwip_port_rand(void);
int rand(void);
#define RAND_MAX 0x7fff
#define _countof(_Array) (sizeof(_Array) / sizeof((_Array)[0]))
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#ifdef __cplusplus
}
#endif
#endif
