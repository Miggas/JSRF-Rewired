/* port/host/d3d_state.c -- a draw's state from Direct3D (Xbox): the render target and depth buffer
   with their clip and scissors, the raster state, the fog colour, the four texture stages, and the
   register combiners (a pixel shader's, or the fixed-function texture stages built into combiner
   stages), as the renderer's RdState. Read from the library's render and texture state arrays
   and its device. Each value was checked against the decoded GPU commands at 200,000 draws
   (p45-p51) before the native path used it. */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "d3d_native.h"
#include "../include/port_screen.h"
#include "../render/swizzle.h"

/* ---- the state of a draw, from Direct3D ---- */

static int surface_bpp(uint32_t fmt)
{
    switch (fmt) {
    case 0x06: case 0x07: case 0x12: case 0x1E: return 4;    /* (LIN_)A8R8G8B8, (LIN_)X8R8G8B8 */
    case 0x05: case 0x03: case 0x11: case 0x1C: return 2;    /* (LIN_)R5G6B5, (LIN_)X1R5G5B5 */
    default: return 0;
    }
}

uint32_t d3dn_gpu_va(uint32_t data)
{
    /* the Xbox's RAM is the window at 0x80000000; a surface's Data is its offset in it */
    return data < 0x04000000u ? 0x80000000u + data : data;
}

static void surface_size(const Surface *s, uint32_t *w, uint32_t *h)
{
    if (s->size) {
        *w = (s->size & 0xFFF) + 1;
        *h = ((s->size >> 12) & 0xFFF) + 1;
    } else {
        *w = 1u << ((s->format >> 20) & 0xF);
        *h = 1u << ((s->format >> 24) & 0xF);
    }
}

static uint32_t round_f(float x) { return (uint32_t)(int)(x + 0.5f); }

/* Texture stage states (Xbox numbering) */
enum { TS_ADDRESSU, TS_ADDRESSV, TS_ADDRESSW, TS_MAGFILTER, TS_MINFILTER, TS_MIPFILTER, TS_MIPMAPLODBIAS,
       TS_MAXMIPLEVEL, TS_MAXANISOTROPY, TS_COLORKEYOP, TS_COLORSIGN, TS_ALPHAKILL, TS_COLOROP,
       TS_TEXCOORDINDEX = 28 };

static uint32_t texel_bytes(uint32_t fmt)
{
    switch (fmt) {
    case 0x00: case 0x01: case 0x0B: case 0x13: case 0x19: case 0x1F: return 1;
    case 0x02: case 0x03: case 0x04: case 0x05: case 0x10: case 0x11: case 0x1C: case 0x1D: return 2;
    default: return 4;
    }
}

static int size_from_format(uint32_t fmt)
{
    return d3d8_format_is_swizzled(fmt) || d3d8_format_dxt_block_bytes(fmt);
}

/* One stage's texture, as SetTexture and the library's lazy texture state set the registers: the
   texture's own Data, Format (and a linear one's pitch and size), the address modes and the filter
   from the stage states, enabled when the stage has a texture */
static void build_texture(const PortD3DView *v, int stage, RdTexture *g)
{
    static const uint32_t min_filter[2][3] = {
        { 0x00010000, 0x00030000, 0x00050000 }, { 0x00020000, 0x00040000, 0x00060000 } };
    const Surface *t = (const Surface *)v->texture[stage];
    const Surface *pal = (const Surface *)v->palette[stage];
    const uint32_t *ts = D3D__TextureState[stage];
    uint32_t address, minf, magf, kernel = 0x2000, color_sign, block, lv, levels;
    int lod;

    memset(g, 0, sizeof *g);
    if (!t)
        return;
    g->offset = d3dn_gpu_va(t->data);
    g->color = (t->format >> 8) & 0xFF;
    g->cube = (t->format >> 2) & 1;
    g->levels = (t->format >> 16) & 0xF;
    g->normalised = size_from_format(g->color);
    if (g->normalised) {
        g->width = 1u << ((t->format >> 20) & 0xF);
        g->height = 1u << ((t->format >> 24) & 0xF);
    } else if (t->size) {
        g->width = (t->size & 0xFFF) + 1;
        g->height = ((t->size >> 12) & 0xFFF) + 1;
        g->pitch = ((t->size >> 24) + 1) * 64;
    }
    g->palette = pal ? d3dn_gpu_va(pal->data & ~0x3Fu) : 0;

    address = ts[TS_ADDRESSU] | (ts[TS_ADDRESSV] << 8) | (ts[TS_ADDRESSW] << 16)
            | D3D__RenderState[88 + (ts[TS_TEXCOORDINDEX] & 0xFFFF)];
    g->addr_u = address & 0xF;
    g->addr_v = (address >> 8) & 0xF;

    minf = ts[TS_MINFILTER];
    magf = ts[TS_MAGFILTER];
    if (minf >= 3 || magf >= 3) {              /* anisotropic, or the convolution filters */
        if (minf > 3 || magf > 3) {
            if (minf == 5 || magf == 5) kernel = 0x4000;
            kernel |= 0x00070000;
            minf = 2;
            magf = 4;
        } else if (ts[TS_MAXANISOTROPY] == 0) {
            minf = magf = 1;
        } else
            minf = magf = 2;
    }
    /* the library's Round: + 0.5, then the fraction dropped (towards zero) */
    lod = (int)(256.0f * (F(ts[TS_MIPMAPLODBIAS]) + v->lod_bias) + 0.5f);
    if (lod < -0x1000) lod = -0x1000;
    if (lod > 0xfff) lod = 0xfff;
    color_sign = ts[TS_COLOROP] >= 25 ? 0xc0000000u : ts[TS_COLORSIGN];
    {
        uint32_t mi = minf - 1 >= 2 ? 2 : minf, mp = ts[TS_MIPFILTER] >= 3 ? 0 : ts[TS_MIPFILTER];
        g->filter = ((uint32_t)lod & 0x1fff) | kernel | min_filter[mi - 1][mp] | (magf << 24) | color_sign;
    }

    /* the executor's bytes and face spacing (tex_bytes, tex_face_stride) */
    block = d3d8_format_dxt_block_bytes(g->color);
    levels = g->levels ? g->levels : 1;
    if (!g->normalised)
        g->face_stride = (g->pitch * g->height + 127u) & ~127u;
    else {
        uint32_t total = 0;
        for (lv = 0; lv < levels; lv++) {
            uint32_t lw = (g->width >> lv) ? (g->width >> lv) : 1, lh = (g->height >> lv) ? (g->height >> lv) : 1;
            total += block ? ((lw + 3) / 4) * ((lh + 3) / 4) * block : lw * lh * texel_bytes(g->color);
        }
        g->face_stride = (total + 127u) & ~127u;
    }
    if (g->cube)
        g->bytes = g->face_stride * 6;
    else if (block)
        g->bytes = ((g->width + 3) / 4) * ((g->height + 3) / 4) * block;
    else if (g->normalised)
        g->bytes = g->width * g->height * texel_bytes(g->color);
    else
        g->bytes = g->pitch * g->height;
    if (!g->cube)
        g->face_stride = 0;
    g->valid = g->offset && g->width && g->height && (g->normalised || g->pitch);
}

/* ---- the fixed-function texture stages as register combiners (no pixel shader) ----
   Each enabled stage is a combiner stage, colour and alpha alike: A*B + C*D into the result
   register (R0, or the temp register R1 with RESULTARG TEMP). An input word is source (bits 0-3),
   alpha (bit 4) and mapping (bits 5-7: 1 = unsigned invert, 2 = expand normal); A is the top byte
   of the input word, D the bottom. Sources: 1 the texture factor, 4 diffuse, 5 specular, 8+i
   texture i, 0xC the previous stage's result (R0), 0xD the temp register. */
enum { TS_COLORARG0 = 13, TS_COLORARG1, TS_COLORARG2, TS_ALPHAOP, TS_ALPHAARG0, TS_ALPHAARG1,
       TS_ALPHAARG2, TS_RESULTARG };
enum { RS_POINTSPRITEENABLE = 108, RS_TEXTUREFACTOR = 129 };
enum { IN_A = 24, IN_B = 16, IN_C = 8, IN_D = 0 };
#define M_INVERT 0x20      /* unsigned invert: 1 - x */
#define M_EXPAND 0x40      /* expand normal: 2x - 1 */
#define M_ALPHA  0x10

typedef struct { int stage, first, alpha, missing; uint32_t needs_specular; const PortD3DView *view; } FfCtx;

/* one input: a D3DTA argument (with its COMPLEMENT 0x10 and ALPHAREPLICATE 0x20 bits), or a
   constant one (arg -1: 1, arg -2: -1); inv / rep / expand as the operation asks */
static uint32_t ff_in(FfCtx *c, int slot, int arg, int inv, int rep, int expand)
{
    uint32_t v;
    if (arg < 0)
        v = arg == -1 ? M_INVERT : M_EXPAND;    /* 1 - 0, and 2*0 - 1 */
    else {
        switch (arg & 0xF) {
        case 2: {                             /* TEXTURE */
            const void *t = c->view->texture[c->stage];
            if (!t) { c->missing = 1; v = 0; } else v = 8 + (uint32_t)c->stage;
            break;
        }
        case 3: v = 0x1; break;                /* TFACTOR */
        case 4: v = 0x5; c->needs_specular = 1; break;   /* SPECULAR */
        case 5: v = 0xD; break;                /* TEMP */
        case 1: if (!c->first) { v = 0xC; break; }       /* CURRENT; on the first stage, diffuse */
        /* fall through */
        default: v = 0x4; break;               /* DIFFUSE */
        }
        if (rep || c->alpha || (arg & 0x20)) v |= M_ALPHA;
        if ((inv != 0) != ((arg & 0x10) != 0)) v |= M_INVERT;
        if (expand) v |= M_EXPAND;
    }
    return v << slot;
}

/* one half (colour or alpha) of a stage: the input word, and the output word (*ocw, which comes
   in holding the result register); 0 when the op leaves the half off */
static uint32_t ff_half(FfCtx *c, uint32_t op, int a0, int a1, int a2, uint32_t *ocw, int *dot)
{
    switch (op) {
    case 1:                                    /* DISABLE (an alpha op, the colour one on) */
        *ocw = 0;
        return 0;
    case 2: return ff_in(c, IN_A, a1, 0, 0, 0) | ff_in(c, IN_B, -1, 0, 0, 0);            /* SELECTARG1 */
    case 3: return ff_in(c, IN_C, -1, 0, 0, 0) | ff_in(c, IN_D, a2, 0, 0, 0);            /* SELECTARG2 */
    case 6: *ocw |= 0x20000;                   /* MODULATE4X */
        return ff_in(c, IN_A, a1, 0, 0, 0) | ff_in(c, IN_B, a2, 0, 0, 0);
    case 5: *ocw |= 0x10000;                   /* MODULATE2X */
    /* fall through */
    case 4: return ff_in(c, IN_A, a1, 0, 0, 0) | ff_in(c, IN_B, a2, 0, 0, 0);            /* MODULATE */
    case 9: *ocw |= 0x18000;                   /* ADDSIGNED2X (then ADDSIGNED's bias too) */
    /* fall through */
    case 8: *ocw |= 0x8000;                    /* ADDSIGNED */
    /* fall through */
    case 7: return ff_in(c, IN_A, a1, 0, 0, 0) | ff_in(c, IN_B, -1, 0, 0, 0)            /* ADD */
                 | ff_in(c, IN_C, -1, 0, 0, 0) | ff_in(c, IN_D, a2, 0, 0, 0);
    case 10: return ff_in(c, IN_A, a1, 0, 0, 0) | ff_in(c, IN_B, -1, 0, 0, 0)           /* SUBTRACT */
                  | ff_in(c, IN_C, -2, 0, 0, 0) | ff_in(c, IN_D, a2, 0, 0, 0);
    case 11: return ff_in(c, IN_A, a1, 0, 0, 0) | ff_in(c, IN_B, -1, 0, 0, 0)           /* ADDSMOOTH */
                  | ff_in(c, IN_C, a1, 1, 0, 0) | ff_in(c, IN_D, a2, 0, 0, 0);
    case 12: case 13: case 14: case 15: {      /* BLEND{DIFFUSE,CURRENT,TEXTURE,FACTOR}ALPHA */
        int w = (int)(op - 12);                /* DIFFUSE 0, CURRENT 1, TEXTURE 2, TFACTOR 3 */
        return ff_in(c, IN_A, a1, 0, 0, 0) | ff_in(c, IN_B, w, 0, 1, 0)
             | ff_in(c, IN_C, w, 1, 1, 0) | ff_in(c, IN_D, a2, 0, 0, 0);
    }
    case 16: return ff_in(c, IN_A, a1, 0, 0, 0) | ff_in(c, IN_B, -1, 0, 0, 0)           /* BLENDTEXTUREALPHAPM */
                  | ff_in(c, IN_C, 2, 1, 1, 0) | ff_in(c, IN_D, a2, 0, 0, 0);
    case 17:                                   /* PREMODULATE */
        return c->first ? ff_in(c, IN_A, a1, 0, 0, 0) | ff_in(c, IN_B, 2, 0, 0, 0)
                        : ff_in(c, IN_A, a1, 0, 0, 0) | ff_in(c, IN_B, -1, 0, 0, 0);
    case 18: case 20:                          /* MODULATE(INV)ALPHA_ADDCOLOR */
        return ff_in(c, IN_A, a1, 0, 0, 0) | ff_in(c, IN_B, -1, 0, 0, 0)
             | ff_in(c, IN_C, a1, op == 20, 1, 0) | ff_in(c, IN_D, a2, 0, 0, 0);
    case 19: case 21:                          /* MODULATE(INV)COLOR_ADDALPHA */
        return ff_in(c, IN_A, a1, op == 21, 0, 0) | ff_in(c, IN_B, a2, 0, 0, 0)
             | ff_in(c, IN_C, a1, 0, 1, 0) | ff_in(c, IN_D, -1, 0, 0, 0);
    case 25: case 26:                          /* BUMPENVMAP(LUMINANCE): the stage passes current on */
        return ff_in(c, IN_A, 1, 0, 0, 0) | ff_in(c, IN_B, -1, 0, 0, 0);
    case 22:                                   /* DOTPRODUCT3: into all four channels, no alpha half */
        *ocw = (*ocw >> 4) | 0x00082000;
        *dot = 1;
        return ff_in(c, IN_A, a1, 0, 0, 1) | ff_in(c, IN_B, a2, 0, 0, 1);
    case 23: return ff_in(c, IN_A, a0, 0, 0, 0) | ff_in(c, IN_B, -1, 0, 0, 0)           /* MULTIPLYADD */
                  | ff_in(c, IN_C, a1, 0, 0, 0) | ff_in(c, IN_D, a2, 0, 0, 0);
    case 24: return ff_in(c, IN_A, a0, 0, 0, 0) | ff_in(c, IN_B, a1, 0, 0, 0)           /* LERP */
                  | ff_in(c, IN_C, a0, 1, 0, 0) | ff_in(c, IN_D, a2, 0, 0, 0);
    default: return 0;
    }
}

static void build_ff_combiners(const PortD3DView *v, Combiner *rc)
{
    const uint32_t *rs = D3D__RenderState;
    int start = rs[RS_POINTSPRITEENABLE] ? 3 : 0, stage, used = 0;
    FfCtx c;
    uint32_t i;

    memset(&c, 0, sizeof c);
    c.view = v;
    for (stage = start; stage < 4; stage++) {
        const uint32_t *ts = D3D__TextureState[stage];
        uint32_t res = ts[TS_RESULTARG] == 5 ? 0x0d00u : 0x0c00u;
        int k = used, dot = 0, half;
        c.stage = stage;
        c.first = stage == start;
        if (ts[TS_COLOROP] == 1) {
            if (c.first) {                     /* nothing enabled: diffuse through one stage */
                rc->color_icw[k] = (0x4u << 24) | (M_INVERT << 16);
                rc->alpha_icw[k] = rc->color_icw[k] | (M_ALPHA << 24);
                rc->color_ocw[k] = rc->alpha_ocw[k] = res;
                used++;
            }
            break;
        }
        for (half = 0; half < 2 && !dot; half++) {
            uint32_t op = half ? ts[TS_ALPHAOP] : ts[TS_COLOROP], ocw = res, icw;
            int base = half ? TS_ALPHAARG0 : TS_COLORARG0;
            c.alpha = half;
            c.missing = 0;
            if (half && op == 1 && c.first) {  /* first stage, alpha off: diffuse alpha */
                icw = (0x4u << 24) | (M_INVERT << 16) | (M_ALPHA << 24);
            } else {
                icw = ff_half(&c, op, (int)ts[base], (int)ts[base + 1], (int)ts[base + 2], &ocw, &dot);
                if (c.missing)                 /* an argument names an empty texture: current */
                    icw = ((c.first ? 0x4u : 0xCu) << 24) | (M_INVERT << 16) | (half ? M_ALPHA << 24 : 0);
            }
            if (half) { rc->alpha_icw[k] = icw; rc->alpha_ocw[k] = ocw; }
            else { rc->color_icw[k] = icw; rc->color_ocw[k] = ocw; }
        }
        used++;
    }
    rc->control = (uint32_t)used;
    for (i = 0; i < 8; i++)
        rc->factor0[i] = rc->factor1[i] = rs[RS_TEXTUREFACTOR];
}

/* The stage's map passes (CStage::DrawListDefault: static, transparent, sorted, own-matrix) say
   when they run. In them an additive layer (destination factor ONE: glows, the Skyscraper
   District's light pillars) does not write depth: the pillars wrote it, so the chain-link floor
   drawn after them went missing wherever a pillar was in front (the game's own bug, on the Xbox
   too). Only the map's: the graffiti souls and secret tapes draw additively outside the passes
   and need their depth. (ZERO, ONE leaves the colour alone: a depth-only pass, kept.) The recomp's
   v237/v239; RECOMP_GL_ADDITIVE_DEPTH=1 keeps the game's writes. */
static int g_map_pass;

void __cdecl port_native_map_pass(int on)
{
    g_map_pass = on;
}

static int additive_depth_kept(void)
{
    static int keep = -1;
    if (keep < 0) {
        const char *e = getenv("RECOMP_GL_ADDITIVE_DEPTH");
        keep = e && e[0] == '1';
    }
    return keep;
}

/* ---- what the drawing path reads of the device: the port's own (step 5.2: src/D3D, port_d3d_view),
   since p195. The library's is still read, and checked against it at every call, except for the
   swap's copy: the library draws that inside Swap, with its own render target (the shown buffer,
   no depth) and the back buffer as texture 0, and keeps that state until the port's Swap (5.5) ---- */
static void view_library(void *dev, PortD3DView *v)
{
    int i;
    memset(v, 0, sizeof *v);
    for (i = 0; i < 4; i++) {
        v->texture[i] = ((void **)((uint8_t *)dev + DEV_TEXTURES))[i];
        v->palette[i] = ((void **)((uint8_t *)dev + DEV_PALETTES))[i];
    }
    v->target = DEV_PTR(dev, DEV_RENDERTARGET);
    v->depth = DEV_PTR(dev, DEV_ZBUFFER);
    v->back = DEV_PTR(dev, DEV_FRAMEBUFFER0);
    {
        const Surface *fb1 = (const Surface *)DEV_PTR(dev, DEV_FRAMEBUFFER1);
        if (fb1) surface_size(fb1, &v->front_width, &v->front_height);
    }
    v->antialias_x = DEV_F32(dev, DEV_AASCALEX);
    v->antialias_y = DEV_F32(dev, DEV_AASCALEY);
    v->supersample_x = DEV_F32(dev, DEV_SSSCALEX);
    v->supersample_y = DEV_F32(dev, DEV_SSSCALEY);
    v->lod_bias = DEV_F32(dev, DEV_SSLODBIAS);
    v->scissor_count = DEV_U32(dev, DEV_SCISSORCOUNT);
    v->scissor_exclusive = DEV_U32(dev, DEV_SCISSOREXCL);
    memcpy(v->scissor, (uint8_t *)dev + DEV_SCISSORRECTS, sizeof v->scissor);
    v->pixel_shader = DEV_PTR(dev, DEV_PIXELSHADER);
    v->shader_spec_fog = DEV_U32(dev, DEV_SHADERSPECFOG);
}

static uint32_t g_vc_seen, g_vc_differ, g_vc_next = 1000;
static const char *g_vc_why;

/* each value's first difference is logged (up to 40 lines), with the kind of call and its number */
static int vc_first(const char *what, int n)
{
    static const char *seen[48];
    static int seen_n[48], count;
    int i;
    for (i = 0; i < count; i++)
        if (seen[i] == what && seen_n[i] == n) return 0;
    if (count >= 40) return 0;
    seen[count] = what;
    seen_n[count++] = n;
    return 1;
}

static int vc_word(const char *what, int n, uint32_t lib, uint32_t own)
{
    if (lib == own) return 1;
    if (vc_first(what, n))
        port_log("d3d check: device: %s[%d]: library 0x%x, port 0x%x (%s, call %u)\n", what, n, lib, own, g_vc_why, g_vc_seen + 1);
    return 0;
}

static int vc_float(const char *what, float lib, float own)
{
    if (fabsf(lib - own) <= 1e-5f * (fabsf(lib) > 1.0f ? fabsf(lib) : 1.0f)) return 1;
    if (vc_first(what, 0))
        port_log("d3d check: device: %s: library %g, port %g (%s, call %u)\n", what, (double)lib, (double)own, g_vc_why, g_vc_seen + 1);
    return 0;
}

static void view_check(const PortD3DView *lib, const char *why)
{
    PortD3DView own;
    int ok = 1, i, j;
    port_d3d_view(&own);
    if (!own.ready)   /* the device being made: the library clears before the port has its buffers */
        return;
    g_vc_why = why;
    for (i = 0; i < 4; i++) {
        ok &= vc_word("texture", i, (uint32_t)(uintptr_t)lib->texture[i], (uint32_t)(uintptr_t)own.texture[i]);
        ok &= vc_word("palette", i, (uint32_t)(uintptr_t)lib->palette[i], (uint32_t)(uintptr_t)own.palette[i]);
    }
    ok &= vc_word("render target", 0, (uint32_t)(uintptr_t)lib->target, (uint32_t)(uintptr_t)own.target);
    ok &= vc_word("depth buffer", 0, (uint32_t)(uintptr_t)lib->depth, (uint32_t)(uintptr_t)own.depth);
    ok &= vc_word("back buffer", 0, (uint32_t)(uintptr_t)lib->back, (uint32_t)(uintptr_t)own.back);
    ok &= vc_word("shown width", 0, lib->front_width, own.front_width);
    ok &= vc_word("shown height", 0, lib->front_height, own.front_height);
    ok &= vc_float("anti-alias x", lib->antialias_x, own.antialias_x);
    ok &= vc_float("anti-alias y", lib->antialias_y, own.antialias_y);
    ok &= vc_float("supersample x", lib->supersample_x, own.supersample_x);
    ok &= vc_float("supersample y", lib->supersample_y, own.supersample_y);
    ok &= vc_float("mip bias", lib->lod_bias, own.lod_bias);
    ok &= vc_word("pixel shader set", 0, lib->pixel_shader != NULL, own.pixel_shader != NULL);
    ok &= vc_word("pixel shader specular/fog", 0, lib->pixel_shader && lib->shader_spec_fog != 0,
                  own.pixel_shader && own.shader_spec_fog != 0);
    ok &= vc_word("scissors", 0, lib->scissor_count, own.scissor_count);
    ok &= vc_word("scissors outside", 0, lib->scissor_exclusive, own.scissor_exclusive);
    for (i = 0; i < (int)lib->scissor_count && i < 8; i++)
        for (j = 0; j < 4; j++) ok &= vc_word("scissor", i * 4 + j, (uint32_t)lib->scissor[i][j], (uint32_t)own.scissor[i][j]);
    g_vc_seen++;
    if (!ok) g_vc_differ++;
    if (g_vc_seen == g_vc_next) {
        port_log("d3d check: device: %u calls compared (draws, clears, swaps), %u differ\n", g_vc_seen, g_vc_differ);
        g_vc_next = g_vc_next < 1000000 ? g_vc_next * 10 : g_vc_next + 1000000;
    }
}

int d3dn_state(void *dev, RdState *st, const char *why)
{
    const uint32_t *rs = D3D__RenderState;
    PortD3DView view, *v = &view;
    const Surface *rt, *zb;
    uint32_t fmt, bpp, w, h, pitch, i;

    view_library(dev, v);
    if (strcmp(why, "swap copy") != 0) {   /* not the swap's copy: the port's */
        PortD3DView lib = view;
        port_d3d_view(v);
        if (!v->ready)
            *v = lib;
        else
            view_check(&lib, why);
    }
    rt = (const Surface *)v->target;
    zb = (const Surface *)v->depth;

    memset(st, 0, sizeof *st);
    if (!rt)
        return 0;
    fmt = (rt->format >> 8) & 0xFF;
    bpp = surface_bpp(fmt);
    if (!bpp)
        return 0;
    surface_size(rt, &w, &h);
    pitch = rt->size ? ((rt->size >> 24) + 1) * 64 : w * bpp;
    st->surf_va = d3dn_gpu_va(rt->data);
    st->bpp = bpp;
    st->pitch = pitch;
    /* the surface's own width: its pitch can be more (the screen's rows are rounded up to a tiled
       pitch: 864 pixels of 16 bits in 1792 bytes) */
    st->width = w && w * bpp <= pitch ? w : pitch / bpp;
    {
        /* The surface clip, as SetRenderTarget gives it: the back buffer's is the size after the
           anti-aliasing filter times its scale (no bigger than the buffer); multisampling halves
           it, in x (2x) or both (4x) */
        uint32_t cw = w, ch = h, ms;
        if (rt == v->back && v->front_width) {
            ms = rs[RS_MULTISAMPLEMODE];
            cw = round_f(v->antialias_x * (float)v->front_width);
            ch = round_f(v->antialias_y * (float)v->front_height);
            if (cw > w) cw = w;
            if (ch > h) ch = h;
        } else
            ms = rs[RS_MULTISAMPLERENDERTARGETMODE];
        if (ms != 0) {
            cw = (cw + 1) >> 1;
            if (ms == 2)
                ch = (ch + 1) >> 1;
        }
        st->clip_x = 0; st->clip_y = 0; st->clip_w = cw; st->clip_h = ch;
        st->height = ch;
        if (st->width == port_screen_width() && st->height < 480)   /* as the executor keeps the screen */
            st->height = 480;
        st->sclip_x = 0; st->sclip_w = cw ? cw : st->width;
        /* narrowed to the first scissor rectangle (inclusive scissors only), as the executor does
           with window clip 0 (gl_state) */
        if (v->scissor_count && !v->scissor_exclusive) {
            const int32_t *r = v->scissor[0];
            float xs = v->supersample_x, ys = v->supersample_y;
            uint32_t wx0 = round_f(xs * (float)r[0]), wx1 = round_f(xs * (float)r[2]) - 1;
            uint32_t wy0 = round_f(ys * (float)r[1]), wy1 = round_f(ys * (float)r[3]) - 1;
            uint32_t cx1 = cw ? cw - 1 : st->width - 1, cy1 = ch ? ch - 1 : st->height - 1;
            uint32_t x0 = wx0, x1 = wx1 < cx1 ? wx1 : cx1, y0 = wy0, y1 = wy1 < cy1 ? wy1 : cy1;
            if (x1 >= x0 && y1 >= y0 && (x0 != 0 || x1 != cx1 || y0 != 0 || y1 != cy1)) {
                st->clip_x = x0; st->clip_w = x1 - x0 + 1;
                st->clip_y = y0; st->clip_h = y1 - y0 + 1;
                st->ws_box = (float)st->clip_h < 0.45f * (float)st->height;
            }
        }
    }
    st->surf_has_alpha = fmt == 0x06 || fmt == 0x12;
    st->zeta_key = zb ? zb->data : 0;
    {
        uint32_t zf = zb ? (zb->format >> 8) & 0xFF : 0;
        /* D16, F16 and their linear forms: 16-bit depth */
        st->zmax = (zf == 0x2C || zf == 0x2D || zf == 0x30 || zf == 0x31) ? 65535.0f : 16777215.0f;
    }

    st->depth_test = rs[RS_ZENABLE] != 0 && zb != NULL;
    st->depth_func = rs[RS_ZFUNC];
    st->depth_mask = rs[RS_ZWRITEENABLE];
    st->stencil_test = rs[RS_STENCILENABLE] && zb != NULL;
    st->stencil_wmask = rs[RS_STENCILWRITEMASK];
    st->stencil_func = rs[RS_STENCILFUNC];
    st->stencil_ref = rs[RS_STENCILREF];
    st->stencil_mask = rs[RS_STENCILMASK];
    st->stencil_fail = rs[RS_STENCILFAIL];
    st->stencil_zfail = rs[RS_STENCILZFAIL];
    st->stencil_zpass = rs[RS_STENCILPASS];
    st->blend_enable = rs[RS_ALPHABLENDENABLE] && !(rs[RS_SRCBLEND] == 1 && rs[RS_DESTBLEND] == 0);
    st->blend_sfactor = rs[RS_SRCBLEND];
    st->blend_dfactor = rs[RS_DESTBLEND];
    st->blend_equation = rs[RS_BLENDOP];
    st->blend_color = rs[RS_BLENDCOLOR];
    if (g_map_pass && st->blend_enable && st->blend_dfactor == 1 && st->blend_sfactor != 0 && st->depth_mask
            && !additive_depth_kept())
        st->depth_mask = 0;
    st->color_mask = rs[RS_COLORWRITEENABLE];
    st->cull_enable = rs[RS_CULLMODE] != 0;
    st->cull_face = rs[RS_CULLMODE] == rs[RS_FRONTFACE] ? 0x404 : 0x405;
    st->front_face = rs[RS_FRONTFACE];
    st->poly_offset = rs[RS_SOLIDOFFSETENABLE];
    st->poly_factor = F(rs[RS_POLYGONOFFSETZSLOPESCALE]);
    st->poly_units = F(rs[RS_POLYGONOFFSETZOFFSET]);
    st->alpha_test = rs[RS_ALPHATESTENABLE];
    st->alpha_func = rs[RS_ALPHAFUNC];
    st->alpha_ref = rs[RS_ALPHAREF];
    {
        /* the register holds R in bits 0-7 (the library swaps R and B); as the executor reads it */
        uint32_t c = rs[RS_FOGCOLOR], v = (c & 0xFF00FF00u) | ((c >> 16) & 0xFF) | ((c & 0xFF) << 16);
        float f[4];
        combiner_unpack(v, f);
        st->fog_color[0] = f[2]; st->fog_color[1] = f[1];
        st->fog_color[2] = f[0]; st->fog_color[3] = f[3];
    }
    for (i = 0; i < 4; i++)
        build_texture(v, (int)i, &st->tex[i]);
    /* A pixel shader's combiner registers are render states 0-56, pushed as they are; without
       one the library builds them from the texture stages */
    st->rc_seen = 1;
    if (v->pixel_shader != NULL) {
        for (i = 0; i < 8; i++) {
            st->rc.alpha_icw[i] = rs[0 + i];
            st->rc.factor0[i] = rs[10 + i];
            st->rc.factor1[i] = rs[18 + i];
            st->rc.alpha_ocw[i] = rs[26 + i];
            st->rc.color_icw[i] = rs[34 + i];
            st->rc.color_ocw[i] = rs[45 + i];
        }
        st->rc.final_c0 = rs[43];
        st->rc.final_c1 = rs[44];
        st->rc.control = rs[53];
        st->rc.other_input = rs[56];
        st->clip_plane_mode = rs[42];
    } else
        build_ff_combiners(v, &st->rc);
    /* the final combiner is the shader's only when it uses the specular/fog stage; otherwise
       the library sets its own (fog, or diffuse plus specular) */
    if (v->pixel_shader != NULL && v->shader_spec_fog) {
        st->rc.final0 = rs[8];
        st->rc.final1 = rs[9];
    } else {
        if (rs[RS_FOGENABLE])
            st->rc.final0 = 0x130c0300u + (rs[RS_SPECULARENABLE] ? 0x20000u : 0);
        else
            st->rc.final0 = rs[RS_SPECULARENABLE] ? 0xeu : 0xcu;
        st->rc.final1 = 0x1c80u;
    }
    /* a menu screen, or parts that hide each other only by depth (the race's banner): the title's
       exact depth, and the see-through fix leaves them alone (d3d_native.c) */
    st->bg_far = d3dn_menu_screen() || d3dn_title_z() ? 2u : d3dn_backdrop_far() ? 1u : 0u;
    st->ws_cut = port_screen_fill_cut_k();   /* kept off the row fill's columns (host/screen.cpp) */
    port_hud_scale_state(st->hud);           /* a HUD piece's scale about its corner (host/screen.cpp) */
    return 1;
}

