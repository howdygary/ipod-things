/* SPDX-License-Identifier: GPL-3.0-only */
/* The C runtime of the iPod Video sync payload: memory functions, a small snprintf and the ARM
 * EABI division helpers. ARMv4T has no divide instruction and the payload links no library. */
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

void *memcpy(void *d, const void *s, size_t n)
{
    uint8_t *p = d;
    const uint8_t *q = s;
    if ((((uintptr_t)p | (uintptr_t)q) & 3u) == 0) {
        for (; n >= 4; n -= 4, p += 4, q += 4) *(uint32_t *)(void *)p = *(const uint32_t *)(const void *)q;
    }
    while (n--) *p++ = *q++;
    return d;
}

void *memmove(void *d, const void *s, size_t n)
{
    uint8_t *p = d;
    const uint8_t *q = s;
    if (p <= q || p >= q + n) return memcpy(d, s, n);
    while (n--) p[n] = q[n];
    return d;
}

void *memset(void *d, int c, size_t n)
{
    uint8_t *p = d;
    uint32_t w = (uint8_t)c * 0x01010101u;
    while (n && ((uintptr_t)p & 3u)) { *p++ = (uint8_t)c; n--; }
    for (; n >= 4; n -= 4, p += 4) *(uint32_t *)(void *)p = w;
    while (n--) *p++ = (uint8_t)c;
    return d;
}

int memcmp(const void *a, const void *b, size_t n)
{
    const uint8_t *p = a, *q = b;
    for (; n; n--, p++, q++)
        if (*p != *q) return (int)*p - (int)*q;
    return 0;
}

size_t strlen(const char *s)
{
    const char *p = s;
    while (*p) p++;
    return (size_t)(p - s);
}

void __aeabi_memcpy(void *d, const void *s, size_t n) { memcpy(d, s, n); }
void __aeabi_memcpy4(void *d, const void *s, size_t n) { memcpy(d, s, n); }
void __aeabi_memcpy8(void *d, const void *s, size_t n) { memcpy(d, s, n); }
void __aeabi_memmove(void *d, const void *s, size_t n) { memmove(d, s, n); }
void __aeabi_memmove4(void *d, const void *s, size_t n) { memmove(d, s, n); }
void __aeabi_memset(void *d, size_t n, int c) { memset(d, c, n); }
void __aeabi_memset4(void *d, size_t n, int c) { memset(d, c, n); }
void __aeabi_memclr(void *d, size_t n) { memset(d, 0, n); }
void __aeabi_memclr4(void *d, size_t n) { memset(d, 0, n); }
void __aeabi_memclr8(void *d, size_t n) { memset(d, 0, n); }

/* ---- division ---- */
uint32_t vs_udiv32(uint32_t n, uint32_t d, uint32_t *rem)
{
    uint32_t q = 0, bit = 1;
    if (!d) { if (rem) *rem = n; return 0xffffffffu; }
    while (d < n && !(d & 0x80000000u)) { d <<= 1; bit <<= 1; }
    while (bit) {
        if (n >= d) { n -= d; q |= bit; }
        d >>= 1;
        bit >>= 1;
    }
    if (rem) *rem = n;
    return q;
}

uint64_t vs_udiv64(uint64_t n, uint64_t d, uint64_t *rem)
{
    uint64_t q = 0, bit = 1;
    if (!d) { if (rem) *rem = n; return ~0ull; }
    if (!(n >> 32) && !(d >> 32)) {
        uint32_t r32, q32 = vs_udiv32((uint32_t)n, (uint32_t)d, &r32);
        if (rem) *rem = r32;
        return q32;
    }
    while (d < n && !(d & 0x8000000000000000ull)) { d <<= 1; bit <<= 1; }
    while (bit) {
        if (n >= d) { n -= d; q |= bit; }
        d >>= 1;
        bit >>= 1;
    }
    if (rem) *rem = n;
    return q;
}

uint32_t __aeabi_uidiv(uint32_t n, uint32_t d) { return vs_udiv32(n, d, 0); }

/* quotient in r0, remainder in r1 */
uint64_t __aeabi_uidivmod(uint32_t n, uint32_t d)
{
    uint32_t r, q = vs_udiv32(n, d, &r);
    return (uint64_t)q | (uint64_t)r << 32;
}

int32_t __aeabi_idiv(int32_t n, int32_t d)
{
    uint32_t q = vs_udiv32(n < 0 ? 0u - (uint32_t)n : (uint32_t)n, d < 0 ? 0u - (uint32_t)d : (uint32_t)d, 0);
    return (int32_t)(((n < 0) != (d < 0)) ? 0u - q : q);
}

uint64_t __aeabi_idivmod(int32_t n, int32_t d)
{
    uint32_t r, q = vs_udiv32(n < 0 ? 0u - (uint32_t)n : (uint32_t)n, d < 0 ? 0u - (uint32_t)d : (uint32_t)d, &r);
    if ((n < 0) != (d < 0)) q = 0u - q;
    if (n < 0) r = 0u - r;
    return (uint64_t)q | (uint64_t)r << 32;
}

uint64_t vs_uldivmod(uint64_t n, uint64_t d, uint64_t *rem) { return vs_udiv64(n, d, rem); }

/* 64-bit shifts by a variable count, built from 32-bit shifts (a 64-bit shift here would call
 * itself). */
uint64_t __aeabi_llsr(uint64_t v, int n)
{
    uint32_t lo = (uint32_t)v, hi = (uint32_t)(v >> 32);
    if (n <= 0) return v;
    if (n >= 64) return 0;
    if (n >= 32) return hi >> (n - 32);
    return (uint64_t)(hi >> n) << 32 | (lo >> n | hi << (32 - n));
}

uint64_t __aeabi_llsl(uint64_t v, int n)
{
    uint32_t lo = (uint32_t)v, hi = (uint32_t)(v >> 32);
    if (n <= 0) return v;
    if (n >= 64) return 0;
    if (n >= 32) return (uint64_t)(lo << (n - 32)) << 32;
    return (uint64_t)(hi << n | lo >> (32 - n)) << 32 | (uint32_t)(lo << n);
}

/* (float)u for the soft-float ABI: the IEEE bits in r0, rounded to nearest even. libsync stores
 * the sample rate as a float. */
uint32_t __aeabi_ui2f(uint32_t u)
{
    uint32_t e = 31, m, rest, r;
    if (!u) return 0;
    while (!(u & 0x80000000u)) { u <<= 1; e--; }
    m = (u >> 8) & 0x7fffffu;
    rest = u & 0xffu;
    r = (e + 127u) << 23 | m;
    if (rest > 0x80u || (rest == 0x80u && (m & 1u))) r++;
    return r;
}

uint64_t vs_ldivmod(int64_t n, int64_t d, int64_t *rem)
{
    uint64_t r, q = vs_udiv64(n < 0 ? 0ull - (uint64_t)n : (uint64_t)n, d < 0 ? 0ull - (uint64_t)d : (uint64_t)d, &r);
    if ((n < 0) != (d < 0)) q = 0ull - q;
    *rem = (int64_t)(n < 0 ? 0ull - r : r);
    return q;
}

/* quotient in r0:r1, remainder in r2:r3 */
__attribute__((naked)) void __aeabi_uldivmod(void)
{
    __asm__ volatile(
        "push {r4, lr}\n"
        "sub sp, sp, #16\n"
        "add r4, sp, #8\n"
        "str r4, [sp]\n"
        "bl vs_uldivmod\n"
        "ldr r2, [sp, #8]\n"
        "ldr r3, [sp, #12]\n"
        "add sp, sp, #16\n"
        "pop {r4, lr}\n"
        "bx lr\n");
}

__attribute__((naked)) void __aeabi_ldivmod(void)
{
    __asm__ volatile(
        "push {r4, lr}\n"
        "sub sp, sp, #16\n"
        "add r4, sp, #8\n"
        "str r4, [sp]\n"
        "bl vs_ldivmod\n"
        "ldr r2, [sp, #8]\n"
        "ldr r3, [sp, #12]\n"
        "add sp, sp, #16\n"
        "pop {r4, lr}\n"
        "bx lr\n");
}

/* ---- snprintf: %s %.*s %d %u %x %c %% with an optional 0-padded width ---- */
int vs_snprintf(char *buf, size_t size, const char *fmt, ...)
{
    va_list ap;
    size_t n = 0;
    char tmp[12];
    va_start(ap, fmt);
#define PUT(c) do { if (n + 1 < size) buf[n] = (c); n++; } while (0)
    for (; *fmt; fmt++) {
        int width = 0, prec = -1, zero = 0;
        if (*fmt != '%') { PUT(*fmt); continue; }
        fmt++;
        if (*fmt == '0') { zero = 1; fmt++; }
        while (*fmt >= '0' && *fmt <= '9') width = width * 10 + (*fmt++ - '0');
        if (*fmt == '.' && fmt[1] == '*') { prec = va_arg(ap, int); fmt += 2; }
        if (*fmt == 's') {
            const char *s = va_arg(ap, const char *);
            if (!s) s = "(null)";
            for (; *s && prec != 0; s++, prec--) PUT(*s);
        } else if (*fmt == 'd' || *fmt == 'u' || *fmt == 'x') {
            int v = va_arg(ap, int), i = 0;
            uint32_t u = (*fmt == 'd' && v < 0) ? 0u - (uint32_t)v : (uint32_t)v;
            uint32_t base = (*fmt == 'x') ? 16u : 10u;
            if (*fmt == 'd' && v < 0) PUT('-');
            do { uint32_t r; u = vs_udiv32(u, base, &r); tmp[i++] = "0123456789abcdef"[r]; } while (u);
            for (; width > i; width--) PUT(zero ? '0' : ' ');
            while (i) PUT(tmp[--i]);
        } else if (*fmt == 'c') {
            PUT((char)va_arg(ap, int));
        } else if (*fmt == '%') {
            PUT('%');
        } else {
            PUT('%');
            if (*fmt) PUT(*fmt);
        }
        if (!*fmt) break;
    }
#undef PUT
    if (size) buf[n < size ? n : size - 1] = 0;
    va_end(ap);
    return (int)n;
}
