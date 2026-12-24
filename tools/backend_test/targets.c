/* tools/backend_test/targets.c: the backend interface's targets, passes, clears, copies, readbacks,
 * buffers, fences and showing of frames, on either backend: targets <gl|vk>. What each check wants is
 * the same for both. */
#include "backend.h"
#include "backend_ops.h"
#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern const RbOps rbgl_ops, rbvk_ops;
extern SDL_Window *g_test_win;
#define SZ 64
static int s_n, s_bad;
static uint32_t px[SZ * SZ];

static void say(int ok, const char *what) { s_n++; if (!ok) s_bad++; printf("%s %s\n", ok ? "ok  " : "FAIL", what); }
/* want: AARRGGBB */
static void is(const char *what, uint32_t got, uint32_t want, int tol)
{
    int k, ok = 1;
    for (k = 0; k < 32; k += 8) ok &= abs((int)(got >> k & 255) - (int)(want >> k & 255)) <= tol;
    s_n++; if (!ok) s_bad++;
    printf("%s %-52s %08X%s", ok ? "ok  " : "FAIL", what, got, ok ? "\n" : "");
    if (!ok) printf(" wanted %08X\n", want);
}
static uint32_t at(int x, int y) { return px[y * SZ + x]; }
static uint32_t target(int w, int h, int alpha) { RbTargetDesc d; d.w = w; d.h = h; d.alpha = alpha; d.samples = 1; return rb_target_make(&d); }
static uint32_t depth(int w, int h, int f32) { RbDepthDesc d; d.w = w; d.h = h; d.samples = 1; d.float32 = f32; d.clear = f32 ? 0.0f : 1.0f; return rb_depth_make(&d); }
static void clear(int x, int y, int w, int h, float r, float g, float b, float a, int alpha, int zs)
{
    RbClear c;
    int rc[4];
    memset(&c, 0, sizeof c);
    rc[0] = x; rc[1] = y; rc[2] = w; rc[3] = h;
    c.color = 1; c.alpha = (uint8_t)alpha; c.rgba[0] = r; c.rgba[1] = g; c.rgba[2] = b; c.rgba[3] = a;
    c.depth = c.stencil = (uint8_t)zs; c.z = 0.5;
    rb_clear(rc, &c);
}
static void read_all(uint32_t t) { memset(px, 0xAB, sizeof px); rb_target_read(t, SZ, SZ, px); }

int main(int argc, char **argv)
{
    static uint32_t big[256 * 256], q[256 * 256];
    uint32_t a, b, x, z, z2, buf, small[4] = { 0xFFFF0000, 0xFF00FF00, 0xFF0000FF, 0xFFFFFFFF };
    int i, k;
    void *m;
    const int vk = argc > 1 && !strcmp(argv[1], "vk");
    rb_select(vk ? &rbvk_ops : &rbgl_ops);
    if (!rb_init()) { puts("FAIL no backend"); return 2; }
    printf("%s: %s on %s, target %d, aniso %d, dxt %d, fp64 %d, align %d\n", g_rb->name, rb_caps()->version,
           rb_caps()->renderer, rb_caps()->max_target, rb_caps()->aniso, rb_caps()->dxt, rb_caps()->fp64, rb_caps()->cbuf_align);
    m = rb_buf_make(RB_BUF_VERTEX, 1 << 20, &buf);
    say(m && buf, "a buffer");
    if (m) { memset(m, 7, 1 << 20); rb_buf_written(buf, 0, 1 << 20); }
    rb_init_state(0);
    rb_thread_start();

    a = target(SZ, SZ, 1); b = target(SZ, SZ, 0); z = depth(SZ, SZ, 1); z2 = depth(SZ, SZ, 0);
    say(a && b && z && z2, "targets and depth buffers");

    /* clears: all, a part, several in one pass, over what was waiting */
    rb_pass(a, z);
    clear(0, 0, SZ, SZ, 1, 0, 0, 1, 1, 1);
    read_all(a); is("cleared, all of it", at(5, 60), 0xFFFF0000, 0);
    clear(8, 4, 16, 20, 0, 1, 0, 0.5f, 1, 1);
    read_all(a); is("cleared in part: inside", at(8, 4), 0x8000FF00, 1); is("  its far corner", at(23, 23), 0x8000FF00, 1);
    is("  just outside", at(24, 23), 0xFFFF0000, 0); is("  below", at(8, 3), 0xFFFF0000, 0);
    clear(0, 0, SZ, SZ, 0, 0, 1, 1, 1, 1); clear(0, 0, 10, 10, 1, 1, 1, 1, 1, 0); clear(0, 0, 5, 5, 0, 0, 0, 1, 1, 0);
    read_all(a); is("three clears in a row: the last", at(2, 2), 0xFF000000, 0); is("  the second", at(7, 7), 0xFFFFFFFF, 0);
    is("  the first", at(40, 40), 0xFF0000FF, 0);
    clear(-20, -20, 30, 30, 1, 0, 1, 1, 1, 0);
    read_all(a); is("a rectangle over the edge", at(9, 9), 0xFFFF00FF, 0); is("  and no further", at(10, 10), 0xFF0000FF, 0);
    rb_pass(b, z2);
    clear(0, 0, SZ, SZ, 0, 1, 1, 0.25f, 0, 1);
    read_all(b); is("a target without alpha reads it as 1", at(30, 30), 0xFF00FFFF, 0);
    read_all(a); is("the other target is as it was", at(40, 40), 0xFF0000FF, 0);
    rb_pass(a, 0);
    clear(0, 0, SZ, SZ, 1, 1, 0, 1, 1, 1);
    read_all(a); is("a pass without a depth buffer", at(1, 1), 0xFFFFFF00, 0);

    /* pictures in and out */
    for (i = 0; i < SZ * SZ; i++) big[i] = (i % SZ) < 32 ? 0x40112233 : 0xFF445566;
    big[0] = 0xFF010203;
    rb_target_write(a, SZ, SZ, big); read_all(a);
    is("written at its size", at(10, 40), 0x40112233, 0); is("  its other half", at(50, 40), 0xFF445566, 0);
    is("  the first texel is the bottom left", at(0, 0), 0xFF010203, 0);
    rb_target_write(b, SZ, SZ, big); read_all(b); is("  without alpha", at(10, 40), 0xFF112233, 0);
    memset(q, 0, sizeof q); rb_target_read(a, 16, 16, q);
    is("read at a quarter", q[8 * 16 + 2], 0x40112233, 1); is("  its other half", q[8 * 16 + 13], 0xFF445566, 1);
    rb_target_write(a, 2, 2, small); read_all(a);
    is("2x2 scaled up: low left", at(2, 2), 0xFFFF0000, 0); is("  low right", at(61, 2), 0xFF00FF00, 0);
    is("  high left", at(2, 61), 0xFF0000FF, 0); is("  high right", at(61, 61), 0xFFFFFFFF, 0);
    is("  smooth between", at(31, 2), 0xFF827D00, 8);
    memset(q, 0, sizeof q); rb_target_read(a, 256, 256, q); is("read at four times its size", q[4 * 256 + 4], 0xFFFF0000, 0);
    clear(0, 0, SZ, 8, 0, 0, 0, 1, 1, 0); read_all(a);
    is("the pass goes on after a read", at(30, 3), 0xFF000000, 0); is("  over what was written", at(2, 61), 0xFF0000FF, 0);

    /* a read not waited for: what the target held then, whatever comes after */
    rb_pass(a, z); clear(0, 0, SZ, SZ, 0, 1, 0, 1, 1, 0);
    rb_read_start(a, SZ, SZ);
    clear(0, 0, SZ, SZ, 1, 0, 0, 1, 1, 0);
    { const uint32_t *p = rb_read_map(); say(p != NULL, "a read not waited for"); if (p) { is("  as it was then", p[500], 0xFF00FF00, 0); rb_read_done(); } }
    say(rb_read_map() == NULL, "nothing to have after it is given back");
    read_all(a); is("the clear after it", at(3, 3), 0xFFFF0000, 0);

    /* made and given back, in use, over and over; old handles do nothing */
    for (i = 0, k = 1; i < 400; i++) {
        uint32_t c = 0xFF000000u | (uint32_t)i * 7919u % 0xFFFFFFu, got[4];
        x = target(16 + i % 90, 16 + i % 50, 1);
        z2 = depth(16 + i % 90, 16 + i % 50, i & 1);
        k &= x && z2;
        rb_pass(x, z2);
        clear(0, 0, 200, 200, (float)(c >> 16 & 255) / 255.0f, (float)(c >> 8 & 255) / 255.0f, (float)(c & 255) / 255.0f, 1, 1, 1);
        if (i % 10 == 0) { rb_target_read(x, 2, 2, got); k &= got[0] == c; }
        rb_target_free(x); rb_depth_free(z2);
        rb_target_write(x, 2, 2, small); rb_pass(x, z2); clear(0, 0, 9, 9, 1, 1, 1, 1, 1, 1);
    }
    say(k, "400 targets made, cleared, given back");
    read_all(a); is("the first target is still as it was", at(3, 3), 0xFFFF0000, 0);

    /* fences */
    rb_pass(a, z);
    for (i = 0, k = 1; i < 50; i++) {
        void *f;
        clear(0, 0, SZ, SZ, 0, 0, (float)i / 50.0f, 1, 1, 0);
        f = rb_fence();
        k &= rb_fence_wait(f, 2000000000ull);
        k &= rb_fence_wait(f, 0);
        rb_fence_free(f);
        rb_frame_end();
    }
    say(k, "50 fences reached");
    rb_wait_idle();
    read_all(a); is("  and what came before them done", at(3, 3), 0xFF0000FA, 0);

    /* the window: a frame with four corners, shown, at three sizes */
    x = target(256, 256, 0);
    for (i = 0; i < 256 * 256; i++) big[i] = ((i % 256) < 128 ? ((i / 256) < 128 ? 0xFFFF0000 : 0xFF00FF00) : ((i / 256) < 128 ? 0xFF0000FF : 0xFFFFFF00));
    rb_target_write(x, 256, 256, big);
    for (i = 0, k = 1; i < 30; i++) {
        k &= rb_window_present(x, 0.0);
        rb_frame_end(); rb_pump();
        if (g_test_win && (i == 10 || i == 20)) { SDL_SetWindowSize(g_test_win, i == 10 ? 400 : 700, i == 10 ? 300 : 350); SDL_PumpEvents(); SDL_Delay(100); }
    }
    say(k, "30 frames shown, the window's size changed twice");
    if (argc > 2) {                        /* the screen, for shot.py to look at */
        for (i = 0; i < 20; i++) { rb_window_present(x, 0.0); rb_frame_end(); rb_pump(); SDL_Delay(20); }
        rb_wait_idle();
        SDL_Delay(200);
        if (system(argv[2])) say(0, "the picture on the screen"); else say(1, "the picture on the screen");
    }
    rb_target_read(x, 256, 256, q); say(!memcmp(q, big, sizeof q), "the frame is as it was after being shown");
    { char s[768]; if (rb_call_stats(s, sizeof s, 1)) printf("%s\n", s); }
    printf("%d checks, %d failed\n", s_n, s_bad);
    fflush(stdout);
    _Exit(s_bad != 0);
}
