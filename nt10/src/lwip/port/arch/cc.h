/* arch/cc.h — NT10 clang/clang x86_64 freestanding lwIP port */
#ifndef NT10_LWIP_CC_H
#define NT10_LWIP_CC_H
#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>

#ifndef BYTE_ORDER
#define BYTE_ORDER LITTLE_ENDIAN
#endif
#define LWIP_NO_STDDEF_H 0
#define LWIP_NO_STDINT_H 0
#define LWIP_NO_INTTYPES_H 1
#define LWIP_NO_LIMITS_H 1
#define LWIP_NO_CTYPE_H 1
#define LWIP_NO_UNISTD_H 1
#define LWIP_HAVE_INT64 1

typedef uint8_t  u8_t;
typedef int8_t   s8_t;
typedef uint16_t u16_t;
typedef int16_t  s16_t;
typedef uint32_t u32_t;
typedef int32_t  s32_t;
typedef uint64_t u64_t;
typedef int64_t  s64_t;
typedef uintptr_t mem_ptr_t;
typedef int32_t  ssize_t;

#define U16_F "u"
#define S16_F "d"
#define X16_F "x"
#define U32_F "u"
#define S32_F "d"
#define X32_F "x"
#define SZT_F "zu"
#define PTR_FMT "p"
#define X8_F "x"

#define LWIP_PLATFORM_DIAG(x) do { lwip_port_diag x; } while (0)
#define LWIP_PLATFORM_ASSERT(x) do { lwip_port_assert(x, __LINE__, __FILE__); } while (0)
#define LWIP_RAND() lwip_port_rand()
#define LWIP_INLINE inline
#define LWIP_ERROR(message, expression, handler) do { if (!(expression)) { handler; } } while (0)

extern void lwip_port_diag(const char *fmt, ...);
extern void lwip_port_assert(const char *msg, int line, const char *file);
extern unsigned int lwip_port_rand(void);
#endif
