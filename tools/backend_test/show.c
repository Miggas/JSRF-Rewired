/* tools/backend_test/show.c: frames as the window shows them, on either backend: show <gl|vk> <file>.
 * A picture of slanted edges with each anti-aliasing, a wide menu's sides, our menus drawn over it,
 * bars around it; the screen written to <file>-n.xwd each time (show.py compares two backends'). */
#include "backend.h"
#include "backend_ops.h"
#include "present_options.h"
#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern const RbOps rbgl_ops, rbvk_ops;
extern SDL_Window *g_test_win;
extern int g_test_bars;
#define W 640
#define H 480
static uint32_t pic[W * H];
static int s_menus;

/* two boxes, one see-through, and a square of "font" */
static void menus(int cw, int ch, int flip)
{
    static unsigned char atlas[64 * 64];
    static int ready;
    static const float B[3][8] = { { 40, 30, 240, 90, 1, 0.5f, 0, 1 }, { 100, 60, 400, 200, 0, 0.3f, 1, 0.5f }, { 300, 250, 428, 378, 1, 1, 1, 1 } };
    RbOvVert v[18];
    int i, k;
    if (!s_menus) return;
    if (!ready) {
        for (i = 0; i < 64 * 64; i++) atlas[i] = (unsigned char)((i % 64) * 4 * ((i / 64) > 20));
        ready = rb_overlay_init(atlas, 64, 64) ? 1 : -1;
    }
    if (ready < 0) return;
    for (i = 0; i < 18; i++) {
        static const int cx[6] = { 0, 1, 1, 0, 1, 0 }, cy[6] = { 0, 0, 1, 0, 1, 1 };
        const float *b = B[i / 6];
        k = i % 6;
        v[i].x = b[cx[k] ? 2 : 0]; v[i].y = b[cy[k] ? 3 : 1];
        v[i].u = i < 12 ? -1.0f : (float)cx[k]; v[i].v = i < 12 ? -1.0f : (float)cy[k];
        v[i].r = b[4]; v[i].g = b[5]; v[i].b = b[6]; v[i].a = b[7];
    }
    rb_overlay_draw(v, 18, cw, ch, flip, 1);
}

int main(int argc, char **argv)
{
    static const char *const aa[6] = { "off", "fxaa", "smaa_low", "smaa_medium", "smaa_high", "smaa_ultra" };
    RbTargetDesc d = { W, H, 0, 1 };
    uint32_t t;
    int i, n;
    rb_select(!strcmp(argv[1], "vk") ? &rbvk_ops : &rbgl_ops);
    if (!rb_init()) { puts("FAIL no backend"); return 2; }
    rb_init_state(0); rb_thread_start(); rb_set_overlay(menus);
    for (i = 0; i < W * H; i++) {
        int x = i % W, y = i / W, c = (x * 3 + y * 7) % 200 < 60 || (x - y * 2 + 2000) % 170 < 40 || (x - 320) * (x - 320) + (y - 240) * (y - 240) < 9000;
        pic[i] = c ? 0xFFE0C020 : y < 240 ? 0xFF203080 : 0xFF602040;
    }
    t = rb_target_make(&d);
    rb_target_write(t, W, H, pic);
    for (n = 0; n < 10; n++) {
        char s[600];
        double rowk = n == 6 || n == 9 ? 0.75 : 0.0;
        rb_set_aa(aa[n < 6 ? n : n == 9 ? 4 : 0]);
        s_menus = n >= 7; g_test_bars = n == 8;
        for (i = 0; i < 12; i++) {
            if (!rb_window_present(t, rowk)) puts("FAIL a frame not shown");
            rb_frame_end(); rb_pump();
            if (g_test_win && i == 2) { SDL_SetWindowSize(g_test_win, n == 8 ? 900 : 640, 480); SDL_SetWindowPosition(g_test_win, 0, 0); SDL_PumpEvents(); SDL_Delay(60); }
        }
        rb_wait_idle(); SDL_Delay(150);
        snprintf(s, sizeof s, "xwd -root -silent -out %s-%d.xwd", argv[2], n);
        if (system(s)) puts("FAIL no picture of the screen");
    }
    puts("10 frames shown");
    fflush(stdout);
    _Exit(0);
}
