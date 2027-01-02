#ifndef NT10_ROS_SHIM_STRING_H
#define NT10_ROS_SHIM_STRING_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
void *memset(void *dst, int c, size_t n);
void *memcpy(void *dst, const void *src, size_t n);
void *memmove(void *dst, const void *src, size_t n);
int memcmp(const void *a, const void *b, size_t n);
void *memchr(const void *s, int c, size_t n);
size_t strlen(const char *s);
size_t strnlen(const char *s, size_t n);
int strcmp(const char *a, const char *b);
int strncmp(const char *a, const char *b, size_t n);
char *strcpy(char *d, const char *s);
char *strncpy(char *d, const char *s, size_t n);
char *strchr(const char *s, int c);
char *strrchr(const char *s, int c);
char *strstr(const char *h, const char *n);
char *strcat(char *d, const char *s);
char *strncat(char *d, const char *s, size_t n);
int _stricmp(const char *a, const char *b);
int strcasecmp(const char *a, const char *b);
char *strdup(const char *s);
#ifdef __cplusplus
}
#endif
#endif
