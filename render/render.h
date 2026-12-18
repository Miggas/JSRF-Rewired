/**
 * Xbox GPU rasterisation on the host GPU through OpenGL 3.3 core.
 *
 * The pushbuffer executor (the recomp's executor) still does everything up to the
 * triangle: it decodes methods, runs vertex programs and the fixed-function
 * transform on the CPU, and hands this backend screen-space vertices plus the
 * pipeline state. This file turns those into GL draws -- depth, stencil,
 * blending and culling as GL state, the register combiners as one fragment
 * shader that interprets the combiner words the title programmed.
 *
 * Surfaces stay authoritative in guest memory. Each colour surface has a GL
 * framebuffer that is filled from guest memory when its contents changed
 * behind the GPU's back (a CPU write, the software path) and written back to
 * guest memory when the executor moves to another surface or presents. The
 * window, the presentation path and any texture that samples a render target
 * therefore see exactly what they saw with the software rasteriser.
 *
 * RECOMP_RENDERER=sw keeps the software rasteriser; the default is this
 * backend whenever a GL 3.3 context can be created, falling back to software
 * when it cannot.
 */
#ifndef RENDER_RENDER_H
#define RENDER_RENDER_H

#include <stdint.h>
#include <stddef.h>
#include "combiner.h"
#include "vertex_program.h"

typedef struct {
    int      valid;
    uint32_t offset;          /* guest VA of texel (0,0) (already resolved)  */
    uint32_t width, height, pitch, color, palette, levels, filter;
    uint32_t addr_u, addr_v;
    int      cube, normalised;/* normalised: coords in [0,1], else texels    */
    uint32_t bytes;           /* guest bytes the image occupies (all faces)  */
    uint32_t face_stride;
} RdTexture;

typedef struct {
    /* Colour surface: guest VA, its host pointer, pitch, bytes a pixel (2/4),
     * and the size of the GL framebuffer to keep for it. host may be NULL
     * when the address must not be written (the executor refused it). */
    uint32_t surf_va;
    uint8_t *surf_host;
    uint32_t pitch, bpp, width, height;
    int      surf_has_alpha;   /* A8R8G8B8 target: destination alpha stored */
    uint32_t clip_x, clip_y, clip_w, clip_h;
    uint32_t zeta_key;         /* zeta offset, or 0 */
    float    zmax;             /* depth units of the zeta format */

    uint32_t depth_test, depth_func, depth_mask;
    uint32_t stencil_test, stencil_wmask, stencil_func, stencil_ref,
             stencil_mask, stencil_fail, stencil_zfail, stencil_zpass;
    uint32_t blend_enable, blend_sfactor, blend_dfactor, blend_equation,
             blend_color;
    uint32_t color_mask;
    uint32_t cull_enable, cull_face, front_face;
    uint32_t poly_offset;            /* depth bias on, factor, units */
    float    poly_factor, poly_units;
    uint32_t zdirect_off;            /* a vertex behind the eye: GL's depth */
    uint32_t screen_space;           /* v97: D3D's pre-transformed pass-through
                                      * program: positions are final screen
                                      * coordinates, drawn flat, never clipped by w */
    uint32_t alpha_test, alpha_func, alpha_ref;
    float    ws_k;                   /* v187: widescreen x squeeze, 1 (or 0) = none */
    float    ws_c;                   /* v187l: ...about this x (NDC): the drawing area's centre */
    uint32_t ws_2d;                  /* v187: a 2D batch: vertices at the screen's
                                      * left/right edge stay there (fades) */
    uint32_t ws_edge;                /* v191: a full-screen layer: corners at the
                                      * surface edge pushed one pixel past it */
    float    hud[3];                 /* v312k: HUD scale: positions (NDC, before the
                                      * squeeze) scaled by hud[2] about hud[0..1]; 1 = none */

    int          rc_seen;
    Combiner rc;
    uint32_t     clip_plane_mode;
    float        fog_color[4];   /* r g b a */
    RdTexture  tex[4];
    uint32_t     bg_far;         /* v200d: the backdrop, drawn at the far plane; 2 the title's exact z (menu screens, the race's banner) */
    uint32_t     ws_stretch;     /* v209: a menu part drawn across the whole width */
    uint32_t     ws_box;         /* v304: clip narrowed by a window clip smaller than a split view */
    uint32_t     sclip_x, sclip_w;   /* v304: the surface clip before the window clip */
    float        ws_cut;         /* v217c: on a row-filled menu, k: kept off the columns the
                                    sides are filled from (< 0: not drawn at all) */
    uint32_t     sun;            /* v315d: the game's sun: stage 0 shows our sun's picture */
    float        sun_z, sun_w;   /* v315e: ...and its depth: the title's z, and w (the depth
                                    buffer's far band, RECOMP_GL_WDEPTH), it's put at */
} RdState;

/* One vertex as the GL backend's shader reads it. */
typedef struct {
    float pos[4], d0[4], d1[4], t[4][4], fog, pad[3];
} RdVertex;


/* 1 once a context exists and the shaders built; 0 means use software. */
int  render_active(void);

/* v77: vertex processing on the GPU. The executor uploads each distinct
 * vertex's input attributes as they are (k float4s a vertex, in the order of
 * `slots`) and the GL vertex shader runs the fixed-function pipeline or the
 * title's vertex program on them -- the work transform_vertex/ff_transform
 * did on the CPU. */
#define RD_VS_FF      1
#define RD_VS_PROGRAM 2
typedef struct {
    int      mode;                   /* RD_VS_FF or RD_VS_PROGRAM */
    uint32_t present;                /* bit a: the batch supplies v_a */
    /* program (mode 2) */
    const uint32_t (*prog)[4];
    int      nins;
    uint32_t prog_gen;
    int      vsh;                    /* its handle (render_vsh_new), 0 none: found by content */
    /* both: the constants (FF reads c[59], the viewport offset) */
    const float *consts;
    uint32_t const_gen;
    /* The registers changed after generation `since`, as [*lo, *hi); 0 when
     * none did (the port's constants: d3d_constants.c). */
    int (*const_changed)(uint32_t since, uint32_t *lo, uint32_t *hi);
    /* fixed function (mode 1) -- row-major, as the executor keeps them */
    struct RdFF {
        float    composite[16], mv[4][16], inv_mv0[16];
        float    texmat[4][16], texplane[4][4][4];
        int32_t  skin_mode, lighting, texmat_on[4], texgen[4][4];
        float    scene_ambient[3], emission[3], mat_alpha;
        uint32_t color_material, light_enable, specular_on;
        float    l_amb[8][3], l_dif[8][3], l_spc[8][3], l_half[8][3];
        float    l_dir[8][3], l_pos[8][3], l_att[8][3], l_range[8];
    } ff;
    int32_t  fog_enable;
    uint32_t fog_mode;
    float    fog_param[2];
    /* program (mode 2): its arithmetic rounded once per instruction, as on the console, rather than
       after every multiply and add (render.c, gen_vsh). For screens whose models sit a depth
       step or two apart: the menus (port: d3d_draw.c). 0 for the usual program. */
    int32_t  exact;
} RdVsState;

/* 1 when the GPU vertex path can run (shader built, limits enough). */
int    render_gpu_vs_ok(void);
/* v78: build (once) the shader for this packed vertex program; 0 = it
 * cannot run on the GPU, keep it on the CPU. */
int    render_prepare_vsh(const uint32_t (*prog)[4], int n, int exact);
/* Draw n_idx indices over the vertices render_map_native placed, whose k
 * inputs are attributes slots[0..k-1]. One draw_raw for each map. */
void   render_draw_raw(const RdState *st, const RdVsState *vs,
                        const uint8_t *slots, uint32_t k,
                        const uint32_t *idx, uint32_t n_idx);
/* v147: the batch's vertices as the title stored them, for the GPU vertex
 * path: each of k inputs (attribute loc, NV097 type 0 D3DCOLOR / 2 float /
 * 4 unsigned byte / 5 short, size components) at byte rel within stream
 * `stream`; ns streams of len[] bytes from src[], stride[] apart. Copied
 * into the vertex ring as they are, GL converting them; vertex 0 of the
 * streams is index 0 of the draw. Then one draw_raw.
 * 0 when it cannot (no persistent ring, too big). */
/* v149: type RD_NAT_CONST is an input with one value for the whole
 * batch, cval[i], instead of an array */
#define RD_NAT_CONST 0xFF
typedef struct { uint8_t loc, type, size, stream; uint32_t rel; } RdNatAttr;
int    render_map_native(uint32_t k, const RdNatAttr *a, const float (*cval)[4],
                          uint32_t ns, const uint8_t *const *src, const uint32_t *len,
                          const uint32_t *stride);

/* One clear as the executor is about to do it: CLEAR_SURFACE's param, the
 * colour widened to A8R8G8B8, depth (in depth units) and stencil, and the
 * clear rectangle (inclusive surface pixels) when rect is set. */
typedef struct {
    uint32_t param, argb, stencil, rect;
    float    z;
    int      x0, x1, y0, y1;
} RdClearOp;

/* CLEAR_SURFACE param bits (Z 0x01, stencil 0x02, colour 0xF0). colour is
 * the clear value already widened to A8R8G8B8; zclear in depth units. */
void render_clear(const RdState *st, uint32_t param, uint32_t argb,
                   float zclear, uint32_t sclear);
/* The same, limited to the clear rectangle x0..x1, y0..y1 (inclusive,
 * surface pixels, y down) as SET_CLEAR_RECT_HORIZONTAL/VERTICAL give it. */
void render_clear_rect(const RdState *st, uint32_t param, uint32_t argb,
                        float zclear, uint32_t sclear,
                        int x0, int x1, int y0, int y1);

/* A flip of surf_va: starts its read-back without waiting and returns the
 * guest address of the frame that is now in guest memory to show (the one
 * the previous flip started), surf_va itself when it was already current, or
 * 0 when there is nothing new to show yet. */
uint32_t render_present(uint32_t surf_va);

/* Frame boundary: per-frame texture validation restarts. */
void render_end_frame(void);
/* Step 6.3: a vertex program, packed (vertex_program.h), handed over once when Direct3D creates it:
 * its handle (> 0; 0 when out of room), translated when first drawn. Freed when the shader is. */
int  render_vsh_new(const uint32_t (*prog)[4], int n);
void render_vsh_free(int h);
const uint32_t (*render_vsh_words(int h, int *n))[4];
int  render_prepare_vsh_handle(int h, int exact);
void render_cpu_access(uint32_t va, uint32_t bytes);   /* a lock: drawn pixels there read back */
void render_idle(uint32_t draws);   /* v241: shaders built ahead on light frames */

/* v310: a bigger stand-in for a DXT texture, by its contents: when a texture
 * whose bytes are `guest` (n of them, level 0 only) is uploaded, `data` (a
 * DXT image w x h in the same format, size bytes) goes to the GPU instead.
 * The game only ever sees its own texture; texture coordinates are 0..1, so
 * the bigger one just shows more detail. DXT3 only; copied, with mips down
 * to the guest's size (the guest's own chain below that); the oldest of a
 * few goes. */
void render_tex_standin(const void *guest, size_t n, int w, int h, const void *data, size_t size);
/* v310e: the same for a texture uploaded decoded (any format but DXT):
 * when its texels, decoded to A8R8G8B8 row 0 first, are `small` (sw x sh),
 * `big` (w x h, the same layout) goes to the GPU instead; when `small` is
 * found inside a bigger texture, that texture goes up as many times bigger
 * with `big` over it (v310h). Copied. */
void render_tex_standin_rgba(const void *small, int sw, int sh, const void *big, int w, int h);
/* v310i: the same, the stand-in uncompressed (w x h B8G8R8A8, mips made
 * from it); and DXT3 (w x h) decoded to B8G8R8A8. */
void render_tex_standin_bgra(const void *guest, size_t n, int w, int h, const void *bgra);
void render_dxt3_decode(const void *src, int w, int h, void *bgra);
/* src (w x h, DXT3) made k times smaller (k x k boxes averaged) into dst. */
void render_dxt3_shrink(const void *src, int w, int h, int k, void *dst);

/* Provided by the host (the port: d3d_texels.c): decode texture `t` face `face` to
 * width*height A8R8G8B8 texels, row 0 first. Returns 0 on failure. */
int host_texture_decode(const RdTexture *t, uint32_t face, uint32_t *out);

#endif
