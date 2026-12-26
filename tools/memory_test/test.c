/* the checks of host/memory.c (run.sh) */
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <time.h>
void *port_memmove(void *, const void *, size_t);
void *port_memcpy(void *, const void *, size_t);
void *port_memset(void *, int, size_t);
int port_memcmp(const void *, const void *, size_t);

static int slow_cmp(const volatile unsigned char *a, const volatile unsigned char *b, size_t n)
{
    size_t i;
    for (i = 0; i < n; i++)
        if (a[i] != b[i])
            return a[i] - b[i];
    return 0;
}
static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}
static int sign(int v) { return (v > 0) - (v < 0); }

int main(void)
{
    static unsigned char a[2048], b[2048], was[2048];
    long bad = 0, checks = 0;
    size_t n, i;
    int d, s;
    for (n = 0; n <= 300; n++) {
        for (d = 600; d < 1000; d += 1 + (n > 80) * 6) {        /* s at 800: before, over and after it */
            for (i = 0; i < sizeof a; i++) a[i] = was[i] = (unsigned char)rand();
            if (port_memmove(a + d, a + 800, n) != a + d) bad++;
            for (i = 0; i < sizeof a; i++)
                if (a[i] != (i >= (size_t)d && i < d + n ? was[800 + i - d] : was[i])) { bad++; break; }
            checks++;
        }
        for (s = 0; s < 16; s++) {
            for (i = 0; i < sizeof a; i++) a[i] = was[i] = (unsigned char)rand();
            port_memset(a + 100 + s, 0x1A5, n);
            for (i = 0; i < sizeof a; i++)
                if (a[i] != (i >= 100u + s && i < 100 + s + n ? 0xA5 : was[i])) { bad++; break; }
            checks++;
            for (i = 0; i < n; i++) b[32 + i] = a[64 + s + i];
            if (port_memcmp(b + 32, a + 64 + s, n)) bad++;
            if (n) {
                b[32 + rand() % n] ^= 1 << rand() % 8;
                b[32 + rand() % n] ^= 1 << rand() % 8;
                if (sign(port_memcmp(b + 32, a + 64 + s, n)) != sign(slow_cmp(b + 32, a + 64 + s, n))) bad++;
            }
            checks++;
        }
    }
    /* blocks that end at the last byte of readable memory: nothing past them is touched */
    {
        unsigned char *p = mmap(0, 8192, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        mprotect(p + 4096, 4096, PROT_NONE);
        for (n = 0; n <= 300; n++) {
            port_memcpy(a, p + 4096 - n, n);
            port_memset(p + 4096 - n, 7, n);
            port_memcpy(p + 4096 - n, a, n);
            if (port_memcmp(p + 4096 - n, a, n)) bad++;
            checks++;
        }
    }
    printf("%ld checks, %ld wrong\n", checks, bad);
    for (n = 16; n <= 4096; n *= 4) {
        double t0, t1, t2;
        int r = 0, k, times = (int)(200000000 / n / 4);
        for (i = 0; i < 2048; i++) a[i] = b[i] = 1;
        if (n > 2048) break;
        t0 = now();
        for (k = 0; k < times; k++) r += slow_cmp(a, b, n);
        t1 = now();
        for (k = 0; k < times; k++) r += port_memcmp(a, b, n);
        t2 = now();
        printf("compare %4u bytes: %.1f ns, a byte at a time %.1f ns%s\n", (unsigned)n, (t2 - t1) / times * 1e9, (t1 - t0) / times * 1e9, r ? " ?" : "");
    }
    return bad != 0;
}
