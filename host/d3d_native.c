/* port/host/d3d_native.c -- the draws, clears and swaps, from the library straight to the renderer.

   At each of the game's draws, clears and swaps the library calls in here (XDK/D3D: draw.cpp,
   clear.cpp, present.cpp). The draw's state is taken from Direct3D (d3d_state.c, d3d_vertex.c),
   and the draw goes to the renderer at once (d3d_draw.c), when the library has finished setting
   it up; a clear goes at Clear, and the frame is shown at Swap. The library then pushes none of
   their commands. A draw the renderer cannot take is left to the library to push, and the
   executor draws it from the push buffer as before, with Direct3D's state (the 0x7F tag ahead of
   it: native_state).

   RECOMP_D3D_NATIVE=0: the executor's decoding of the commands throughout. */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include "d3d_native.h"

extern int (*g_nv2a_native_state)(uint32_t tag, NvGlState *st, NvGlVsState *vs);
extern int g_nv2a_native_presents;           /* nv2a_pb_exec.c: Swap shows the frame, not FLIP_STALL */
void nv2a_present(uint32_t show, uint32_t pitch, uint32_t draws);

#define TAG_DRAW     0x7F000000u
#define SEQ_MAX      0x00FFFFFFu

#define RING 8192                            /* draws not yet reached by the executor */
static NativeDraw *g_ring;
static uint32_t g_seq;

#define IDX_RING (1u << 22)                  /* indices of draws not yet drawn: 16 MB */
static uint32_t *g_idx;
static uint32_t g_idx_put;                   /* indices written, all told */

/* UP draws' vertices, copied at the call (the game's buffer is its own again once the call
   returns); a draw's copy is one piece, never across the end */
#define UP_RING  (4u << 20)
#define UP_CHUNK (UP_RING / 4)                /* the largest copy */
static uint8_t *g_up;
static volatile uint32_t g_up_put;           /* bytes written, all told (the game's thread) */

static int g_on = -1;
static unsigned long g_draws, g_lost, g_clears, g_flips;
static unsigned long g_why[D3DN_WHY];      /* draws: drawn here, or why not */
static uint32_t g_frame_draws;             /* drawn since the last swap (the window's title) */

static uint32_t next_seq(uint32_t *seq)
{
    if (++*seq > SEQ_MAX)
        *seq = 1;
    return *seq;
}

/* ---- the executor's side ---- */

/* The NvGlState fields taken from Direct3D: everything but what the executor still adjusts after
   (widescreen, the HUD); those marked 1 only with a pixel shader whose final combiner it saw */
typedef struct { uint16_t off, words, ps_only; } Field;
#define FLD(n, w, ps) { (uint16_t)offsetof(NvGlState, n), w, ps }
static const Field g_fields[] = {
    FLD(surf_va, 1, 0), FLD(bpp, 1, 0), FLD(pitch, 1, 0), FLD(width, 1, 0), FLD(height, 1, 0),
    FLD(surf_has_alpha, 1, 0), FLD(clip_x, 1, 0), FLD(clip_y, 1, 0), FLD(clip_w, 1, 0), FLD(clip_h, 1, 0),
    FLD(zeta_key, 1, 0), FLD(zmax, 1, 0),
    FLD(depth_test, 1, 0), FLD(depth_func, 1, 0), FLD(depth_mask, 1, 0),
    FLD(stencil_test, 1, 0), FLD(stencil_wmask, 1, 0), FLD(stencil_func, 1, 0), FLD(stencil_ref, 1, 0),
    FLD(stencil_mask, 1, 0), FLD(stencil_fail, 1, 0), FLD(stencil_zfail, 1, 0), FLD(stencil_zpass, 1, 0),
    FLD(blend_enable, 1, 0), FLD(blend_sfactor, 1, 0), FLD(blend_dfactor, 1, 0), FLD(blend_equation, 1, 0),
    FLD(blend_color, 1, 0), FLD(color_mask, 1, 0),
    FLD(cull_enable, 1, 0), FLD(cull_face, 1, 0), FLD(front_face, 1, 0),
    FLD(poly_offset, 1, 0), FLD(poly_factor, 1, 0), FLD(poly_units, 1, 0),
    FLD(alpha_test, 1, 0), FLD(alpha_func, 1, 0), FLD(alpha_ref, 1, 0),
    FLD(fog_color, 4, 0),
    FLD(rc.color_icw, 8, 0), FLD(rc.alpha_icw, 8, 0), FLD(rc.color_ocw, 8, 0), FLD(rc.alpha_ocw, 8, 0),
    FLD(rc.factor0, 8, 0), FLD(rc.factor1, 8, 0), FLD(rc.final0, 1, 0), FLD(rc.final1, 1, 0),
    FLD(rc.final_c0, 1, 1), FLD(rc.final_c1, 1, 1), FLD(rc.control, 1, 0), FLD(rc.other_input, 1, 1),
    FLD(clip_plane_mode, 1, 1), FLD(ws_box, 1, 0), FLD(sclip_w, 1, 0),
};

/* The draw's NativeDraw, copied out: the game may be filling the slot for a newer draw */
static int take(uint32_t tag, NativeDraw *d)
{
    const NativeDraw *s = &g_ring[tag % RING];
    if (!tag || s->tag != tag)
        return 0;
    *d = *s;
    if (s->tag != tag) {
        g_lost++;
        return 0;
    }
    return 1;
}

static void vertex_ff(const PortFF *ff, NvGlVsState *vs)
{
    static const float ident[16] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
    unsigned i;
    vs->ff.skin_mode = (int32_t)ff->skin;
    if (ff->matrices) {
        memcpy(vs->ff.mv[0], ff->mv[0], sizeof vs->ff.mv[0]);
        if (ff->skin) memcpy(vs->ff.mv[1], ff->mv[1], 3 * sizeof vs->ff.mv[0]);
        memcpy(vs->ff.composite, ff->composite, sizeof vs->ff.composite);
        if (ff->inverse == 1) memcpy(vs->ff.inv_mv0, ff->inv_mv0, sizeof ff->inv_mv0);
    }
    for (i = 0; i < 4; i++) {
        vs->ff.texmat_on[i] = ff->texmat_on[i] != 0;
        if (ff->texmat_on[i] == 1) memcpy(vs->ff.texmat[i], ff->texmat[i], sizeof vs->ff.texmat[i]);
        vs->ff.texgen[i][0] = (int32_t)ff->texgen[i][0];
        vs->ff.texgen[i][1] = (int32_t)ff->texgen[i][1];
        vs->ff.texgen[i][2] = (int32_t)ff->texgen[i][2];
        memcpy(vs->ff.texplane[i], ident, sizeof ident);
    }
    vs->ff.lighting = ff->lighting;
    if (!ff->lighting)
        return;
    memcpy(vs->ff.scene_ambient, ff->scene_ambient, 12);
    memcpy(vs->ff.emission, ff->emission, 12);
    vs->ff.mat_alpha = ff->mat_alpha;
    vs->ff.color_material = ff->color_material;
    vs->ff.light_enable = ff->enable_mask;
    vs->ff.specular_on = ff->specular_on;
    for (i = 0; i < ff->nlights; i++) {
        memcpy(vs->ff.l_amb[i], ff->l_amb[i], 12);
        memcpy(vs->ff.l_dif[i], ff->l_dif[i], 12);
        memcpy(vs->ff.l_spc[i], ff->l_spc[i], 12);
        vs->ff.l_range[i] = ff->l_range[i];
        if (((ff->enable_mask >> (2 * i)) & 3) == 1) {
            memcpy(vs->ff.l_half[i], ff->l_half[i], 12);
            memcpy(vs->ff.l_dir[i], ff->l_dir[i], 12);
        } else {
            memcpy(vs->ff.l_pos[i], ff->l_pos[i], 12);
            memcpy(vs->ff.l_att[i], ff->l_att[i], 12);
        }
    }
}

/* A draw the executor makes (one the renderer could not take): its state and vertex shader, over
   the executor's own */
static int native_state(uint32_t tag, NvGlState *st, NvGlVsState *vs)
{
    static NativeDraw d;                     /* the executor's thread only */
    unsigned i;
    if (!take(tag, &d) || !d.ok)
        return 0;
    for (i = 0; i < sizeof g_fields / sizeof g_fields[0]; i++) {
        const Field *f = &g_fields[i];
        if (f->ps_only && !(d.has_ps && st->rc_seen))
            continue;
        memcpy((uint8_t *)st + f->off, (const uint8_t *)&d.st + f->off, f->words * 4u);
    }
    for (i = 0; i < 4; i++) {
        NvGlTexture t = d.st.tex[i];
        if (t.valid && st->tex[i].valid) {   /* what the renderer does not read: the executor's */
            if (t.normalised) t.pitch = st->tex[i].pitch;
            if (t.color != 0x0B) t.palette = st->tex[i].palette;
        }
        st->tex[i] = t;
    }
    if (!vs || d.mode != (uint8_t)vs->mode)
        return 1;
    if (d3dn_constants_apply(d.cpos) && vs->consts) {
        vs->consts = d3dn_constants(&vs->const_gen);
        vs->const_changed = d3dn_constants_changed;
    }
    if (d.mode == NV_GL_VS_PROGRAM) {
        uint32_t gen;
        const uint32_t (*p)[4] = d3dn_program(&d, &gen);
        if (p) {
            vs->prog = p;
            vs->nins = (int)d.nins;
            vs->prog_gen = gen;
        }
    } else
        vertex_ff(&d.ff, vs);
    vs->fog_enable = d.fog_enable;
    if (d.fog_enable) {
        vs->fog_mode = d.fog_mode;
        vs->fog_param[0] = d.fog_param[0];
        vs->fog_param[1] = d.fog_param[1];
    }
    return 1;
}

/* A draw's vertex numbers: an indexed draw's indices, a vertex buffer draw's run */
static int vertex_numbers(const NativeDraw *d, uint32_t *idx, uint32_t max, uint32_t *n)
{
    uint32_t i, count = d->count < max ? d->count : max;
    if (d->kind == 4) {
        if (g_idx_put - d->idx_pos > IDX_RING)
            goto lost;
        for (i = 0; i < count; i++)
            idx[i] = g_idx[(d->idx_pos + i) & (IDX_RING - 1)];
        if (g_idx_put - d->idx_pos > IDX_RING)   /* overwritten while copied */
            goto lost;
    } else
        for (i = 0; i < count; i++)
            idx[i] = d->first + i;
    *n = count;
    return 1;
lost:
    g_lost++;
    return 0;
}

/* A draw, to the renderer now (d3d_draw.c): 1 drawn, or nothing in it to draw; 0 the library
   pushes it and the executor draws it */
static int draw_now(const NativeDraw *d)
{
    static uint32_t idx[131072];
    uint32_t n, tris;
    int why;
    if (!vertex_numbers(d, idx, 131072u, &n) || !n)
        return 0;
    why = d3dn_draw(d, idx, n, &tris);
    g_why[why]++;
    if (why == D3DN_DRAWN)
        g_frame_draws++;
    return why == D3DN_DRAWN || why == D3DN_EMPTY;
}

/* The counts, once a minute of frames: closing the window ends the process without atexit */
static void report(void)
{
    static const char *const why[D3DN_WHY] = { "drawn", "no GPU", "constant writes",
        "program", "SetModelView", "constants lost", "spread", "format", "ring full", "no triangles" };
    char b[512];
    int i, o;
    o = snprintf(b, sizeof b, "native: %lu draws, %lu clears, %lu swaps, %lu lost;", g_draws, g_clears,
                 g_flips, g_lost);
    for (i = 0; i < D3DN_WHY && o < (int)sizeof b; i++)
        if (g_why[i])
            o += snprintf(b + o, sizeof b - (size_t)o, " %s %lu", why[i], g_why[i]);
    port_log("%s\n", b);
}

int d3dn_on(void)
{
    const char *e;
    if (g_on >= 0)
        return g_on;
    e = getenv("RECOMP_D3D_NATIVE");
    g_on = !(e && e[0] == '0');
    if (g_on) {
        g_ring = (NativeDraw *)calloc(RING, sizeof(NativeDraw));
        g_idx = (uint32_t *)malloc(IDX_RING * sizeof(uint32_t));
        g_up = (uint8_t *)malloc(UP_RING);
        if (!g_ring || !g_idx || !g_up || !d3dn_vertex_init() || !d3dn_constants_init())
            g_on = 0;
    }
    if (g_on) {
        g_nv2a_native_state = native_state;
        g_nv2a_native_presents = 1;
    }
    port_log("native: draws, clears and swaps described by Direct3D (%s)\n",
             g_on ? "RECOMP_D3D_NATIVE=0 for the decoded commands" : "off");
    return g_on;
}

/* ---- the game's side ---- */

/* What the library computes while it flushes its state (SetStateVB), after port_native_draw: the
   shader stage program (LazySetShaderStageProgram) and the bump environment it sent, kept here
   as sent and given to the draw at port_native_draw_vertices */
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

/* A new draw in the ring, with the device's state as it is now */
static NativeDraw *record(void *dev, uint32_t kind, uint32_t prim, uint32_t count, uint32_t start)
{
    NativeDraw *d;
    uint32_t seq;
    g_draws++;
    seq = next_seq(&g_seq);
    d = &g_ring[seq % RING];
    d->tag = 0;                              /* not a match while it is being filled */
    d->kind = kind;
    d->up = 0;
    d->ok = d3dn_state(dev, &d->st);
    d->has_ps = DEV_PTR(dev, DEV_PIXELSHADER) != NULL;
    d3dn_vertex(dev, d);
    d->cpos = d3dn_constants_mark();
    d->prim = prim;
    d->count = count;
    d->first = start;
    d->taken = 0;
    d->tag = seq;
    return d;
}

uint32_t __cdecl port_native_draw(void *dev, uint32_t kind, uint32_t prim, uint32_t count, uint32_t start,
                                  const void *pindex)
{
    (void)pindex;
    if (!d3dn_on())
        return 0;
    return TAG_DRAW | record(dev, kind, prim, count, start)->tag;
}

/* Room in the copy ring for a draw's vertices, in one piece; the copy is the caller's, then
   up_done */
static uint8_t *up_room(NativeDraw *d, uint32_t bytes)
{
    uint32_t p = g_up_put;
    if ((p % UP_RING) + bytes > UP_RING)
        p += UP_RING - p % UP_RING;          /* to the start: one piece */
    d->up_pos = p;
    return g_up + p % UP_RING;
}

/* The copy made: the draw takes its vertices from it, a run from 0 */
static void up_done(NativeDraw *d, uint32_t count, uint32_t bytes)
{
    g_up_put = d->up_pos + bytes;
    d->up = 1;
    d->layout = 2;
    d->first = 0;
    d->count = count;
    d->taken = 1;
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

uint32_t __cdecl port_native_draw_vertices(uint32_t kind, uint32_t count, uint32_t start, const void *pindex)
{
    NativeDraw *d;
    uint32_t i;
    if (g_on <= 0)
        return 0;
    d = &g_ring[g_seq % RING];
    if (d->tag != g_seq || d->kind != kind || !count || count > 131072u)
        return 0;
    if (kind == 4) {
        const uint16_t *w = (const uint16_t *)pindex;
        uint32_t p = g_idx_put;
        if (!w)
            return 0;
        for (i = 0; i < count; i++)
            g_idx[(p + i) & (IDX_RING - 1)] = w[i];
        d->idx_pos = p;
        g_idx_put = p + count;
    } else
        d->first = start;
    d->count = count;
    after_state(d);
    d->taken = 1;
    return draw_now(d);
}

/* After SetStateUP: an UP draw's vertices copied here (an indexed one's in index order, so it
   draws as a run) and drawn; 0 for the library to push them itself */
uint32_t __cdecl port_native_draw_up(uint32_t kind, uint32_t count, const void *pindex, const void *data,
                                     uint32_t stride)
{
    NativeDraw *d;
    uint32_t i, bytes;
    uint8_t *dst;
    if (g_on <= 0)
        return 0;
    d = &g_ring[g_seq % RING];
    bytes = count * stride;
    if (d->tag != g_seq || d->kind != kind || d->layout != 1 || !count || count > 131072u
            || !data || !stride || stride > 255 || bytes > UP_CHUNK || (kind == 2 && !pindex))
        return 0;
    dst = up_room(d, bytes);
    if (kind == 1)
        memcpy(dst, data, bytes);
    else
        for (i = 0; i < count; i++)
            memcpy(dst + i * stride, (const uint8_t *)data + ((const uint16_t *)pindex)[i] * stride, stride);
    for (i = 0; i < 16; i++)
        d->fmt[i] = (d->fmt[i] & 0xFF) | (stride << 8);
    after_state(d);
    up_done(d, count, bytes);
    return draw_now(d);
}

/* Begin/End: after Begin's SetState the native path takes the bracket (1), and the library pushes
   nothing until End. Each position given (SetVertexData*, register -1) is a vertex of every input
   the draw reads, at its current value; at End they are copied like an UP draw's, interleaved
   float4s, and drawn (port_native_end) */
#define BRACKET_MAX 4096                     /* vertices; at most 15 inputs: within UP_CHUNK */
static uint8_t g_bv[BRACKET_MAX * 15 * 16];
static uint8_t g_bslot[16];
static uint32_t g_bk, g_bn;
static int g_bracket;

uint32_t __cdecl port_native_begin(void)
{
    NativeDraw *d;
    uint32_t need, i;
    if (g_on <= 0 || !nv2a_gl_active())
        return 0;
    d = &g_ring[g_seq % RING];
    if (d->tag != g_seq || d->kind != 5)
        return 0;
    after_state(d);
    need = d->mode == NV_GL_VS_FF ? d3dn_ff_need(&d->ff) : d->need;
    for (g_bk = 0, i = 0; i < 16; i++)
        if ((need >> i) & 1)
            g_bslot[g_bk++] = (uint8_t)i;
    if (!g_bk || g_bk > 15)
        return 0;
    g_bn = 0;
    g_bracket = 1;
    return 1;
}

/* A value given inside a bracket the native path holds (in the constant log already): 1, the
   library pushes nothing; a position adds the vertex */
uint32_t __cdecl port_native_vertex_data(int32_t reg)
{
    const float (*now)[4];
    uint32_t k;
    if (!g_bracket)
        return 0;
    if (reg < 0) {
        if (g_bn < BRACKET_MAX) {
            now = d3dn_attributes_now();
            for (k = 0; k < g_bk; k++)
                memcpy(g_bv + (g_bn * g_bk + k) * 16, now[g_bslot[k]], 16);
        }
        g_bn++;
    }
    return 1;
}

uint32_t __cdecl port_native_end(void)
{
    NativeDraw *d;
    uint32_t i, stride = g_bk * 16, bytes = g_bn * stride;
    if (!g_bracket)
        return 0;
    g_bracket = 0;
    d = &g_ring[g_seq % RING];
    if (d->tag != g_seq || d->kind != 5 || !g_bn)
        return 0;
    if (g_bn > BRACKET_MAX) {
        port_log("native: a Begin/End draw of %u vertices, more than %u: not drawn\n", g_bn, BRACKET_MAX);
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
    memcpy(up_room(d, bytes), g_bv, bytes);
    up_done(d, g_bn, bytes);
    return draw_now(d);
}

/* Swap's copy of the frame (present.cpp, SwapCopyBlt), after its SetState: one triangle of three
   vertices, each a position and a texture coordinate (inputs 0 and 9, two floats), drawn with
   the passthrough program; 1 drawn, 0 the library pushes its own commands */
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
    memcpy(up_room(d, 48), v, 48);
    up_done(d, 3, 48);
    return draw_now(d);
}

const uint8_t *d3dn_up_data(const NativeDraw *d)
{
    if (g_up_put - d->up_pos > UP_RING - UP_CHUNK)   /* the copies since may have reached it */
        return NULL;
    return g_up + d->up_pos % UP_RING;
}

/* Clear: each rectangle cleared now (clear.cpp); 1 done, 0 the library pushes it (no GPU yet) */
uint32_t __cdecl port_native_clear(void *dev, uint32_t flags, uint32_t color, uint32_t zs, uint32_t rh,
                                   uint32_t rv)
{
    static NvGlState st;
    uint32_t argb = color;
    if (!d3dn_on() || !nv2a_gl_active() || !d3dn_state(dev, &st))
        return 0;
    g_clears++;
    if (st.bpp == 2 && !(color & 0xFFFF0000u)) {   /* a 5:6:5 colour, widened */
        uint32_t r = (color >> 11) & 31, g = (color >> 5) & 63, b = color & 31;
        argb = 0xFF000000u | (((r << 3) | (r >> 2)) << 16) | (((g << 2) | (g >> 4)) << 8)
             | ((b << 3) | (b >> 2));
    }
    st.surf_host = (uint8_t *)xbox_GetMemoryOffset() + st.surf_va;
    nv2a_gl_clear_rect(&st, flags, argb, st.zmax == 65535.0f ? (float)(zs & 0xFFFF) : (float)(zs >> 8),
                       zs & 0xFF, (int)(rh & 0xFFFF), (int)(rh >> 16), (int)(rv & 0xFFFF), (int)(rv >> 16));
    return 1;
}

/* Swap, when it shows a frame: the render target it is called with, shown now (nv2a_present: held
   to its 60 Hz slot, then into the window) */
void __cdecl port_native_present(void *dev)
{
    static NvGlState st;
    if (!d3dn_on())
        return;
    if (++g_flips % 3600 == 0)
        report();
    if (!d3dn_state(dev, &st))
        st.surf_va = st.pitch = 0;
    nv2a_present(st.pitch ? st.surf_va : 0, st.pitch, g_frame_draws);
    g_frame_draws = 0;
}
