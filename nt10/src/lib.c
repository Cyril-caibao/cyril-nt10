/* lib.c — freestanding string helpers, COM1 console and kprintf */
#include "nt10.h"

#define COM1 0x3F8

static inline void outb(u16 port, u8 v) {
    __asm__ __volatile__("outb %0, %1" : : "a"(v), "Nd"(port));
}
static inline u8 inb(u16 port) {
    u8 v;
    __asm__ __volatile__("inb %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

__declspec(dllexport) void *memset(void *dst, int c, u64 n) {
    u8 *p = (u8 *)dst;
    while (n--) *p++ = (u8)c;
    return dst;
}

__declspec(dllexport) void *memcpy(void *dst, const void *src, u64 n) {
    u8 *d = (u8 *)dst;
    const u8 *s = (const u8 *)src;
    while (n--) *d++ = *s++;
    return dst;
}

__declspec(dllexport) void *memmove(void *dst, const void *src, u64 n) {
    u8 *d = (u8 *)dst;
    const u8 *s = (const u8 *)src;
    if (d < s) {
        while (n--) *d++ = *s++;
    } else if (d > s) {
        d += n; s += n;
        while (n--) *--d = *--s;
    }
    return dst;
}

__declspec(dllexport) u64 strlen(const char *s) {
    u64 n = 0;
    while (s[n]) n++;
    return n;
}

__declspec(dllexport) int memcmp(const void *a, const void *b, u64 n) {
    const u8 *x = (const u8 *)a, *y = (const u8 *)b;
    while (n--) { if (*x != *y) return (int)*x - (int)*y; x++; y++; }
    return 0;
}
__declspec(dllexport) int strcmp(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return (int)((u8)*a - (u8)*b);
}

void console_init(void) {
    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x80);
    outb(COM1 + 0, 0x01); /* 115200 baud */
    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x03); /* 8N1 */
    outb(COM1 + 2, 0xC7);
    outb(COM1 + 4, 0x0B);
}

void console_putc(char c) {
    if (c == '\n') {
        while (!(inb(COM1 + 5) & 0x20)) {}
        outb(COM1, '\r');
    }
    while (!(inb(COM1 + 5) & 0x20)) {}
    outb(COM1, (u8)c);
}

void console_puts(const char *s) {
    while (*s) console_putc(*s++);
}

typedef struct {
    char *buf;
    u64 cap;
    u64 len;
} outctx_t;

static void out_ch(outctx_t *o, char c) {
    if (o->buf && o->len + 1 < o->cap) o->buf[o->len] = c;
    o->len++;
}

static void out_repeat(outctx_t *o, char c, u64 n) {
    while (n--) out_ch(o, c);
}

static void out_uint(outctx_t *o, u64 v, u32 base, int upper, int width, char pad) {
    char tmp[32];
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    int n = 0;
    if (v == 0) tmp[n++] = '0';
    while (v) {
        tmp[n++] = digits[v % base];
        v /= base;
    }
    if (width > n) out_repeat(o, pad, (u64)(width - n));
    while (n) out_ch(o, tmp[--n]);
}

int kvsnprintf(char *buf, u64 cap, const char *fmt, __builtin_va_list ap) {
    outctx_t o;
    o.buf = buf;
    o.cap = cap;
    o.len = 0;
    while (*fmt) {
        if (*fmt != '%') {
            out_ch(&o, *fmt++);
            continue;
        }
        fmt++;
        {
            char pad = ' ';
            int width = 0;
            int upper = 0;
            if (*fmt == '0') { pad = '0'; fmt++; }
            while (*fmt >= '0' && *fmt <= '9') {
                width = width * 10 + (*fmt - '0');
                fmt++;
            }
            while (*fmt == 'l' || *fmt == 'z' || *fmt == 'h') fmt++;
            switch (*fmt) {
            case 's': {
                const char *s = __builtin_va_arg(ap, const char *);
                if (!s) s = "(null)";
                while (*s) out_ch(&o, *s++);
                break;
            }
            case 'c': {
                int c = __builtin_va_arg(ap, int);
                out_ch(&o, (char)c);
                break;
            }
            case 'd':
            case 'i': {
                i64 v = __builtin_va_arg(ap, i64);
                if (v < 0) {
                    out_ch(&o, '-');
                    if (width > 0) width--;
                    v = -v;
                }
                out_uint(&o, (u64)v, 10, 0, width, pad);
                break;
            }
            case 'u': {
                u64 v = __builtin_va_arg(ap, u64);
                out_uint(&o, v, 10, 0, width, pad);
                break;
            }
            case 'x':
            case 'X': {
                u64 v = __builtin_va_arg(ap, u64);
                upper = (*fmt == 'X');
                out_uint(&o, v, 16, upper, width, pad);
                break;
            }
            case 'p': {
                u64 v = __builtin_va_arg(ap, u64);
                out_ch(&o, '0');
                out_ch(&o, 'x');
                out_uint(&o, v, 16, 0, 16, '0');
                break;
            }
            case '%':
                out_ch(&o, '%');
                break;
            default:
                out_ch(&o, '%');
                if (*fmt) out_ch(&o, *fmt);
                break;
            }
            if (*fmt) fmt++;
        }
    }
    if (o.cap) {
        u64 pos = (o.len < o.cap) ? o.len : (o.cap - 1);
        buf[pos] = 0;
    }
    return (int)o.len;
}

int ksnprintf(char *buf, u64 cap, const char *fmt, ...) {
    __builtin_va_list ap;
    int n;
    __builtin_va_start(ap, fmt);
    n = kvsnprintf(buf, cap, fmt, ap);
    __builtin_va_end(ap);
    return n;
}

void kprintf(const char *fmt, ...) {
    char buf[512];
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);
    kvsnprintf(buf, sizeof(buf), fmt, ap);
    __builtin_va_end(ap);
    console_puts(buf);
}

u64 mmio_read64(u64 addr) {
    return *(volatile u64 *)addr;
}
