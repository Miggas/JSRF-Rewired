/* port/host/d3d_wide.c -- widescreen, the draw's part: the renderer squeezes a draw's x about the
   middle of its drawing area by k = (4/3) / the shown shape (0.75 at 16:9), and the window shows
   the frame stretched back to that shape (render/window.c). The game keeps its own 4:3 maths
   everywhere, so the 3D, the HUD and the menus agree with each other; the 3D shows more at the
   sides because what lies past the old 4:3 edges is no longer clipped away, nor culled (the game's
   view volume is widened by the same k: MUSASHI/DeviceLights.cpp, setSomeGlobals, JSRF_PORT).
   This is JSRF-Recomp's v187 design; its v187-v187c widened the projection instead, and menus and
   the HUD drawn through other projections came out stretched in some maps.

   Squeezed: draws into the 640x480 screen; a 2D draw (pre-transformed, D3D's pass-through
   program, or fixed function without perspective) keeps its shape in the middle. Left full
   width: a flat layer across the whole screen that is untextured (a fade, a flash, the letterbox
   bars) or stencil-tested (the shadows' darkening quad, CMGameGL::DrawScreenQuad: squeezed, the
   shadows ended at the 4:3 edges): a 2D draw of at most 6 vertices reaching both edges, within 2%
   (a single triangle covering the screen may reach 4 widths past them). As the recomp's
   ws_k_for; its shader's rule for 2D edges is gone.
   Not yet: smaller and larger render targets are left alone (reflections, the graffiti previews,
   and boost's copy of the screen, which therefore holds the 4:3 view); the HUD stays in the 4:3
   middle; screens made for 4:3 are not held at 4:3. */
#include "d3d_native.h"

/* the screen x of vertex v of a 2D draw (0: cannot be read) */
static int screen_x(const NativeDraw *d, uint32_t v, float *x)
{
    uint32_t f = d->fmt[0], type = f & 15, size = (f >> 4) & 15, stride = (f >> 8) & 0xFF;
    const uint8_t *base = d->data ? d->data : (const uint8_t *)0;
    const float *p;
    if (!(d->has_off & 1u) || type != 2 || size < 2)   /* float positions only */
        return 0;
    p = (const float *)(base + d->off[0] + (size_t)v * stride);
    if (d->mode == RD_VS_FF) {
        const float *m = d->ff.composite;
        float z = size > 2 ? p[2] : 0.0f, w = size > 3 ? p[3] : 1.0f;
        float cw = m[12] * p[0] + m[13] * p[1] + m[14] * z + m[15] * w;
        if (cw == 0.0f)
            return 0;
        *x = (m[0] * p[0] + m[1] * p[1] + m[2] * z + m[3] * w) / cw;
    } else
        *x = p[0];
    return *x == *x;   /* not a NaN */
}

/* a flat layer across the whole screen, left full width */
static int full_layer(const NativeDraw *d, const RdState *st, const uint32_t *idx, uint32_t n)
{
    float lo = 1e9f, hi = -1e9f, x, W = (float)st->width, over;
    uint32_t i;
    if (n == 0 || n > 6 || !(st->stencil_test || !st->tex[0].valid))
        return 0;
    for (i = 0; i < n; i++) {
        if (!screen_x(d, idx[i], &x))
            return 0;
        if (x < lo) lo = x;
        if (x > hi) hi = x;
    }
    over = n <= 3 ? 4.0f : 0.02f;
    return lo <= 0.02f * W && hi >= 0.98f * W && lo >= -over * W && hi <= (1.0f + over) * W;
}

double xbox_WidescreenK(void);   /* render/window.c: (4/3) / the shown shape, 1 at 4:3 */

void d3dn_wide(const NativeDraw *d, RdState *st, const uint32_t *idx, uint32_t n)
{
    float k = (float)xbox_WidescreenK();
    st->ws_k = 1.0f;
    st->ws_c = 0.0f;
    st->ws_2d = 0;
    if (!(k > 0.2f && k < 0.9999f) || st->width != 640 || st->height != 480 || !st->clip_w)
        return;
    st->ws_k = k;
    /* about the middle of the area drawn into (a split view's own middle) */
    st->ws_c = 2.0f * ((float)st->clip_x + 0.5f * (float)st->clip_w) / (float)st->width - 1.0f;
    if (d->mode == 3 || st->screen_space)
        st->ws_2d = 1;
    else if (d->mode == RD_VS_FF) {
        const float *m = d->ff.composite;   /* the w row: 0 0 0 c without perspective */
        st->ws_2d = m[12] == 0.0f && m[13] == 0.0f && m[14] == 0.0f && m[15] != 0.0f;
    }
    if (st->ws_2d && full_layer(d, st, idx, n)) {
        st->ws_k = 1.0f;
        st->ws_c = 0.0f;
    }
}

/* the game's culling (include/port_wide.h): the same k, from the shape alone (the camera is
   often set up while a 4:3 screen is shown) */
double xbox_PresentAspect(void);
float __cdecl port_wide_k(void)
{
    double k = (4.0 / 3.0) / xbox_PresentAspect();
    return k > 0.2 && k < 0.9999 ? (float)k : 1.0f;
}
