/* host/memory.c -- memcpy, memmove, memset and memcmp for the whole program. The compiler's own
   (Zig's compiler_rt, linked where nothing else defines them) go a byte at a time; on the Steam Deck
   they took 15 to 30% of the main thread. These take 16 bytes at a time.

   memcpy is memmove: Visual C++ 7's, which the game was built with, was too, and copies that overlap
   came out right. The ends of a block are done with loads that overlap its middle, and every load
   that a store could change is made before it. */
#include <emmintrin.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* or the compiler may see a copying loop here and call the function it is in */
#ifdef __clang__
#define NO_CALLS __attribute__((no_builtin))
#else
#define NO_CALLS
#endif

#define LOAD(p) _mm_loadu_si128((const __m128i *)(p))
#define STORE(p, v) _mm_storeu_si128((__m128i *)(p), v)

typedef uint32_t __attribute__((aligned(1), may_alias)) u32u;
typedef uint16_t __attribute__((aligned(1), may_alias)) u16u;

/* 0 to 16 bytes */
static inline void move_small(unsigned char *d, const unsigned char *s, size_t n)
{
    if (n >= 8) {
        __m128i a = _mm_loadl_epi64((const __m128i *)s), b = _mm_loadl_epi64((const __m128i *)(s + n - 8));
        _mm_storel_epi64((__m128i *)d, a);
        _mm_storel_epi64((__m128i *)(d + n - 8), b);
    } else if (n >= 4) {
        uint32_t a = *(const u32u *)s, b = *(const u32u *)(s + n - 4);
        *(u32u *)d = a;
        *(u32u *)(d + n - 4) = b;
    } else if (n >= 2) {
        uint16_t a = *(const u16u *)s, b = *(const u16u *)(s + n - 2);
        *(u16u *)d = a;
        *(u16u *)(d + n - 2) = b;
    } else if (n) {
        *d = *s;
    }
}

NO_CALLS void *memmove(void *dest, const void *src, size_t n)
{
    unsigned char *d = dest;
    const unsigned char *s = src;
    if (n <= 16) {
        move_small(d, s, n);
        return dest;
    }
    if (n <= 32) {
        __m128i a = LOAD(s), b = LOAD(s + n - 16);
        STORE(d, a);
        STORE(d + n - 16, b);
        return dest;
    }
    if ((size_t)(d - s) >= n) {          /* forwards: d is before s, or past its end */
        __m128i last = LOAD(s + n - 16);
        unsigned char *end = d + n - 16;
        while (n > 64) {
            __m128i a = LOAD(s), b = LOAD(s + 16), c = LOAD(s + 32), e = LOAD(s + 48);
            STORE(d, a);
            STORE(d + 16, b);
            STORE(d + 32, c);
            STORE(d + 48, e);
            d += 64;
            s += 64;
            n -= 64;
        }
        while (n > 16) {
            __m128i a = LOAD(s);
            STORE(d, a);
            d += 16;
            s += 16;
            n -= 16;
        }
        STORE(end, last);
    } else {                             /* backwards */
        __m128i first = LOAD(s);
        while (n > 64) {
            __m128i a = LOAD(s + n - 16), b = LOAD(s + n - 32), c = LOAD(s + n - 48), e = LOAD(s + n - 64);
            STORE(d + n - 16, a);
            STORE(d + n - 32, b);
            STORE(d + n - 48, c);
            STORE(d + n - 64, e);
            n -= 64;
        }
        while (n > 16) {
            __m128i a = LOAD(s + n - 16);
            STORE(d + n - 16, a);
            n -= 16;
        }
        STORE(d, first);
    }
    return dest;
}

NO_CALLS void *memcpy(void *dest, const void *src, size_t n)
{
    return memmove(dest, src, n);
}

NO_CALLS void *memset(void *dest, int value, size_t n)
{
    unsigned char *d = dest;
    __m128i v = _mm_set1_epi8((char)value);
    if (n < 16) {
        uint32_t w = (unsigned char)value * 0x01010101u;
        if (n >= 8) {
            _mm_storel_epi64((__m128i *)d, v);
            _mm_storel_epi64((__m128i *)(d + n - 8), v);
        } else if (n >= 4) {
            *(u32u *)d = w;
            *(u32u *)(d + n - 4) = w;
        } else if (n >= 2) {
            *(u16u *)d = (uint16_t)w;
            *(u16u *)(d + n - 2) = (uint16_t)w;
        } else if (n) {
            *d = (unsigned char)value;
        }
        return dest;
    }
    STORE(d + n - 16, v);
    while (n >= 64) {
        STORE(d, v);
        STORE(d + 16, v);
        STORE(d + 32, v);
        STORE(d + 48, v);
        d += 64;
        n -= 64;
    }
    while (n >= 16) {
        STORE(d, v);
        d += 16;
        n -= 16;
    }
    return dest;
}

NO_CALLS int memcmp(const void *one, const void *two, size_t n)
{
    const unsigned char *a = one, *b = two;
    size_t i = 0;
    for (; i + 16 <= n; i += 16) {
        unsigned same = (unsigned)_mm_movemask_epi8(_mm_cmpeq_epi8(LOAD(a + i), LOAD(b + i)));
        if (same != 0xFFFFu) {
            i += (size_t)__builtin_ctz(~same);
            return a[i] - b[i];
        }
    }
    for (; i + 4 <= n; i += 4)
        if (*(const u32u *)(a + i) != *(const u32u *)(b + i))
            break;
    for (; i < n; i++)
        if (a[i] != b[i])
            return a[i] - b[i];
    return 0;
}
