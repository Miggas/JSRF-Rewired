/* port/host/d3d_wide.c -- widescreen, the draw's part: the renderer squeezes a draw's x about the
   middle of its drawing area by k = (4/3) / the shown shape (0.75 at 16:9), and the window shows
   the frame stretched back to that shape (render/window.c). The game keeps its own 4:3 maths
   everywhere, so the 3D, the HUD and the menus agree with each other; the 3D shows more at the
   sides because what lies past the old 4:3 edges is no longer clipped away, nor culled (the game's
   view volume is widened by the same k: MUSASHI/DeviceLights.cpp, setSomeGlobals, JSRF_PORT).
   This is JSRF-Recomp's v187 design; its v187-v187c widened the projection instead, and menus and
   the HUD drawn through other projections came out stretched in some maps.

   Squeezed: draws into the 640x480 screen. A 2D draw (pre-transformed, D3D's pass-through
   program, or fixed function without perspective) keeps its shape in the middle, and the shader
   leaves its vertices at the screen's left and right edges where they are, so fades and other
   full-screen layers still cover the whole width (render.c, u_ws2d).
   Not yet: smaller and larger render targets are left alone (reflections, the graffiti previews,
   and boost's copy of the screen, which therefore holds the 4:3 view); the HUD stays in the 4:3
   middle; screens made for 4:3 are not held at 4:3. */
#include "d3d_native.h"

double xbox_WidescreenK(void);   /* render/window.c: (4/3) / the shown shape, 1 at 4:3 */

void d3dn_wide(const NativeDraw *d, RdState *st)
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
}

/* the game's culling (include/port_wide.h): the same k, from the shape alone (the camera is
   often set up while a 4:3 screen is shown) */
double xbox_PresentAspect(void);
float __cdecl port_wide_k(void)
{
    double k = (4.0 / 3.0) / xbox_PresentAspect();
    return k > 0.2 && k < 0.9999 ? (float)k : 1.0f;
}
