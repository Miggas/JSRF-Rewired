/* port/host/d3d_native.c -- the draws, clears and swaps, from the port's Direct3D straight to the
   renderer.

   At each of the game's draws, clears and swaps the port's Direct3D (src/D3D: d3d_draw.cpp,
   d3d_device.cpp) calls in here. The draw's state is taken from it (d3d_state.c, d3d_vertex.c) at
   the start of the call (port_native_draw), and the draw goes to the renderer (d3d_draw.c) before
   the call returns: a draw is never kept past its call, so there is one at a time. A clear goes
   at Clear, and the frame is shown at Swap (d3d_present.c). A draw the renderer cannot take is
   not drawn; the counts say why (report).

   F9 logs the next draws, each with its state (RECOMP_GL_DRAWLOG_N of them, 1500 by default). */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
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

/* Models whose parts hide each other only by depth and which fade as a whole (Jet2's PortExactDepth:
   the race's FINAL LAP banner, a face inside a black outline shell drawn at alpha 0.85; the arrow to
   a stage's entry, CFlagMarker).
   While this is on, draws keep the title's exact depth, as on menu screens (bg_far 2, render.c),
   and the see-through fix leaves them as drawn. */
static int g_title_z;

void __cdecl port_depth_title_z(int on)
{
    g_title_z = on;
}

int d3dn_title_z(void)
{
    return g_title_z;
}

/* The map's backdrop layers (StageBin::DrawStatic), on every stage: drawn at the far plane (bg_far 1, render.c), behind every map piece,
   shown only where nothing is drawn. The recomp's v200d/e. */
static int g_backdrop_far;

void __cdecl port_depth_backdrop(int on)
{
    g_backdrop_far = on;
}

int d3dn_backdrop_far(void)
{
    return g_backdrop_far;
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

unsigned long d3dn_draw_count(void) { return g_draws; }   /* info_view.cpp */

void host_write_watch_frame(void);   /* host/write_watch.c */
int xbox_gw_enabled(void);
void xbox_gw_stats(uint64_t *f, uint64_t *p, uint64_t *m);
void render_watch_counts(uint64_t *skipped, uint64_t *hashed);   /* render/render.c */
int render_surface_counts(char *b, int n);
void render_constant_counts(uint64_t *ranges, uint64_t *rows);
int render_gl_stats(char *b, size_t n, uint64_t draws);
void rb_program_stats(unsigned *hits, unsigned *misses, uint64_t *ticks);   /* render/backend.h */
void rb_program_load_ticks(uint64_t *ticks);
void host_io_thread(void);                 /* host/host_paths.cpp */
void host_io_stats(uint64_t out[8]);

/* The counts, once a minute of frames: closing the window ends the process without atexit */
uint64_t d3dn_time[D3DN_T_N];
int d3dn_timed;
static uint64_t g_timed_draws;

uint64_t d3dn_ticks(void)
{
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (uint64_t)c.QuadPart;
}

/* Each frame longer than 50 ms, with where its time went: the drawing path (the game thread's
   time in it, where the frame was timed), the shaders compiled in it (cache misses, on the GL thread, waited for), and the rest
   (the game's own work: its update, file reads, loading). At most 400 lines. */
static void slow_frames(void)
{
    static uint64_t last_t, last_draws, last_time[D3DN_T_N], last_ct, last_lt, last_io[8];
    uint64_t io[8];
    static unsigned last_hits, last_miss;
    static int left = 400;
    static double tick_ms;
    uint64_t t = d3dn_ticks(), ct, lt, path = 0;
    unsigned hits, miss;
    int i;
    if (tick_ms == 0.0) {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        tick_ms = 1000.0 / (double)f.QuadPart;
        host_io_thread();                  /* this is the game's thread */
    }
    host_io_stats(io);
    rb_program_stats(&hits, &miss, &ct);
    rb_program_load_ticks(&lt);
    for (i = 0; i < D3DN_T_N; i++)
        path += d3dn_time[i] - last_time[i];
    if (last_t && left > 0) {
        double ms = (double)(t - last_t) * tick_ms;
        if (ms > 50.0) {
            double pm = (double)path * tick_ms, cm = (double)(ct - last_ct) * tick_ms;
            left--;
            char drawing[32] = "";
            if (d3dn_timed)
                snprintf(drawing, sizeof drawing, ", drawing %.0f ms", pm);
            port_log("slow frame: %.0f ms at swap %lu: %llu draws%s; %u shaders compiled"
                     " (%.0f ms), %u loaded from the cache (%.0f ms); the rest %.0f ms\n", ms, g_flips,
                     (unsigned long long)(g_draws - last_draws), drawing, miss - last_miss, cm,
                     hits - last_hits, (double)(lt - last_lt) * tick_ms, ms - pm > 0.0 ? ms - pm : 0.0);
            port_log("  of the rest: %llu files opened (%.0f ms), %llu reads of %llu KB (%.0f ms),"
                     " %llu sleeps and waits (%.0f ms)\n",
                     (unsigned long long)(io[0] - last_io[0]), (double)(io[1] - last_io[1]) * tick_ms,
                     (unsigned long long)(io[2] - last_io[2]), (unsigned long long)((io[3] - last_io[3]) >> 10),
                     (double)(io[4] - last_io[4]) * tick_ms, (unsigned long long)(io[5] - last_io[5]),
                     (double)(io[6] - last_io[6]) * tick_ms);
        }
    }
    if (d3dn_timed)
        g_timed_draws += g_draws - last_draws;
    d3dn_timed = g_flips % D3DN_TIMED == 0;
    last_t = t;
    last_draws = g_draws;
    for (i = 0; i < D3DN_T_N; i++)
        last_time[i] = d3dn_time[i];
    last_ct = ct;
    last_lt = lt;
    memcpy(last_io, io, sizeof io);
    last_hits = hits;
    last_miss = miss;
}

static void report(void)
{
    char b[512];
    int i, o;
    o = snprintf(b, sizeof b, "native: %lu draws, %lu clears, %lu swaps;", g_draws, g_clears, g_flips);
    for (i = 0; i < D3DN_WHY && o < (int)sizeof b; i++)
        if (g_why[i])
            o += snprintf(b + o, sizeof b - (size_t)o, " %s %lu", g_why_name[i], g_why[i]);
    port_log("%s\n", b);
    if (xbox_gw_enabled()) {
        uint64_t written, polls, marks, skipped, hashed;
        xbox_gw_stats(&written, &polls, &marks);
        render_watch_counts(&skipped, &hashed);
        port_log("watch: %llu checks unchanged unhashed, %llu hashed; %llu page writes seen in %llu polls\n",
                 (unsigned long long)skipped, (unsigned long long)hashed,
                 (unsigned long long)written, (unsigned long long)polls);
        (void)marks;
    }
    {
        char t[320];
        render_surface_counts(t, sizeof t);
        port_log("%s\n", t);
    }
    {
        /* the game thread's time in the drawing path since the last report */
        static uint64_t last[D3DN_T_N], last_draws;
        LARGE_INTEGER f;
        double ms[D3DN_T_N], all = 0.0;
        uint64_t nd = g_timed_draws - last_draws;
        int i;
        QueryPerformanceFrequency(&f);
        for (i = 0; i < D3DN_T_N; i++) {
            ms[i] = (double)(d3dn_time[i] - last[i]) * 1000.0 / (double)f.QuadPart;
            all += ms[i];
            last[i] = d3dn_time[i];
        }
        last_draws = g_timed_draws;
        port_log("draw time: %.0f ms for the %llu draws timed (%.2f us each): state %.0f, layout %.0f,"
                 " data %.0f, renderer %.0f\n", all, (unsigned long long)nd,
                 nd ? all * 1000.0 / (double)nd : 0.0, ms[0], ms[1], ms[2], ms[3]);
        {
            static uint64_t last_ranges, last_rows;
            uint64_t ranges, rows;
            render_constant_counts(&ranges, &rows);
            port_log("constants: %llu ranges, %llu rows copied (%.1f a range)\n",
                     (unsigned long long)(ranges - last_ranges), (unsigned long long)(rows - last_rows),
                     ranges > last_ranges ? (double)(rows - last_rows) / (double)(ranges - last_ranges) : 0.0);
            last_ranges = ranges;
            last_rows = rows;
        }
        {
            char t[768];
            if (render_gl_stats(t, sizeof t, g_draws))
                port_log("%s\n", t);
        }
    }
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

/* The call's draw, with the device's state as it is now */
static NativeDraw *record(uint32_t kind, uint32_t prim, uint32_t count, uint32_t start)
{
    NativeDraw *d = &g_draw;
    g_draws++;
    d->kind = kind;
    d->data = NULL;
    d->index = NULL;
    {
        uint64_t t0 = d3dn_draw_ticks(), t1;
        d->ok = d3dn_state(&d->st, &d->has_ps);
        t1 = d3dn_draw_ticks();
        d3dn_vertex(d);
        d3dn_time[D3DN_T_STATE] += t1 - t0;
        d3dn_time[D3DN_T_LAYOUT] += d3dn_draw_ticks() - t1;
    }
    d->prim = prim;
    d->count = count;
    d->first = start;
    g_drawing = 1;
    return d;
}

void __cdecl port_native_draw(void *dev, uint32_t kind, uint32_t prim, uint32_t count, uint32_t start,
                              const void *pindex)
{
    (void)dev;
    (void)pindex;
    if (d3dn_on())
        record(kind, prim, count, start);
}

/* The call's draw, if it is one of this kind (else none: its record was not made) */
static NativeDraw *drawing(uint32_t kind)
{
    return g_on > 0 && g_drawing && g_draw.kind == kind ? &g_draw : NULL;
}

/* What the draw takes before it is drawn: the passthrough program, the stage program and the bump
   environment (src/D3D/d3d_pixel.cpp) */
static void after_state(NativeDraw *d)
{
    uint32_t i;
    PortD3DView v;
    d3dn_passthrough(d);
    port_d3d_view(&v);
    d->st.rc.stage_program = v.stage_program;
    for (i = 0; i < 4; i++) {
        memcpy(d->st.rc.bump_mat[i], v.bump[i], 16);
        memcpy(d->st.rc.bump_ls[i], &v.bump[i][4], 8);
    }
}

/* DrawVertices (3) and DrawIndexedVertices (4, the call's 16-bit indices) */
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

/* DrawVerticesUP (1) and DrawIndexedVerticesUP (2), their vertices the call's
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

/* Begin/End: after Begin the native path takes the bracket (1). Each position given (SetVertexData*, register -1) is a vertex of every input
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

/* A value given inside a bracket the native path holds (in the constants already): 1; a position
   adds the vertex */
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

/* Clear: each rectangle cleared now (src/D3D/d3d_device.cpp); 1 done, 0 not (no GPU) */
uint32_t __cdecl port_native_clear(void *dev, uint32_t flags, uint32_t color, uint32_t zs, uint32_t rh,
                                   uint32_t rv)
{
    (void)dev;
    static RdState st;
    uint32_t argb = color;
    if (!d3dn_on() || !render_active() || !d3dn_state(&st, NULL))
        return 0;
    g_clears++;
    if (st.bpp == 2 && !(color & 0xFFFF0000u)) {   /* a 5:6:5 colour, widened */
        uint32_t r = (color >> 11) & 31, g = (color >> 5) & 63, b = color & 31;
        argb = 0xFF000000u | (((r << 3) | (r >> 2)) << 16) | (((g << 2) | (g >> 4)) << 8)
             | ((b << 3) | (b >> 2));
    }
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
    (void)dev;
    host_write_watch_frame();        /* the pages written this frame, for the next frame's checks */
    static RdState st;
    if (!d3dn_on())
        return;
    if (++g_flips % 3600 == 0)
        report();
    slow_frames();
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
    if (!d3dn_state(&st, NULL))
        st.surf_va = st.pitch = 0;
    d3dn_present(st.pitch ? st.surf_va : 0, st.pitch, g_frame_draws);
    g_frame_draws = 0;
}
