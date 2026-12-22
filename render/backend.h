/* backend.h: the renderer's backend interface (renderer backends plan, step 1).
 *
 * The renderer's own logic -- surfaces kept in step with guest memory, the
 * texture cache, stand-ins, widescreen, present fitting, the GLSL it
 * generates from combiner and vertex-program setups -- is written once and
 * talks to the GPU only through these calls. Two backends: OpenGL
 * (backend_gl.c, the code that was in render.c) and native Vulkan (to come).
 *
 * Values that are Xbox GPU / D3D enums (compare functions, blend factors and
 * equations, stencil ops, cull faces, front faces) are passed as the Xbox GPU
 * gives them -- the same numbers as OpenGL's enums -- and each backend maps
 * them to its own. */
#ifndef RENDER_BACKEND_H
#define RENDER_BACKEND_H

#include <stdint.h>
#include <stddef.h>

/* ── fixed-function state (everything a draw needs that isn't a shader) ── */
typedef struct {
    uint8_t  depth_test, depth_mask;
    uint8_t  stencil_test;
    uint8_t  blend;
    uint8_t  cull;
    uint8_t  poly_offset;            /* the hardware depth bias (not the shader's) */
    uint8_t  cmask;                  /* colour writes: 1 R, 2 G, 4 B, 8 A */
    uint8_t  pad_;
    uint32_t depth_func;
    uint32_t stencil_func, stencil_ref, stencil_mask, stencil_wmask;
    uint32_t stencil_fail, stencil_zfail, stencil_zpass;
    uint32_t blend_src, blend_dst, blend_eq;
    float    blend_color[4];
    float    poly_factor, poly_units;
    uint32_t cull_face, front_face;
} RbFixed;

/* ── vertex layouts (step 6.5) ─────────────────────────────────────────────
 * A layout is the vertex input a pipeline reads: each input's location, type, component count,
 * stream and byte offset within it, and each stream's stride. An input of type RB_VT_CONST has one
 * value for the whole draw, given at the bind (Vulkan: a stream of stride 0). The backend makes a
 * layout at its first use and keeps it; the handle stays valid for the run. */
enum {
    RB_VT_BGRA8,                     /* 4 unsigned bytes, B G R A, normalised (a D3DCOLOR) */
    RB_VT_FLOAT,                     /* size 32-bit floats */
    RB_VT_UNORM8,                    /* size unsigned bytes, normalised */
    RB_VT_SHORT,                     /* size signed 16-bit integers, as they are */
    RB_VT_CONST = 0xFF               /* not an array: the bind's value */
};
typedef struct { uint8_t loc, type, size, stream; uint32_t offset; } RbVertexAttr;
typedef struct {
    uint32_t     nattr, nstream;
    RbVertexAttr a[16];
    uint32_t     stride[16];
} RbLayoutDesc;                      /* unused entries zero: the description is compared whole */
uint32_t rb_layout(const RbLayoutDesc *d);
/* for the draws that follow: the layout, its streams in buffer vbuf at offset[] (one per stream),
 * the indices in ibuf, and the values of its RB_VT_CONST inputs (cval[i] for input i) */
void rb_bind_vertex(uint32_t layout, uint32_t vbuf, const intptr_t *offset, uint32_t ibuf,
                    const float (*cval)[4]);

/* ── pipelines (step 6.5) ─────────────────────────────────────────────────
 * A pipeline is a program with the state a draw fixes when it's made (Vulkan bakes it in):
 * depth, stencil's test and ops and masks, blending's factors and equation, the colour mask,
 * culling, whether the depth bias is on. The rest is set with it at each bind (RbDynamic). The
 * backend makes a pipeline at its first use and keeps it; the handle stays valid for the run. */
typedef struct {
    uint32_t prog;
    uint32_t layout;                 /* rb_layout's handle */
    uint8_t  depth_test, depth_mask, stencil_test, blend, cull, poly_offset, cmask, pad_;
    uint32_t depth_func;
    uint32_t stencil_func, stencil_mask, stencil_wmask;
    uint32_t stencil_fail, stencil_zfail, stencil_zpass;
    uint32_t blend_src, blend_dst, blend_eq;
    uint32_t cull_face, front_face;
} RbPipeDesc;
typedef struct {
    uint32_t stencil_ref;
    float    blend_color[4];
    float    poly_factor, poly_units;
} RbDynamic;
uint32_t rb_pipeline(const RbPipeDesc *d);
void rb_bind_pipeline(uint32_t pipe, const RbDynamic *dyn);

/* ── constant buffers ─────────────────────────────────────────────────── */
/* A shader's constants come in blocks (GLSL: a std140 uniform block named for its slot), each read
 * from a range of a buffer (made with rb_buf_new on the uniform-buffer target): the range bound to
 * a slot is what the draws that follow read, as Direct3D's constant buffers. */
enum {
    RB_CB_VSCONST,      /* the vertex program's 192 constants: block VsConst */
    RB_CB_FFXFORM,      /* fixed function's transforms: block FfXform */
    RB_CB_FFLIGHT,      /* fixed function's materials and lights: block FfLight */
    RB_CB_VSDRAW,       /* the draw's view, depth scale, HUD scale, inputs, fog: block VsDraw */
    RB_CB_PSDRAW,       /* the draw's combiners, alpha test, fog colour, textures: block PsDraw */
    RB_CB_N
};
void rb_cbuf_bind(int slot, uint32_t buf, intptr_t off, intptr_t size);
/* a program's blocks are read from their slots, and its samplers (GLSL: u_s0..3 2D, u_c0..3 cube)
 * from the texture slots below (each program once, after it is built) */
void rb_program_slots(uint32_t prog);

/* ── textures and samplers (step 6.5) ─────────────────────────────────── */
/* A texture has its shape for life: format, size, levels, 2D or cube. Its texels are written a
 * whole level at a time, rows top-down, or copied from a target. Another shape is another
 * texture. How it is read (filters, wrapping, anisotropy) is a sampler's, apart from it. */
enum {
    RB_TF_BGRA8,                     /* 32 bits, B G R A bytes */
    RB_TF_BGRX8,                     /* the same, alpha read as 1 */
    RB_TF_DXT1, RB_TF_DXT3, RB_TF_DXT5
};
typedef struct { uint32_t format, cube, w, h, levels; } RbTexDesc;
uint32_t rb_tex_make(const RbTexDesc *d);      /* 0: it can't be */
void rb_tex_free(uint32_t tex);
/* a level (of a cube's face) written: 0 when the driver refused the format */
int  rb_tex_write(uint32_t tex, int face, int level, uint32_t size, const void *data);
void rb_tex_mips(uint32_t tex);                /* its other levels made from level 0 */
/* the top left of a target's picture, taken at w x h (scaled when that isn't its size), into the
 * texture: as much of it as the texture is big */
void rb_tex_from_target(uint32_t tex, uint32_t target, int w, int h);

enum { RB_FILTER_NEAREST, RB_FILTER_LINEAR };
enum { RB_MIP_NONE, RB_MIP_NEAREST, RB_MIP_LINEAR };
enum { RB_ADDR_WRAP, RB_ADDR_MIRROR, RB_ADDR_CLAMP };
typedef struct {
    uint8_t mag, min, mip;           /* RB_FILTER_*, RB_FILTER_*, RB_MIP_* */
    uint8_t addr_u, addr_v, addr_w;  /* RB_ADDR_* */
    uint8_t aniso;                   /* 1 (off) to 16, no more than RbCaps.aniso */
} RbSamplerDesc;
uint32_t rb_sampler(const RbSamplerDesc *d);   /* a handle, valid for the run */

/* what a texture stage reads: a 2D texture and a cube, a slot each */
enum { RB_TS_2D = 0, RB_TS_CUBE = 4, RB_TS_N = 8 };
void rb_tex_bind(int slot, uint32_t tex, uint32_t sampler);

/* ── programs ──────────────────────────────────────────────────────────── */
/* The renderer's say over the shader text and the program cache: lines to
 * put after each #version (NULL for none), and strings a cached program
 * depends on besides its sources. Asked for at each compile. */
void rb_shader_options(const char *(*defs)(void), int (*salt)(const char **out, int max));
/* a vertex and a fragment shader (GLSL 3.30) linked: a program handle, 0 if
 * it failed (the log says why). The OpenGL backend keeps linked programs
 * on disk (shader_cache). */
uint32_t rb_program_build(const char *vsrc, const char *fsrc);
/* step 2 (vk10): the same, built in the background. A handle at once (0 if
 * this backend can't: build it with rb_program_build then); `like` is a
 * program drawn in its place meanwhile, whose pipelines are made for it
 * too (0: none). rb_program_ready: 1 when it can be drawn with (*id is then
 * the program), 0 not yet, -1 it failed. rb_program_delete takes either. */
uint32_t rb_program_build_async(const char *vsrc, const char *fsrc, uint32_t like);
int  rb_program_ready(uint32_t *id);
/* v312h: a count that grows each time a background build finishes, read
 * from any thread without waiting: while it stays the same, an answer of 0
 * from rb_program_ready stays 0 (0 always: a backend that builds at once) */
uint32_t rb_program_gen(void);
/* v312i: of the pipelines made ahead at start-up (Vulkan: vk_pipes.bin),
 * how many are made so far, and of how many; from any thread (0 and 0: none) */
void rb_pipes_ahead(unsigned *made, unsigned *total);
/* one shader on its own, for programs put together by the caller (AA) */
uint32_t rb_shader_compile(int vertex, const char *src);
/* programs loaded from the cache, built, and the time building took (TM ticks) */
void rb_program_stats(unsigned *hits, unsigned *misses, uint64_t *ticks);
void rb_program_load_ticks(uint64_t *ticks);   /* time spent loading programs from the cache */

/* the program draws use from now on; a program no longer needed */
void rb_use_program(uint32_t p);
void rb_program_delete(uint32_t p);

/* ── targets and passes (step 6.5) ────────────────────────────────────── */
/* A target is a colour image drawn into, a depth buffer one drawn with; each has its shape for
 * life. With samples > 1 the backend resolves a target by itself wherever its picture is read. A
 * pass is the draws and clears between one rb_pass and the next; the calls below that read or
 * write a target's picture stand outside passes: the pass goes on after them as it was. Rows run
 * bottom-up in a target and in the pixels written to and read from it (B G R A bytes). */
typedef struct { uint32_t w, h, alpha, samples; } RbTargetDesc;
typedef struct { uint32_t w, h, samples, float32; float clear; } RbDepthDesc;   /* starts at clear, stencil 0 */
uint32_t rb_target_make(const RbTargetDesc *d);
void     rb_target_free(uint32_t target);
uint32_t rb_depth_make(const RbDepthDesc *d);
void     rb_depth_free(uint32_t depth);

/* the draws and clears that follow go into target, with depth (the viewport: all of it) */
void rb_pass(uint32_t target, uint32_t depth);
void rb_scissor(int x, int y, int w, int h);
/* rect (x, y, w, h) of the pass's target: colour (alpha only when asked), depth, stencil */
typedef struct { uint8_t color, alpha, depth, stencil, sval; float rgba[4]; double z; } RbClear;
void rb_clear(const int rect[4], const RbClear *c);

/* a w x h picture into the target, scaled to its size */
void rb_target_write(uint32_t target, int w, int h, const uint32_t *px);
/* its picture at w x h, waited for */
void rb_target_read(uint32_t target, int w, int h, uint32_t *px);
/* the same without waiting, one at a time: started, then its pixels (waits if they aren't there
 * yet; NULL: they can't be had), then given back */
void rb_read_start(uint32_t target, int w, int h);
const uint32_t *rb_read_map(void);
void rb_read_done(void);
/* v312e: the new boost effect over the target's picture (boost_fx.h): strength 0..1, t in seconds
 * (the speed lines), the clear centre in 0..1 of the picture, from the bottom */
void rb_target_boost(uint32_t target, float strength, float t, float cx, float cy);

/* the vertex buffer writes go to (rb_vbuf_lost when something else changed it) */
void     rb_bind_vbuf(uint32_t b);
void     rb_vbuf_lost(void);
void     rb_vbuf_bound_set(uint32_t b);

/* ── the window ────────────────────────────────────────────────────────── */
/* a target's picture shown in the game window, anti-aliased (RECOMP_GL_AA) and fitted (4:3 or
 * widescreen), with the side fill of wide menus (v217b; 0 = none); 0: the window path can't (yet),
 * the caller shows it another way */
int  rb_window_present(uint32_t target, double rowk);
/* drawn over each shown frame: our menus (flip: rows top-down, DXGI) */
void rb_set_overlay(void (*fn)(int cw, int ch, int flip));
/* Linux: the SDL window the GL context was made with */
/* v101: the GPU-side spacing of shown frames, for the log; 0 = nothing yet */
int  rb_gpu_frame_stats(char *buf, size_t n);
/* v89: the window's pacing since the last call (render_window_stats) */
void rb_window_stats(uint64_t *frames, double *behind_avg, uint64_t *behind_max,
                     uint64_t *behind2, double *iv_max_ms, uint64_t *iv20, uint64_t *iv34);

/* ── vertex data, fences, draws ────────────────────────────────────────── */
void rb_buf_bind(uint32_t target, uint32_t b);
void rb_buf_data(uint32_t target, intptr_t size, const void *data, uint32_t usage);
void rb_buf_sub(uint32_t target, intptr_t off, intptr_t size, const void *data);
void rb_buf_storage(uint32_t target, intptr_t size, const void *data, uint32_t flags);
void *rb_buf_map(uint32_t target, intptr_t off, intptr_t len, uint32_t access);
int rb_buf_unmap(uint32_t target);
void rb_buf_new(int n, uint32_t *ids);
void rb_buf_delete(int n, const uint32_t *ids);
void *rb_fence(uint32_t cond, uint32_t flags);
uint32_t rb_fence_wait(void *f, uint32_t flags, uint64_t timeout_ns);
void rb_fence_delete(void *f);
/* vk17: 1 when the GPU is known to be past f -- cheap, from any thread
 * (0: not known; then rb_fence_wait) */
int rb_fence_signaled(void *f);
void rb_finish(void);
void rb_va_new(int n, uint32_t *ids);
void rb_va_bind(uint32_t va);
void rb_attr_on(uint32_t loc);
void rb_attr_off(uint32_t loc);
void rb_attr_pointer(uint32_t loc, int size, uint32_t type, int norm, int stride, const void *ptr);
void rb_attr_const4fv(uint32_t loc, const float *v);
void rb_attr_const4f(uint32_t loc, float x, float y, float z, float w);
void rb_draw_elements(uint32_t mode, int count, uint32_t type, const void *off, int base);
void rb_draw_arrays(uint32_t mode, int first, int count);

/* ── occlusion queries ── */
void rb_query_new(int n, uint32_t *ids);
void rb_query_begin(uint32_t id);
void rb_query_end(void);
void rb_query_result(uint32_t id, uint32_t *v);

/* ── start-up ─────────────────────────────────────────────────────────── */
typedef struct {
    const char *version, *renderer, *vendor;   /* for the log */
    int max_target;            /* largest render target side */
    int max_samples;           /* MSAA */
    int vs_uniform_comps;      /* vertex-stage uniform components */
    int persistent_buffers;    /* mapped rings possible (GL: ARB_buffer_storage) */
    int dxt;                   /* S3TC textures */
    int aniso;                 /* anisotropic filtering: the most, 0 for none */
    int attrib_binding;        /* vertex formats apart from buffers (GL: VAB + multi_bind) */
    int fp64;                  /* double precision in shaders (GL: ARB_gpu_shader_fp64) */
    int cbuf_align;            /* a constant buffer's offset is a multiple of this */
} RbCaps;
/* The device (GL: an SDL window and a 3.3 core context, its functions
 * loaded). 0 when there is none; the log says why. */
int  rb_init(void);
const RbCaps *rb_caps(void);
/* the state every draw starts from: depth clamp, scissor on, `clip_planes`
 * clip distances (the depth-range cull), tight pixel rows */
void rb_init_state(int clip_planes);
/* from here on the backend's calls run on its thread (GL: when it is on) */
void rb_thread_start(void);
/* the window's events, once a frame */
void rb_pump(void);
/* errors: all dropped; the next one (0 for none) */
void rb_errors_drain(void);
uint32_t rb_error(void);


/* ── our menus over the frame (the quit window, the list menu, notes) ── */
typedef struct { float x, y, u, v, r, g, b, a; } RbOvVert;   /* window pixels, row 0 at the top; u < 0: no texture */
/* the shader and vertex layout, and the font atlas (one channel, may be
 * NULL) as a texture; what was bound is put back. 0 when it can't be. */
int  rb_overlay_init(const unsigned char *atlas, int w, int h);
/* triangles over the frame of cw x ch pixels in the framebuffer bound for
 * drawing, alpha-blended; flip: that framebuffer's row 0 is the top (DXGI);
 * font: the atlas is there. What was bound is put back. */
void rb_overlay_draw(const RbOvVert *v, int n, int cw, int ch, int flip, int font);


/* ── the backend's thread and counters ────────────────────────────────── */
int  rb_threaded(void);            /* calls run on a thread of their own */
void rb_frame_end(void);           /* a frame queued (at most RECOMP_GL_THREAD_LAG) */
void rb_gpu_frame_mark(void);      /* GPU timing: a frame's work starts here */
/* the backend calls made since the last report, per draw, the most made,
 * and the thread's waits: one line for [PERF]; 0 when not counted */
int  rb_call_stats(char *buf, size_t n, uint64_t draws, uint64_t layouts_new);
/* the on-disk shader cache: on, and the file for a pair of sources */
int  rb_shader_cache_on(void);
void rb_shader_cache_path(char *b, size_t n, const char *vsrc, const char *fsrc);

#endif
