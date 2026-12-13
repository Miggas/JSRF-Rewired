/* port/host/d3d_native.c -- the draws, clears and swaps, from the library straight to the renderer.

   At each of the game's draws, clears and swaps the library calls in here (XDK/D3D: draw.cpp,
   clear.cpp, present.cpp). The draw's state is taken from Direct3D (d3d_state.c, d3d_vertex.c)
   at the start of the call (port_native_draw), and the draw goes to the renderer (d3d_draw.c)
   once the library has flushed its state, before the call returns: a draw is never kept past
   its call, so there is one at a time. A clear goes at Clear, and the frame is shown at Swap
   (d3d_present.c). Nothing reads the push buffer: the library runs in its null-hardware mode
   (src/XDK/nv2a_bridge.cpp), so every command counts as done when given. A draw the renderer
   cannot take is not drawn; the counts say why (report).

   F9 logs the next draws, each with its state (RECOMP_GL_DRAWLOG_N of them, 1500 by default). */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include "d3d_native.h"

static NativeDraw g_draw;                    /* the draw of the call in progress */
static int g_drawing;                        /* ...recorded and not yet drawn */

static int g_on = -1;
static unsigned long g_draws, g_clears, g_flips;

/* Menu screens. The graffiti menu's buttons and icons are small models, an icon one to four steps of
   the 24-bit depth in front of its button or at the button's own depth, where the later draw wins.
   The renderer's usual depth (1 - z/2 near, 1/w further out) loses the last step, so on these screens
   it keeps the depth exactly instead (bg_far 2, render.c). The game's menu code reports each
   frame it runs (port_menu_screen, from Jet2 under JSRF_PORT); a report holds for its frame and the
   next, so it covers the draws of a frame whatever order the report comes in, and a swap with no
   report in the frame before ends it. RECOMP_GL_MENU_DEPTH=0 turns it off. */
static int g_menu;                              /* frames left: 2 at a report, one less at each swap */

void __cdecl port_menu_screen(void)
{
    g_menu = 2;
}

/* Parts a step or two of the 24-bit depth apart (Jet2's CEffectModel::DrawType2: the race's FINAL
   LAP banner, CLEARED: a face in front of its black backing). The renderer's usual depth (1/w past
   w 128, 1 - z/2 nearer) rounds them together and the backing, drawn last, came out on top; while
   this is on, draws keep the title's exact depth, as on menu screens (bg_far 2, render.c). */
static int g_title_z;

void __cdecl port_depth_title_z(int on)
{
    g_title_z = on;
}

int d3dn_title_z(void)
{
    return g_title_z;
}

int d3dn_menu_screen(void)
{
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("RECOMP_GL_MENU_DEPTH");
        on = !(e && e[0] == '0');
    }
    return on && g_menu > 0;
}
static unsigned long g_why[D3DN_WHY];      /* draws: drawn here, or why not */
static uint32_t g_frame_draws;             /* drawn since the last swap (the window's title) */
static uint32_t g_log_left, g_log_n;       /* the draw log (F9): draws still to log, logged so far */

int d3dn_logging(void)
{
    return g_log_left != 0;
}

static const char *const g_why_name[D3DN_WHY] = { "drawn", "no GPU", "constant writes", "program",
    "SetModelView", "spread", "format", "ring full", "no triangles", "over 131072 vertices" };

/* The draw log's line for a draw: what it is and the state it is drawn with */
static void log_draw(const NativeDraw *d, int why, uint32_t n)
{
    static const char *const mode[] = { "?", "fixed", "program", "passthrough" };   /* RD_VS_FF 1, _PROGRAM 2 */
    const RdState *s = &d->st;
    char b[1024];
    int o, t;
    o = snprintf(b, sizeof b, "[DRAWLOG] %5u: kind %u prim %u n %u %s", g_log_n, d->kind, d->prim, n,
                 mode[d->mode & 3]);
    if (d->mode != RD_VS_FF)
        o += snprintf(b + o, sizeof b - (size_t)o, " %u ins", d->nins);
    else if (d->ff.lighting) {               /* lit: where its normal comes from */
        uint32_t ever;
        const float (*a)[4] = d3dn_attributes(&ever);
        o += snprintf(b + o, sizeof b - (size_t)o, " lit (lights %X, colour material %X, alpha %g)",
                      d->ff.enable_mask, d->ff.color_material, d->ff.mat_alpha);
        if (d->has_off & 4u)
            o += snprintf(b + o, sizeof b - (size_t)o, " normal array");
        else if (ever & 4u)
            o += snprintf(b + o, sizeof b - (size_t)o, " normal set %g %g %g", a[2][0], a[2][1], a[2][2]);
        else
            o += snprintf(b + o, sizeof b - (size_t)o, " normal none");
        if (d->has_off & 8u)
            o += snprintf(b + o, sizeof b - (size_t)o, ", colour array");
        else if (ever & 8u)
            o += snprintf(b + o, sizeof b - (size_t)o, ", colour set %g %g %g %g", a[3][0], a[3][1], a[3][2],
                          a[3][3]);
        else
            o += snprintf(b + o, sizeof b - (size_t)o, ", colour none");
    }
    o += snprintf(b + o, sizeof b - (size_t)o, " | rt %08X %ux%u z %08X", s->surf_va, s->width, s->height,
                  s->zeta_key);
    for (t = 0; t < 4; t++)
        if (s->tex[t].valid)
            o += snprintf(b + o, sizeof b - (size_t)o, " | t%d %08X f%02X %ux%u", t, s->tex[t].offset,
                          s->tex[t].color, s->tex[t].width, s->tex[t].height);
    o += snprintf(b + o, sizeof b - (size_t)o,
                  " | depth %u func %u write %u bias %u band %u | blend %u %u %u | stencil %u func %u ref %u"
                  " ops %X %X %X wmask %X"
                  " | alpha %u func %u ref %u | cull %u face %X front %X | %s\n",
                  s->depth_test, s->depth_func, s->depth_mask, s->poly_offset, s->bg_far, s->blend_enable,
                  s->blend_sfactor, s->blend_dfactor, s->stencil_test, s->stencil_func, s->stencil_ref,
                  s->stencil_fail, s->stencil_zfail, s->stencil_zpass, s->stencil_wmask,
                  s->alpha_test, s->alpha_func, s->alpha_ref, s->cull_enable, s->cull_face, s->front_face,
                  g_why_name[why]);
    /* p145, diagnostic: the final combiner (fog) and stage 0's inputs, and constant c[1] (the
       colour of Jet2's plain vertex program 0) */
    {
        const float *k = d3dn_constants(NULL);
        size_t e = strlen(b);
        if (e && b[e - 1] == '\n')
            b[--e] = 0;
        snprintf(b + e, sizeof b - e, " | rc %X icw %08X %08X ocw %08X final %08X %08X"
                 " | c1 %g %g %g %g\n", s->rc.control, s->rc.color_icw[0],
                 s->rc.alpha_icw[0], s->rc.color_ocw[0], s->rc.final0, s->rc.final1,
                 k ? k[97 * 4] : 0.0f, k ? k[97 * 4 + 1] : 0.0f, k ? k[97 * 4 + 2] : 0.0f, k ? k[97 * 4 + 3] : 0.0f);
    }
    port_log("%s", b);
    g_log_n++;
    if (!--g_log_left)
        port_log("[DRAWLOG] done\n");
}

/* The draw of the call, to the renderer now (d3d_draw.c): its vertex numbers are the call's own
   indices (16-bit, DrawIndexedVertices and DrawIndexedVerticesUP), or a run from `first`.
   1 drawn, or nothing in it to draw; 0 not drawn */
static int draw_now(NativeDraw *d)
{
    static uint32_t idx[131072];
    uint32_t i, n = d->count, tris;
    int why;
    g_drawing = 0;
    if (n > 131072u)
        why = D3DN_LARGE;                    /* more than the triangle list holds */
    else {
        if (d->index)
            for (i = 0; i < n; i++)
                idx[i] = d->index[i];
        else
            for (i = 0; i < n; i++)
                idx[i] = d->first + i;
        why = n ? d3dn_draw(d, idx, n, &tris) : D3DN_EMPTY;
    }
    g_why[why]++;
    if (why == D3DN_DRAWN)
        g_frame_draws++;
    if (g_log_left)
        log_draw(d, why, n);
    return why == D3DN_DRAWN || why == D3DN_EMPTY;
}

/* The counts, once a minute of frames: closing the window ends the process without atexit */
static void report(void)
{
    char b[512];
    int i, o;
    o = snprintf(b, sizeof b, "native: %lu draws, %lu clears, %lu swaps;", g_draws, g_clears, g_flips);
    for (i = 0; i < D3DN_WHY && o < (int)sizeof b; i++)
        if (g_why[i])
            o += snprintf(b + o, sizeof b - (size_t)o, " %s %lu", g_why_name[i], g_why[i]);
    port_log("%s\n", b);
}

/* p144, diagnostic: a note from the game's code between the logged draws, and the log started
   from the game's code (the race's FINAL LAP banner once fully shown) */
void __cdecl port_drawlog_note(const char *text)
{
    if (g_log_left)
        port_log("[DRAWLOG]        note: %s\n", text);
}

void __cdecl port_drawlog_start(unsigned n)
{
    if (g_log_left)
        return;
    g_log_left = n;
    g_log_n = 0;
    port_log("[DRAWLOG] the next %u draws, from swap %lu (started by the game)\n", n, g_flips);
}

/* F9 (looked at once a frame): the next draws to the log */
static void draw_log_key(void)
{
    static int was, n = -1;
    int down = (GetAsyncKeyState(VK_F9) & 0x8000) != 0;
    if (n < 0) {
        const char *e = getenv("RECOMP_GL_DRAWLOG_N");
        n = e && atoi(e) > 0 ? atoi(e) : 1500;
        port_log("[DRAWLOG] F9 logs the next %d draws (RECOMP_GL_DRAWLOG_N)\n", n);
    }
    if (down && !was && !g_log_left) {
        g_log_left = (uint32_t)n;
        g_log_n = 0;
        port_log("[DRAWLOG] the next %d draws, from swap %lu\n", n, g_flips);
    }
    was = down;
}

int d3dn_on(void)
{
    if (g_on >= 0)
        return g_on;
    g_on = d3dn_vertex_init() && d3dn_constants_init();
    if (!g_on)
        port_log("native: out of memory, nothing will be drawn\n");
    return g_on;
}

/* ---- the game's side ---- */

/* What the library computes while it flushes its state (SetStateVB), after port_native_draw: the
   shader stage program (LazySetShaderStageProgram) and the bump environment it sent, kept here
   as sent and given to the draw when it is drawn */
static uint32_t g_stage_program, g_bump[4][6];

void __cdecl port_native_stage_program(uint32_t program)
{
    g_stage_program = program;
}

void __cdecl port_native_bump_env(uint32_t unit, uint32_t first, const uint32_t *v, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n && unit < 4 && first + i < 6; i++)
        g_bump[unit][first + i] = v[i];
}

/* The call's draw, with the device's state as it is now */
static NativeDraw *record(void *dev, uint32_t kind, uint32_t prim, uint32_t count, uint32_t start)
{
    NativeDraw *d = &g_draw;
    g_draws++;
    d->kind = kind;
    d->data = NULL;
    d->index = NULL;
    d->ok = d3dn_state(dev, &d->st);
    d->has_ps = DEV_PTR(dev, DEV_PIXELSHADER) != NULL;
    d3dn_vertex(dev, d);
    d->prim = prim;
    d->count = count;
    d->first = start;
    g_drawing = 1;
    return d;
}

void __cdecl port_native_draw(void *dev, uint32_t kind, uint32_t prim, uint32_t count, uint32_t start,
                              const void *pindex)
{
    (void)pindex;
    if (d3dn_on())
        record(dev, kind, prim, count, start);
}

/* The call's draw, if it is one of this kind (else none: its record was not made) */
static NativeDraw *drawing(uint32_t kind)
{
    return g_on > 0 && g_drawing && g_draw.kind == kind ? &g_draw : NULL;
}

/* What the draw takes after the library's state flush */
static void after_state(NativeDraw *d)
{
    uint32_t i;
    d3dn_passthrough(d);
    d->st.rc.stage_program = g_stage_program;
    for (i = 0; i < 4; i++) {
        memcpy(d->st.rc.bump_mat[i], g_bump[i], 16);
        memcpy(d->st.rc.bump_ls[i], &g_bump[i][4], 8);
    }
}

/* After SetStateVB: DrawVertices (3) and DrawIndexedVertices (4, the call's 16-bit indices) */
uint32_t __cdecl port_native_draw_vertices(uint32_t kind, uint32_t count, uint32_t start, const void *pindex)
{
    NativeDraw *d = drawing(kind);
    if (!d || !count || (kind == 4 && !pindex))
        return 0;
    d->index = kind == 4 ? (const uint16_t *)pindex : NULL;
    d->first = start;
    d->count = count;
    after_state(d);
    return draw_now(d);
}

/* After SetStateUP: DrawVerticesUP (1) and DrawIndexedVerticesUP (2), their vertices the call's
   own, `stride` bytes apart, read where they are */
uint32_t __cdecl port_native_draw_up(uint32_t kind, uint32_t count, const void *pindex, const void *data,
                                     uint32_t stride)
{
    NativeDraw *d = drawing(kind);
    uint32_t i;
    if (!d || d->layout != 1 || !count || !data || !stride || stride > 255 || (kind == 2 && !pindex))
        return 0;
    for (i = 0; i < 16; i++)
        d->fmt[i] = (d->fmt[i] & 0xFF) | (stride << 8);
    d->layout = 2;
    d->data = (const uint8_t *)data;
    d->index = kind == 2 ? (const uint16_t *)pindex : NULL;
    d->first = 0;
    d->count = count;
    after_state(d);
    return draw_now(d);
}

/* Begin/End: after Begin's SetState the native path takes the bracket (1), and the library pushes
   nothing until End. Each position given (SetVertexData*, register -1) is a vertex of every input
   the draw reads, at its current value, kept here as interleaved float4s; at End they are drawn
   (port_native_end) */
#define BRACKET_MAX 4096                     /* vertices */
static uint8_t g_bv[BRACKET_MAX * 15 * 16];  /* at most 15 inputs: the stride is a byte */
static uint8_t g_bslot[16];
static uint32_t g_bk, g_bn;
static int g_bracket;

uint32_t __cdecl port_native_begin(void)
{
    NativeDraw *d = drawing(5);
    uint32_t need, i;
    if (!d || !render_active())
        return 0;
    after_state(d);
    need = d->mode == RD_VS_FF ? d3dn_ff_need(&d->ff) : d->need;
    for (g_bk = 0, i = 0; i < 16; i++)
        if ((need >> i) & 1)
            g_bslot[g_bk++] = (uint8_t)i;
    if (!g_bk || g_bk > 15)
        return 0;
    g_bn = 0;
    g_bracket = 1;
    return 1;
}

/* A value given inside a bracket the native path holds (in the constants already): 1, the library
   pushes nothing; a position adds the vertex */
uint32_t __cdecl port_native_vertex_data(int32_t reg)
{
    const float (*now)[4];
    uint32_t k, ever;
    if (!g_bracket)
        return 0;
    if (reg < 0) {
        if (g_bn < BRACKET_MAX) {
            now = d3dn_attributes(&ever);
            for (k = 0; k < g_bk; k++)
                memcpy(g_bv + (g_bn * g_bk + k) * 16, now[g_bslot[k]], 16);
        }
        g_bn++;
    }
    return 1;
}

uint32_t __cdecl port_native_end(void)
{
    NativeDraw *d = drawing(5);
    uint32_t i, stride = g_bk * 16;
    if (!g_bracket)
        return 0;
    g_bracket = 0;
    if (!d || !g_bn)
        return 0;
    if (g_bn > BRACKET_MAX) {
        port_log("native: a Begin/End draw of %u vertices, more than %u: not drawn\n", g_bn, BRACKET_MAX);
        g_drawing = 0;
        return 0;
    }
    d->has_off = 0;
    for (i = 0; i < 16; i++)
        d->fmt[i] = SIZEANDTYPE_DISABLED;
    for (i = 0; i < g_bk; i++) {
        d->fmt[g_bslot[i]] = 0x42 | (stride << 8);   /* float, 4 */
        d->off[g_bslot[i]] = i * 16;
        d->has_off |= 1u << g_bslot[i];
    }
    d->layout = 2;
    d->data = g_bv;
    d->first = 0;
    d->count = g_bn;
    return draw_now(d);
}

/* Swap's copy of the frame (present.cpp, SwapCopyBlt), after its SetState: one triangle of three
   vertices, each a position and a texture coordinate (inputs 0 and 9, two floats), drawn with
   the passthrough program; 1 drawn */
uint32_t __cdecl port_native_swap_copy(void *dev, const float *v)
{
    NativeDraw *d;
    uint32_t i;
    if (!d3dn_on())
        return 0;
    d = record(dev, 6, 5, 3, 0);
    after_state(d);
    d->has_off = (1u << 0) | (1u << 9);
    for (i = 0; i < 16; i++)
        d->fmt[i] = SIZEANDTYPE_DISABLED;
    d->fmt[0] = d->fmt[9] = 0x22 | (16u << 8);    /* float, 2 */
    d->off[0] = 0;
    d->off[9] = 8;
    d->layout = 2;
    d->data = (const uint8_t *)v;
    return draw_now(d);
}

/* Clear: each rectangle cleared now (clear.cpp); 1 done, 0 not (no GPU) */
uint32_t __cdecl port_native_clear(void *dev, uint32_t flags, uint32_t color, uint32_t zs, uint32_t rh,
                                   uint32_t rv)
{
    static RdState st;
    uint32_t argb = color;
    if (!d3dn_on() || !render_active() || !d3dn_state(dev, &st))
        return 0;
    g_clears++;
    if (st.bpp == 2 && !(color & 0xFFFF0000u)) {   /* a 5:6:5 colour, widened */
        uint32_t r = (color >> 11) & 31, g = (color >> 5) & 63, b = color & 31;
        argb = 0xFF000000u | (((r << 3) | (r >> 2)) << 16) | (((g << 2) | (g >> 4)) << 8)
             | ((b << 3) | (b >> 2));
    }
    st.surf_host = (uint8_t *)xbox_GetMemoryOffset() + st.surf_va;
    render_clear_rect(&st, flags, argb, st.zmax == 65535.0f ? (float)(zs & 0xFFFF) : (float)(zs >> 8),
                       zs & 0xFF, (int)(rh & 0xFFFF), (int)(rh >> 16), (int)(rv & 0xFFFF), (int)(rv >> 16));
    if (g_log_left)
        port_log("[DRAWLOG]        clear %X colour %08X | rt %08X %ux%u z %08X | x %u..%u y %u..%u\n", flags, argb,
                 st.surf_va, st.width, st.height, st.zeta_key, rh & 0xFFFF, rh >> 16, rv & 0xFFFF, rv >> 16);
    return 1;
}

/* Swap, when it shows a frame: the render target it is called with, shown now (d3d_present.c) */
void __cdecl port_native_present(void *dev)
{
    static RdState st;
    if (!d3dn_on())
        return;
    if (++g_flips % 3600 == 0)
        report();
    if (g_log_left)
        port_log("[DRAWLOG]        swap %lu\n", g_flips);
    draw_log_key();
    {
        static int was = -1;
        int now = d3dn_menu_screen();
        if (now != was && (was >= 0 || now))
            port_log("[GL] %s\n", now ? "menu screen: depth kept exactly" : "game depth again");
        was = now;
        if (g_menu > 0)
            g_menu--;
    }
    if (!d3dn_state(dev, &st))
        st.surf_va = st.pitch = 0;
    d3dn_present(st.pitch ? st.surf_va : 0, st.pitch, g_frame_draws);
    g_frame_draws = 0;
}
