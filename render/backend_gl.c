/* backend_gl.c: the OpenGL backend (backend.h, rbgl_ops): every OpenGL call the
 * renderer (render.c) needs, made here -- through the GL thread when that
 * is on (gl_thread*.h, generated from this file by JSRF-Recomp's gen_glthread.py). */
#include "render.h"
/* this backend's rb_* are rbgl_* (step 2: the renderer reaches them through
 * backend.c, rbgl_ops below; calls in here go straight to them) */
#define RB_BACKEND_PREFIX(n) rbgl_##n
#include "backend_names.h"
#include "backend.h"
#include "backend_ops.h"

#define SDL_MAIN_HANDLED
#include <SDL.h>
#include <glad/gl.h>
#include "gl_thread_rt.h"   /* v172: the GL thread (and the GL call counts of v169) */
#include "gl_thread.h"      /* generated: tools/gen_glthread.py */
#include "gl_thread_rt2.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <math.h>
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#define COBJMACROS
#include <d3d11.h>
#include <dxgi1_5.h>
#else
#include <sys/stat.h>
#endif
#include "timing.h"             /* TM_NOW */
#if !defined(_WIN32)
int _stricmp(const char *a, const char *b);   /* platform/win32_compat.c (v311g-rb1b) */
#endif

/* the texture unit for binding a texture to work on it (uploads, parameters),
 * so the draw stages' bindings stay as they are */
#define RD_SCRATCH_UNIT 15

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
static RbFixed s_rbf;                /* what GL has now */
static int s_rbf_valid;

static void rb_fixed_lost(void) { s_rbf_valid = 0; }

static GLuint s_gl_prog;              /* the program in use (rb_bind_pipeline) */

#define RBF_CH(a, b) (all || memcmp(&f->a, &s_rbf.a, sizeof f->a) || (b))
static void rb_fixed(const RbFixed *f)
{
    int all = !s_rbf_valid;
    if (all || f->depth_test != s_rbf.depth_test || f->depth_func != s_rbf.depth_func
            || f->depth_mask != s_rbf.depth_mask) {
        if (f->depth_test) {
            glEnable(GL_DEPTH_TEST);
            glDepthFunc(f->depth_func);
        } else {
            glDisable(GL_DEPTH_TEST);
        }
        glDepthMask(f->depth_mask ? GL_TRUE : GL_FALSE);
    }
    if (all || f->stencil_test != s_rbf.stencil_test || f->stencil_func != s_rbf.stencil_func
            || f->stencil_ref != s_rbf.stencil_ref || f->stencil_mask != s_rbf.stencil_mask
            || f->stencil_fail != s_rbf.stencil_fail || f->stencil_zfail != s_rbf.stencil_zfail
            || f->stencil_zpass != s_rbf.stencil_zpass || f->stencil_wmask != s_rbf.stencil_wmask) {
        if (f->stencil_test) {
            glEnable(GL_STENCIL_TEST);
            glStencilFunc(f->stencil_func, (GLint)f->stencil_ref, f->stencil_mask);
            glStencilOp(f->stencil_fail, f->stencil_zfail, f->stencil_zpass);
        } else {
            glDisable(GL_STENCIL_TEST);
        }
        glStencilMask(f->stencil_wmask);
    }
    if (all || f->blend != s_rbf.blend || f->blend_src != s_rbf.blend_src
            || f->blend_dst != s_rbf.blend_dst || f->blend_eq != s_rbf.blend_eq
            || memcmp(f->blend_color, s_rbf.blend_color, sizeof f->blend_color)) {
        if (f->blend) {
            glEnable(GL_BLEND);
            glBlendFunc(f->blend_src, f->blend_dst);
            glBlendEquation(f->blend_eq);
            glBlendColor(f->blend_color[0], f->blend_color[1], f->blend_color[2], f->blend_color[3]);
        } else {
            glDisable(GL_BLEND);
        }
    }
    if (all || f->cmask != s_rbf.cmask)
        glColorMask((f->cmask & 1) != 0, (f->cmask & 2) != 0, (f->cmask & 4) != 0, (f->cmask & 8) != 0);
    if (all || f->poly_offset != s_rbf.poly_offset || f->poly_factor != s_rbf.poly_factor
            || f->poly_units != s_rbf.poly_units) {
        if (f->poly_offset) {
            glEnable(GL_POLYGON_OFFSET_FILL);
            glPolygonOffset(f->poly_factor, f->poly_units);
        } else {
            glDisable(GL_POLYGON_OFFSET_FILL);
        }
    }
    if (all || f->cull != s_rbf.cull || f->cull_face != s_rbf.cull_face
            || f->front_face != s_rbf.front_face) {
        if (f->cull) {
            glEnable(GL_CULL_FACE);
            glCullFace(f->cull_face);
            glFrontFace(f->front_face);
        } else {
            glDisable(GL_CULL_FACE);
        }
    }
    s_rbf = *f;
    s_rbf_valid = 1;
}
#undef RBF_CH

/* ── programs (moved from the renderer: compile, the program-binary cache, link) ── */

static const char *(*s_rb_defs)(void);
static int (*s_rb_salt)(const char **out, int max);

void rb_shader_options(const char *(*defs)(void), int (*salt)(const char **out, int max))
{
    s_rb_defs = defs;
    s_rb_salt = salt;
}

static GLuint rbg_compile(GLenum type, const char *src)
{
    GLuint sh = glCreateShader(type);
    GLint ok = 0;
    const char *srcs[3];
    const char *nl = strchr(src, '\n');
    const char *defs = s_rb_defs ? s_rb_defs() : NULL;
    if (defs && nl && !strncmp(src, "#version", 8)) {
        /* after the #version line, which has to come first */
        static char ver[64];
        size_t n = (size_t)(nl - src) + 1;
        if (n >= sizeof ver) n = sizeof ver - 1;
        memcpy(ver, src, n); ver[n] = 0;
        srcs[0] = ver;
        srcs[1] = defs;
        srcs[2] = nl + 1;
        glShaderSource(sh, 3, srcs, NULL);
    } else {
        glShaderSource(sh, 1, &src, NULL);
    }
    glCompileShader(sh);
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[4096];
        glGetShaderInfoLog(sh, sizeof log, NULL, log);
        fprintf(stderr, "[GL] %s shader failed to compile:\n%s\n",
                type == GL_VERTEX_SHADER ? "vertex" : "fragment", log);
        glDeleteShader(sh);
        return 0;
    }
    return sh;
}

/* v79: linked programs saved to disk (shader_cache\, next to the game) and
 * loaded back with glProgramBinary. Compiling a shader takes the AMD driver
 * tens to hundreds of milliseconds, part of it at the first draw, and every
 * new vertex program the game uses meant one such hitch (run 78: the big
 * one-off stutters). With the cache, a program compiled once is loaded in
 * about a millisecond on every later run. Keyed by the GL renderer and
 * version and both shader sources, so a driver update just rebuilds.
 * RECOMP_GL_NO_SHADER_CACHE=1 turns it off. (p226 had it off by default, taking the stutters
 * for the binaries' loading: they stayed, and each vertex program took 23-36 ms to compile at its
 * first use instead of 0; p227 has it on again.) */
static unsigned s_cache_hits, s_cache_misses;
static uint64_t s_tm_compile;          /* ticks spent compiling and linking */
static uint64_t s_tm_load;             /* ...and loading from the cache */

static int shader_cache_on(void)
{
    static int on = -1;
    if (on < 0) {
        GLint nf = 0;
        on = 0;
        if (!getenv("RECOMP_GL_NO_SHADER_CACHE") && glad_glProgramBinary && glad_glGetProgramBinary
                && glad_glProgramParameteri) {
            glGetIntegerv(GL_NUM_PROGRAM_BINARY_FORMATS, &nf);
            on = nf > 0;
        }
#if defined(_WIN32)
        if (on) CreateDirectoryA("shader_cache", NULL);
#else
        if (on) mkdir("shader_cache", 0755);
#endif
        fprintf(stderr, "[GL] shader cache %s\n", on ? "on (shader_cache)" :
                "off (no program binaries, or RECOMP_GL_NO_SHADER_CACHE)");
    }
    return on;
}

static uint64_t fnv64(uint64_t h, const char *p)
{
    while (*p)
        h = (h ^ (uint8_t)*p++) * 0x100000001B3ull;
    return h;
}

static void cache_path(char *b, size_t n, const char *vsrc, const char *fsrc)
{
    uint64_t h = 0xCBF29CE484222325ull;
    h = fnv64(h, (const char *)glGetString(GL_RENDERER));
    h = fnv64(h, (const char *)glGetString(GL_VERSION));
    h = fnv64(h, vsrc);
    h = fnv64(h, fsrc);
    if (s_rb_salt) {
        const char *salt[16];
        int k, ns = s_rb_salt(salt, 16);
        for (k = 0; k < ns; k++)
            h = fnv64(h, salt[k]);
    }
#if defined(_WIN32)
    snprintf(b, n, "shader_cache\\%016llx.bin", (unsigned long long)h);
#else
    snprintf(b, n, "shader_cache/%016llx.bin", (unsigned long long)h);
#endif
}

static GLuint cache_load(const char *path)
{
    FILE *f = fopen(path, "rb");
    uint32_t hdr[2];
    void *data;
    GLuint pr;
    GLint ok = 0;
    if (!f)
        return 0;
    if (fread(hdr, 4, 2, f) != 2 || !hdr[1] || hdr[1] > (64u << 20)
            || !(data = malloc(hdr[1]))) {
        fclose(f);
        return 0;
    }
    if (fread(data, 1, hdr[1], f) != hdr[1]) {
        free(data);
        fclose(f);
        return 0;
    }
    fclose(f);
    pr = glCreateProgram();
    glProgramBinary(pr, (GLenum)hdr[0], data, (GLsizei)hdr[1]);
    free(data);
    glGetProgramiv(pr, GL_LINK_STATUS, &ok);
    if (!ok) {
        glDeleteProgram(pr);
        return 0;                     /* stale (driver changed): rebuild */
    }
    return pr;
}

static void cache_save(const char *path, GLuint pr)
{
    GLint len = 0;
    GLenum fmt = 0;
    void *data;
    FILE *f;
    glGetProgramiv(pr, GL_PROGRAM_BINARY_LENGTH, &len);
    if (len <= 0 || !(data = malloc((size_t)len)))
        return;
    glGetProgramBinary(pr, len, NULL, &fmt, data);
    f = fopen(path, "wb");
    if (f) {
        uint32_t hdr[2];
        hdr[0] = (uint32_t)fmt; hdr[1] = (uint32_t)len;
        fwrite(hdr, 4, 2, f);
        fwrite(data, 1, (size_t)len, f);
        fclose(f);
    }
    free(data);
}

GLuint rb_program_build(const char *vsrc, const char *fsrc)
{
    GLuint vs, fs, pr;
    GLint ok = 0;
    char path[64];
    int cache = shader_cache_on();
    if (cache) {
        uint64_t tl = TM_NOW();
        cache_path(path, sizeof path, vsrc, fsrc);
        pr = cache_load(path);
        s_tm_load += TM_NOW() - tl;
        if (pr) {
            s_cache_hits++;
            return pr;
        }
        s_cache_misses++;
    }
    uint64_t t0 = TM_NOW();
    vs = rbg_compile(GL_VERTEX_SHADER, vsrc);
    fs = rbg_compile(GL_FRAGMENT_SHADER, fsrc);
    if (!vs || !fs)
        return 0;
    pr = glCreateProgram();
    glAttachShader(pr, vs);
    glAttachShader(pr, fs);
    if (cache)
        glProgramParameteri(pr, GL_PROGRAM_BINARY_RETRIEVABLE_HINT, GL_TRUE);
    glLinkProgram(pr);
    glGetProgramiv(pr, GL_LINK_STATUS, &ok);
    glDeleteShader(vs);
    glDeleteShader(fs);
    if (!ok) {
        char log[4096];
        glGetProgramInfoLog(pr, sizeof log, NULL, log);
        fprintf(stderr, "[GL] shader program failed to link:\n%s\n", log);
        glDeleteProgram(pr);
        return 0;
    }
    if (cache)
        cache_save(path, pr);
    s_tm_compile += TM_NOW() - t0;
    return pr;
}


static GLuint rb_shader_compile(int vertex, const char *src)
{
    return rbg_compile(vertex ? GL_VERTEX_SHADER : GL_FRAGMENT_SHADER, src);
}

/* no background building here (yet): the caller builds at once */
uint32_t rb_program_build_async(const char *vsrc, const char *fsrc, uint32_t like)
{
    (void)vsrc; (void)fsrc; (void)like;
    return 0;
}
int rb_program_ready(uint32_t *id) { (void)id; return 1; }
void rb_pipes_ahead(unsigned *made, unsigned *total) { *made = *total = 0; }

void rb_program_load_ticks(uint64_t *ticks) { *ticks = s_tm_load; }

void rb_program_stats(unsigned *hits, unsigned *misses, uint64_t *ticks)
{
    *hits = s_cache_hits;
    *misses = s_cache_misses;
    *ticks = s_tm_compile;
}

/* Pipelines: GL has no such object, so a pipeline is its description, kept in a table (open
 * addressing on its hash); binding one sends the program if it differs and the state through
 * rb_fixed, which sends only what changed. */
#define RB_PIPES 16384
static RbPipeDesc s_pipe[RB_PIPES];
static uint32_t s_pipe_hash[RB_PIPES];        /* 0: empty */
static unsigned s_pipes;

static uint32_t pipe_hash(const RbPipeDesc *d)
{
    const uint8_t *p = (const uint8_t *)d;
    uint32_t h = 2166136261u;
    size_t i;
    for (i = 0; i < sizeof *d; i++)
        h = (h ^ p[i]) * 16777619u;
    return h ? h : 1;
}

uint32_t rb_pipeline(const RbPipeDesc *d)
{
    uint32_t h = pipe_hash(d), i = h & (RB_PIPES - 1), n;
    for (n = 0; n < RB_PIPES; n++, i = (i + 1) & (RB_PIPES - 1)) {
        if (!s_pipe_hash[i]) {
            if (s_pipes >= RB_PIPES * 3 / 4) {          /* full: start again (handles are slots) */
                memset(s_pipe_hash, 0, sizeof s_pipe_hash);
                s_pipes = 0;
                i = h & (RB_PIPES - 1);
            }
            s_pipe[i] = *d;
            s_pipe_hash[i] = h;
            s_pipes++;
            return i + 1;
        }
        if (s_pipe_hash[i] == h && !memcmp(&s_pipe[i], d, sizeof *d))
            return i + 1;
    }
    return 0;
}

void rb_bind_pipeline(uint32_t pipe, const RbDynamic *dyn)
{
    const RbPipeDesc *d;
    RbFixed f;
    if (!pipe || pipe > RB_PIPES)
        return;
    d = &s_pipe[pipe - 1];
    if (d->prog != s_gl_prog) {
        glUseProgram(d->prog);
        s_gl_prog = d->prog;
    }
    memset(&f, 0, sizeof f);
    f.depth_test = d->depth_test; f.depth_mask = d->depth_mask; f.depth_func = d->depth_func;
    f.stencil_test = d->stencil_test; f.stencil_func = d->stencil_func;
    f.stencil_ref = dyn->stencil_ref; f.stencil_mask = d->stencil_mask; f.stencil_wmask = d->stencil_wmask;
    f.stencil_fail = d->stencil_fail; f.stencil_zfail = d->stencil_zfail; f.stencil_zpass = d->stencil_zpass;
    f.blend = d->blend; f.blend_src = d->blend_src; f.blend_dst = d->blend_dst; f.blend_eq = d->blend_eq;
    memcpy(f.blend_color, dyn->blend_color, sizeof f.blend_color);
    f.cmask = d->cmask;
    f.poly_offset = d->poly_offset; f.poly_factor = dyn->poly_factor; f.poly_units = dyn->poly_units;
    f.cull = d->cull; f.cull_face = d->cull_face; f.front_face = d->front_face;
    rb_fixed(&f);
}
/* (the name may come back for another program: it is not the one in use then) */
void rb_program_delete(uint32_t p)
{
    if (s_gl_prog == p) {
        glUseProgram(0);
        s_gl_prog = 0;
    }
    glDeleteProgram(p);
}

/* ── bindings: what GL has bound, cached (moved from the renderer) ──────────── */

static GLuint s_unit2d[16], s_unitcube[16];
static int    s_active_unit = -1;
static GLuint s_bound_fbo = (GLuint)-1;
static int    s_bound_vp[2] = {-1, -1}, s_bound_sc[4] = {-1, -1, -1, -1};
static void rb_bind_draw(uint32_t fbo);
static void rb_copy_target(uint32_t src, int sw, int sh, uint32_t dst, int dw, int dh, GLenum filter)
{
    /* v172: no glIsEnabled / glGetBooleanv (each one a wait for the GL
     * thread): the scissor test is always on outside these copies, and the
     * colour mask is set again by the next draw */
    GLuint prev = s_bound_fbo;
    glBindFramebuffer(GL_READ_FRAMEBUFFER, src);
    rb_bind_draw(dst);
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glBlitFramebuffer(0, 0, sw, sh, 0, 0, dw, dh, GL_COLOR_BUFFER_BIT, filter);
    glEnable(GL_SCISSOR_TEST);
    rb_fixed_lost();
    rb_bind_draw(prev == (GLuint)-1 ? 0 : prev);
}
static void rb_active_unit(int u)
{
    if (s_active_unit != u) {
        glActiveTexture(GL_TEXTURE0 + u);
        s_active_unit = u;
    }
}

static void rb_unit_bind(int u, GLenum target, uint32_t id)
{
    GLuint *slot = target == GL_TEXTURE_CUBE_MAP ? &s_unitcube[u] : &s_unit2d[u];
    if (*slot != id) {
        rb_active_unit(u);
        glBindTexture(target, id);
        *slot = id;
    }
}

/* a texture's name given back, after the calls queued with it. OpenGL unbinds it from every unit,
 * and may hand the name out again: the cached bindings forget it. */
static void tex_free_run(void *a) { glad_glDeleteTextures(1, (const GLuint *)a); }
static void tex_name_free(GLuint id)
{
    int u;
    for (u = 0; u < 16; u++) {
        if (s_unit2d[u] == id) s_unit2d[u] = 0;
        if (s_unitcube[u] == id) s_unitcube[u] = 0;
    }
    gt_call(tex_free_run, &id, sizeof id);
}

static void rb_bind_draw(uint32_t fbo)
{
    if (s_bound_fbo != fbo) {
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo);
        s_bound_fbo = fbo;
    }
}


static uint32_t rb_draw_bound(void) { return s_bound_fbo; }        /* (GLuint)-1: not known */
static void rb_draw_bound_set(uint32_t fbo) { s_bound_fbo = fbo; }  /* bound by other means */

/* the viewport at the origin, w x h */
static void rb_viewport(int w, int h)
{
    if (s_bound_vp[0] != w || s_bound_vp[1] != h) {
        glViewport(0, 0, (GLsizei)w, (GLsizei)h);
        s_bound_vp[0] = w; s_bound_vp[1] = h;
    }
}

/* the scissor (GL rows: y from the bottom) */
void rb_scissor(int x, int y, int w, int h)
{
    if (s_bound_sc[0] != x || s_bound_sc[1] != y || s_bound_sc[2] != w || s_bound_sc[3] != h) {
        glScissor(x, y, w, h);
        s_bound_sc[0] = x; s_bound_sc[1] = y; s_bound_sc[2] = w; s_bound_sc[3] = h;
    }
}
/* something bound framebuffers, set the viewport or the scissor behind
 * these caches' back */
static void rb_bindings_lost(void)
{
    s_bound_fbo = (GLuint)-1;
    s_bound_vp[0] = s_bound_vp[1] = -1;
    s_bound_sc[0] = s_bound_sc[1] = s_bound_sc[2] = s_bound_sc[3] = -1;
}
/* ── anti-aliasing and the MSAA upscale (moved whole from the renderer) ─────── */

/* MSAA: draw a single-sampled image into a multisample framebuffer (ms_up_run) */
typedef struct { GLuint src_tex, dst_fbo; int w, h; } MsUpArgs;

/* v238: anti-aliasing on the way to the screen. v238c: RECOMP_GL_AA =
 * fxaa, smaa_low, smaa_medium, smaa_high or smaa_ultra (off when not set).
 * The finished frame (its texture, at the internal resolution) goes through
 * it into a texture of the same size; the presenting blits then read that
 * instead of the frame. Every GL state it touches is read first and put
 * back, so the renderer's caches stay true.
 *
 * SMAA (third_party/smaa, MIT; Jorge Jimenez et al.): edge detection, blend
 * weights and neighbourhood blending, the reference shader built as GLSL
 * 3.30. It is written the Direct3D way up (row 0 at the top), as are its
 * area and search textures: the frame is first copied upside down, every
 * pass works in that layout, and the last one writes the right way up. */
#include "../third_party/smaa/smaa_glsl.h"
#include "../third_party/smaa/AreaTex.h"
#include "../third_party/smaa/SearchTex.h"

static const char *FXAA_VS =
"#version 330 core\n"
"out vec2 v_uv;\n"
"void main() {\n"
"  vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));\n"
"  v_uv = p;\n"
"  gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n"
"}\n";
static const char *FXAA_FS =
"#version 330 core\n"
"uniform sampler2D u_tex;\n"
"uniform vec2 u_rcp;\n"
"in vec2 v_uv;\n"
"out vec4 o_col;\n"
"float luma(vec3 c) { return dot(c, vec3(0.299, 0.587, 0.114)); }\n"
"void main() {\n"
"  vec4 m4 = texture(u_tex, v_uv);\n"
"  vec3 nw = texture(u_tex, v_uv + vec2(-1.0, -1.0) * u_rcp).rgb;\n"
"  vec3 ne = texture(u_tex, v_uv + vec2( 1.0, -1.0) * u_rcp).rgb;\n"
"  vec3 sw = texture(u_tex, v_uv + vec2(-1.0,  1.0) * u_rcp).rgb;\n"
"  vec3 se = texture(u_tex, v_uv + vec2( 1.0,  1.0) * u_rcp).rgb;\n"
"  float lnw = luma(nw), lne = luma(ne), lsw = luma(sw), lse = luma(se);\n"
"  float lm = luma(m4.rgb);\n"
"  float lmin = min(lm, min(min(lnw, lne), min(lsw, lse)));\n"
"  float lmax = max(lm, max(max(lnw, lne), max(lsw, lse)));\n"
"  if (lmax - lmin < max(0.0312, lmax * 0.125)) { o_col = vec4(m4.rgb, 1.0); return; }\n"
"  vec2 dir = vec2(-((lnw + lne) - (lsw + lse)), (lnw + lsw) - (lne + lse));\n"
"  float red = max((lnw + lne + lsw + lse) * 0.03125, 1.0 / 128.0);\n"
"  float rcpmin = 1.0 / (min(abs(dir.x), abs(dir.y)) + red);\n"
"  dir = clamp(dir * rcpmin, vec2(-8.0), vec2(8.0)) * u_rcp;\n"
"  vec3 a = 0.5 * (texture(u_tex, v_uv + dir * (1.0 / 3.0 - 0.5)).rgb +\n"
"                  texture(u_tex, v_uv + dir * (2.0 / 3.0 - 0.5)).rgb);\n"
"  vec3 b = a * 0.5 + 0.25 * (texture(u_tex, v_uv + dir * -0.5).rgb +\n"
"                             texture(u_tex, v_uv + dir *  0.5).rgb);\n"
"  float lb = luma(b);\n"
"  o_col = vec4((lb < lmin || lb > lmax) ? a : b, 1.0);\n"
"}\n";

static const char *SMAA_EDGE_VS =
"out vec2 v_uv;\n"
"out vec4 v_off[3];\n"
"void main() {\n"
"  vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));\n"
"  gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n"
"  v_uv = p;\n"
"  SMAAEdgeDetectionVS(v_uv, v_off);\n"
"}\n";
static const char *SMAA_EDGE_FS =
"uniform sampler2D u_color;\n"
"in vec2 v_uv;\n"
"in vec4 v_off[3];\n"
"out vec4 o_col;\n"
"void main() {\n"
"  o_col = vec4(SMAALumaEdgeDetectionPS(v_uv, v_off, u_color), 0.0, 0.0);\n"
"}\n";
static const char *SMAA_WGT_VS =
"out vec2 v_uv;\n"
"out vec2 v_pix;\n"
"out vec4 v_off[3];\n"
"void main() {\n"
"  vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));\n"
"  gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n"
"  v_uv = p;\n"
"  SMAABlendingWeightCalculationVS(v_uv, v_pix, v_off);\n"
"}\n";
static const char *SMAA_WGT_FS =
"uniform sampler2D u_edges;\n"
"uniform sampler2D u_area;\n"
"uniform sampler2D u_search;\n"
"in vec2 v_uv;\n"
"in vec2 v_pix;\n"
"in vec4 v_off[3];\n"
"out vec4 o_col;\n"
"void main() {\n"
"  o_col = SMAABlendingWeightCalculationPS(v_uv, v_pix, v_off, u_edges, u_area, u_search, vec4(0.0));\n"
"}\n";
static const char *SMAA_NB_VS =
"out vec2 v_uv;\n"
"out vec4 v_off;\n"
"void main() {\n"
"  vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));\n"
"  gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n"
"  v_uv = vec2(p.x, 1.0 - p.y);\n"
"  SMAANeighborhoodBlendingVS(v_uv, v_off);\n"
"}\n";
static const char *SMAA_NB_FS =
"uniform sampler2D u_color;\n"
"uniform sampler2D u_blend;\n"
"in vec2 v_uv;\n"
"in vec4 v_off;\n"
"out vec4 o_col;\n"
"void main() {\n"
"  o_col = SMAANeighborhoodBlendingPS(v_uv, v_off, u_color, u_blend);\n"
"}\n";

static GLuint compile(GLenum type, const char *src) { return rb_shader_compile(type == GL_VERTEX_SHADER, src); }
static struct {
    int state;                 /* 0 not tried, 1 ready, -1 off or failed */
    int mode;                  /* 1 fxaa, 2..5 smaa low..ultra */
    GLuint prog, vao, samp, fbo, tex;
    GLint l_tex, l_rcp;
    int w, h;
    /* SMAA */
    GLuint p_edge, p_wgt, p_nb, t_col, t_edge, t_blend, t_area, t_search;
    GLuint f_col, f_edge, f_blend;
    GLint le_m, le_col, lw_m, lw_edge, lw_area, lw_search, ln_m, ln_col, ln_blend;
} s_fx;

/* a program from a vertex and fragment shader made of several pieces */
static GLuint aa_shader(GLenum type, const char *const *parts, int n)
{
    GLuint sh = glCreateShader(type);
    GLint ok = 0;
    glShaderSource(sh, n, parts, NULL);
    glCompileShader(sh);
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetShaderInfoLog(sh, sizeof log, NULL, log);
        fprintf(stderr, "[GL] anti-aliasing shader failed to compile:\n%s\n", log);
        glDeleteShader(sh);
        return 0;
    }
    return sh;
}
static GLuint aa_link(GLuint vs, GLuint fs)
{
    GLuint p;
    GLint ok = 0;
    if (!vs || !fs) {
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        return 0;
    }
    p = glCreateProgram();
    glAttachShader(p, vs);
    glAttachShader(p, fs);
    glLinkProgram(p);
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    glDeleteShader(vs);
    glDeleteShader(fs);
    if (!ok) {
        glDeleteProgram(p);
        return 0;
    }
    return p;
}
/* one SMAA pass's program: the defines, the reference code, the wrapper */
static GLuint smaa_program(const char *preset, const char *vs_main, const char *fs_main)
{
    static char head_vs[256], head_fs[256];
    const char *parts[SMAA_GLSL_LINES + 2];
    GLuint vs, fs;
    int i;
    snprintf(head_vs, sizeof head_vs, "#version 330 core\n#define SMAA_GLSL_3 1\n"
             "#define SMAA_RT_METRICS u_metrics\n#define SMAA_PRESET_%s 1\n"
             "#define SMAA_INCLUDE_VS 1\n#define SMAA_INCLUDE_PS 0\nuniform vec4 u_metrics;\n", preset);
    snprintf(head_fs, sizeof head_fs, "#version 330 core\n#define SMAA_GLSL_3 1\n"
             "#define SMAA_RT_METRICS u_metrics\n#define SMAA_PRESET_%s 1\n"
             "#define SMAA_INCLUDE_VS 0\n#define SMAA_INCLUDE_PS 1\nuniform vec4 u_metrics;\n", preset);
    for (i = 0; i < SMAA_GLSL_LINES; i++)
        parts[i + 1] = SMAA_GLSL_SRC[i];
    parts[0] = head_vs;
    parts[SMAA_GLSL_LINES + 1] = vs_main;
    vs = aa_shader(GL_VERTEX_SHADER, parts, SMAA_GLSL_LINES + 2);
    parts[0] = head_fs;
    parts[SMAA_GLSL_LINES + 1] = fs_main;
    fs = aa_shader(GL_FRAGMENT_SHADER, parts, SMAA_GLSL_LINES + 2);
    return aa_link(vs, fs);
}
static void aa_target(GLuint *tex, GLuint *fbo, GLenum fmt, GLenum cfmt, int w, int h)
{
    if (!*tex) glGenTextures(1, tex);
    if (!*fbo) glGenFramebuffers(1, fbo);
    glBindTexture(GL_TEXTURE_2D, *tex);
    glTexImage2D(GL_TEXTURE_2D, 0, fmt, w, h, 0, cfmt, GL_UNSIGNED_BYTE, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, *fbo);
    glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, *tex, 0);
}
/* The settings menu's choice (host/settings_menu.cpp): the name, NULL for RECOMP_GL_AA; each change
   counted, and the anti-aliasing set up again at the next frame on the GL thread (rb_present_aa) */
static const char *volatile s_aa_name;
static volatile int s_aa_gen;
static int s_aa_seen;

void rb_set_aa(const char *name)
{
    s_aa_name = name;
    s_aa_gen++;
}

/* the programs of the last setup gone; the targets and lookup textures are kept for the next */
static void aa_reset(void)
{
    GLuint *p[4] = { &s_fx.prog, &s_fx.p_edge, &s_fx.p_wgt, &s_fx.p_nb };
    int i;
    for (i = 0; i < 4; i++)
        if (*p[i]) { glDeleteProgram(*p[i]); *p[i] = 0; }
    s_fx.mode = 0;
    s_fx.state = 0;
    s_fx.w = s_fx.h = 0;
}

static int aa_setup(void)
{
    static const char *const names[] = { "", "fxaa", "smaa_low", "smaa_medium", "smaa_high",
                                         "smaa_ultra" };
    static const char *const presets[] = { "", "", "LOW", "MEDIUM", "HIGH", "ULTRA" };
    const char *e = s_aa_name ? s_aa_name : getenv("RECOMP_GL_AA");
    int i;
    s_fx.state = -1;
    if (!e || !*e)
        return 0;
    for (i = 1; i < 6; i++)
        if (!_stricmp(e, names[i]))
            s_fx.mode = i;
    if (!_stricmp(e, "smaa"))
        s_fx.mode = 4;
    if (!s_fx.mode) {
        if (_stricmp(e, "off") && strcmp(e, "0"))
            fprintf(stderr, "[GL] RECOMP_GL_AA=%s: not known (fxaa, smaa_low, smaa_medium,"
                    " smaa_high, smaa_ultra): off\n", e);
        if (s_aa_seen)
            fprintf(stderr, "[GL] anti-aliasing: off\n");
        return 0;
    }
    if (!s_fx.vao) {                       /* once: kept when the setting changes */
        glGenVertexArrays(1, &s_fx.vao);
        glGenSamplers(1, &s_fx.samp);
        glSamplerParameteri(s_fx.samp, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glSamplerParameteri(s_fx.samp, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glSamplerParameteri(s_fx.samp, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glSamplerParameteri(s_fx.samp, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glGenFramebuffers(1, &s_fx.fbo);
        glGenTextures(1, &s_fx.tex);
    }
    if (s_fx.mode == 1) {
        s_fx.prog = aa_link(compile(GL_VERTEX_SHADER, FXAA_VS), compile(GL_FRAGMENT_SHADER, FXAA_FS));
        if (!s_fx.prog) {
            fprintf(stderr, "[GL] FXAA shader did not build: anti-aliasing off\n");
            return 0;
        }
        s_fx.l_tex = glGetUniformLocation(s_fx.prog, "u_tex");
        s_fx.l_rcp = glGetUniformLocation(s_fx.prog, "u_rcp");
    } else {
        const char *pr = presets[s_fx.mode];
        s_fx.p_edge = smaa_program(pr, SMAA_EDGE_VS, SMAA_EDGE_FS);
        s_fx.p_wgt = smaa_program(pr, SMAA_WGT_VS, SMAA_WGT_FS);
        s_fx.p_nb = smaa_program(pr, SMAA_NB_VS, SMAA_NB_FS);
        if (!s_fx.p_edge || !s_fx.p_wgt || !s_fx.p_nb) {
            fprintf(stderr, "[GL] SMAA shaders did not build: anti-aliasing off\n");
            return 0;
        }
        s_fx.le_m = glGetUniformLocation(s_fx.p_edge, "u_metrics");
        s_fx.le_col = glGetUniformLocation(s_fx.p_edge, "u_color");
        s_fx.lw_m = glGetUniformLocation(s_fx.p_wgt, "u_metrics");
        s_fx.lw_edge = glGetUniformLocation(s_fx.p_wgt, "u_edges");
        s_fx.lw_area = glGetUniformLocation(s_fx.p_wgt, "u_area");
        s_fx.lw_search = glGetUniformLocation(s_fx.p_wgt, "u_search");
        s_fx.ln_m = glGetUniformLocation(s_fx.p_nb, "u_metrics");
        s_fx.ln_col = glGetUniformLocation(s_fx.p_nb, "u_color");
        s_fx.ln_blend = glGetUniformLocation(s_fx.p_nb, "u_blend");
        /* the two lookup textures, uploaded as stored (row 0 first), once */
        if (s_fx.t_area) goto lookups_made;
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glGenTextures(1, &s_fx.t_area);
        glBindTexture(GL_TEXTURE_2D, s_fx.t_area);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RG8, AREATEX_WIDTH, AREATEX_HEIGHT, 0, GL_RG,
                     GL_UNSIGNED_BYTE, areaTexBytes);
        glGenTextures(1, &s_fx.t_search);
        glBindTexture(GL_TEXTURE_2D, s_fx.t_search);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, SEARCHTEX_WIDTH, SEARCHTEX_HEIGHT, 0, GL_RED,
                     GL_UNSIGNED_BYTE, searchTexBytes);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    lookups_made:;
    }
    s_fx.state = 1;
    fprintf(stderr, "[GL] anti-aliasing: %s (RECOMP_GL_AA)\n", names[s_fx.mode]);
    return 1;
}

/* the frame in `src` / `src_fbo` (w x h) through the anti-aliasing; returns
 * the framebuffer to read the result from, or 0 (off, or not possible: read
 * the frame itself) */
static uint32_t rb_present_aa(uint32_t src, uint32_t src_fbo, int w, int h)
{
    GLint prog, vao, unit, tex0, tex1, tex2, samp0, samp1, samp2, dfbo, rfbo, vp[4], align;
    GLfloat cc[4];
    GLboolean cm[4], dm, en[9];
    static const GLenum caps[9] = { GL_DEPTH_TEST, GL_BLEND, GL_CULL_FACE, GL_STENCIL_TEST,
                                    GL_SCISSOR_TEST, GL_POLYGON_OFFSET_FILL,
                                    GL_CLIP_DISTANCE0, GL_CLIP_DISTANCE1, GL_CLIP_DISTANCE2 };
    int i;
    if (s_aa_seen != s_aa_gen) {           /* the settings menu changed it */
        s_aa_seen = s_aa_gen;
        aa_reset();
    }
    if (s_fx.state < 0 || !src || w <= 0 || h <= 0)
        return 0;
    /* what is bound now, to put back */
    glGetIntegerv(GL_CURRENT_PROGRAM, &prog);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &unit);
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &align);
    glActiveTexture(GL_TEXTURE2);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &tex2);
    glGetIntegerv(GL_SAMPLER_BINDING, &samp2);
    glActiveTexture(GL_TEXTURE1);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &tex1);
    glGetIntegerv(GL_SAMPLER_BINDING, &samp1);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &tex0);
    glGetIntegerv(GL_SAMPLER_BINDING, &samp0);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &dfbo);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &rfbo);
    glGetIntegerv(GL_VIEWPORT, vp);
    glGetFloatv(GL_COLOR_CLEAR_VALUE, cc);
    glGetBooleanv(GL_COLOR_WRITEMASK, cm);
    glGetBooleanv(GL_DEPTH_WRITEMASK, &dm);
    if (s_fx.state == 0 && !aa_setup()) {
        glBindTexture(GL_TEXTURE_2D, (GLuint)tex0);
        glActiveTexture((GLenum)unit);
        glPixelStorei(GL_UNPACK_ALIGNMENT, align);
        return 0;
    }
    for (i = 0; i < 9; i++) {
        en[i] = glIsEnabled(caps[i]);
        if (en[i]) glDisable(caps[i]);
    }
    if (w != s_fx.w || h != s_fx.h) {
        aa_target(&s_fx.tex, &s_fx.fbo, GL_RGBA8, GL_RGBA, w, h);
        if (s_fx.mode >= 2) {
            aa_target(&s_fx.t_col, &s_fx.f_col, GL_RGBA8, GL_RGBA, w, h);
            aa_target(&s_fx.t_edge, &s_fx.f_edge, GL_RG8, GL_RG, w, h);
            aa_target(&s_fx.t_blend, &s_fx.f_blend, GL_RGBA8, GL_RGBA, w, h);
        }
        s_fx.w = w; s_fx.h = h;
    }
    glViewport(0, 0, w, h);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_FALSE);
    glBindVertexArray(s_fx.vao);
    glBindSampler(0, s_fx.samp);
    glBindSampler(1, s_fx.samp);
    glBindSampler(2, s_fx.samp);
    if (s_fx.mode == 1) {
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, s_fx.fbo);
        glUseProgram(s_fx.prog);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, src);
        glUniform1i(s_fx.l_tex, 0);
        glUniform2f(s_fx.l_rcp, 1.0f / (float)w, 1.0f / (float)h);
        glDrawArrays(GL_TRIANGLES, 0, 3);
    } else {
        float m0 = 1.0f / (float)w, m1 = 1.0f / (float)h;
        /* the frame, upside down (row 0 at the top); v277: with MSAA from the
         * resolved copy (the caller resolved it), as a flipping copy out of
         * a multisampled framebuffer is not allowed */
        glBindFramebuffer(GL_READ_FRAMEBUFFER, src_fbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, s_fx.f_col);
        glBlitFramebuffer(0, 0, w, h, 0, h, w, 0, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
        /* 1: edges */
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, s_fx.f_edge);
        glClear(GL_COLOR_BUFFER_BIT);
        glUseProgram(s_fx.p_edge);
        glUniform4f(s_fx.le_m, m0, m1, (float)w, (float)h);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, s_fx.t_col);
        glUniform1i(s_fx.le_col, 0);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        /* 2: blend weights */
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, s_fx.f_blend);
        glClear(GL_COLOR_BUFFER_BIT);
        glUseProgram(s_fx.p_wgt);
        glUniform4f(s_fx.lw_m, m0, m1, (float)w, (float)h);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, s_fx.t_edge);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, s_fx.t_area);
        glActiveTexture(GL_TEXTURE2);
        glBindTexture(GL_TEXTURE_2D, s_fx.t_search);
        glUniform1i(s_fx.lw_edge, 0);
        glUniform1i(s_fx.lw_area, 1);
        glUniform1i(s_fx.lw_search, 2);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        /* 3: neighbourhood blending, written the right way up */
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, s_fx.fbo);
        glUseProgram(s_fx.p_nb);
        glUniform4f(s_fx.ln_m, m0, m1, (float)w, (float)h);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, s_fx.t_col);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, s_fx.t_blend);
        glUniform1i(s_fx.ln_col, 0);
        glUniform1i(s_fx.ln_blend, 1);
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }
    /* put it all back */
    glBindSampler(2, (GLuint)samp2);
    glBindSampler(1, (GLuint)samp1);
    glBindSampler(0, (GLuint)samp0);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, (GLuint)tex2);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, (GLuint)tex1);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, (GLuint)tex0);
    glActiveTexture((GLenum)unit);
    glBindVertexArray((GLuint)vao);
    glUseProgram((GLuint)prog);
    glPixelStorei(GL_UNPACK_ALIGNMENT, align);
    glClearColor(cc[0], cc[1], cc[2], cc[3]);
    glDepthMask(dm);
    glColorMask(cm[0], cm[1], cm[2], cm[3]);
    glViewport(vp[0], vp[1], vp[2], vp[3]);
    for (i = 0; i < 9; i++)
        if (en[i]) glEnable(caps[i]);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)dfbo);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)rfbo);
    return s_fx.fbo;
}

/* ── MSAA upsample: draw the single-sampled frame into a multisample target ──
 * A single->multi glBlitFramebuffer is INVALID_OPERATION (multi -> single is
 * the only direction the spec allows), so this runs the image as a texture
 * through a fullscreen triangle instead; the LINEAR sampler also does the
 * RECOMP_GL_SCALE upscale. Runs inside gt_call_sync, so the whole save /
 * draw / restore stays coherent against the executor's caches. */
static const char *MS_UP_FS =
"#version 330 core\n"
"uniform sampler2D u_tex;\n"
"in vec2 v_uv;\n"
"out vec4 o_col;\n"
"void main() {\n"
"  o_col = texture(u_tex, v_uv);\n"
"}\n";

static struct {
    int state;                 /* 0 not built, 1 ready, -1 failed */
    GLuint prog, vao, samp;
    GLint l_tex;
} s_ms_up;

static void ms_up_run(void *p)
{
    MsUpArgs *a = (MsUpArgs *)p;
    static const GLenum caps[9] = { GL_DEPTH_TEST, GL_BLEND, GL_CULL_FACE, GL_STENCIL_TEST,
                                    GL_SCISSOR_TEST, GL_POLYGON_OFFSET_FILL,
                                    GL_CLIP_DISTANCE0, GL_CLIP_DISTANCE1, GL_CLIP_DISTANCE2 };
    GLint prog, vao, unit, tex0, samp0, dfbo, rfbo, vp[4], align;
    GLfloat cc[4];
    GLboolean cm[4], dm, en[9];
    int i;

    if (s_ms_up.state == 0) {
        glGenVertexArrays(1, &s_ms_up.vao);        /* no attributes enabled */
        glGenSamplers(1, &s_ms_up.samp);
        glSamplerParameteri(s_ms_up.samp, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glSamplerParameteri(s_ms_up.samp, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glSamplerParameteri(s_ms_up.samp, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glSamplerParameteri(s_ms_up.samp, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        s_ms_up.prog = aa_link(compile(GL_VERTEX_SHADER, FXAA_VS),
                               compile(GL_FRAGMENT_SHADER, MS_UP_FS));
        if (!s_ms_up.prog) {
            fprintf(stderr, "[GL] MSAA upsample shader did not build: draws dropped\n");
            s_ms_up.state = -1;
            return;
        }
        s_ms_up.l_tex = glGetUniformLocation(s_ms_up.prog, "u_tex");
        s_ms_up.state = 1;
    }
    if (s_ms_up.state < 0)
        return;

    glGetIntegerv(GL_CURRENT_PROGRAM, &prog);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &unit);
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &align);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &tex0);
    glGetIntegerv(GL_SAMPLER_BINDING, &samp0);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &dfbo);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &rfbo);
    glGetIntegerv(GL_VIEWPORT, vp);
    glGetFloatv(GL_COLOR_CLEAR_VALUE, cc);
    glGetBooleanv(GL_COLOR_WRITEMASK, cm);
    glGetBooleanv(GL_DEPTH_WRITEMASK, &dm);
    for (i = 0; i < 9; i++) {
        en[i] = glIsEnabled(caps[i]);
        if (en[i]) glDisable(caps[i]);
    }

    glViewport(0, 0, a->w, a->h);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_FALSE);
    rb_bind_draw(a->dst_fbo);
    glBindVertexArray(s_ms_up.vao);
    glUseProgram(s_ms_up.prog);
    glBindSampler(0, s_ms_up.samp);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, a->src_tex);
    glUniform1i(s_ms_up.l_tex, 0);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    rb_draw_bound_set(a->dst_fbo);

    /* put it all back */
    glBindSampler(0, (GLuint)samp0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, (GLuint)tex0);
    glActiveTexture((GLenum)unit);
    glBindVertexArray((GLuint)vao);
    glUseProgram((GLuint)prog);
    glPixelStorei(GL_UNPACK_ALIGNMENT, align);
    glColorMask(cm[0], cm[1], cm[2], cm[3]);
    glDepthMask(dm);
    glViewport(vp[0], vp[1], vp[2], vp[3]);
    for (i = 0; i < 9; i++)
        if (en[i]) glEnable(caps[i]);
    if ((GLuint)dfbo != (GLuint)a->dst_fbo) {
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)dfbo);
        rb_draw_bound_set((GLuint)dfbo);
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)rfbo);
    rb_fixed_lost();
}

/* a single-sampled image (texture src, w x h, any size: the sampler scales)
 * into a multisampled target: a single to multi blit is invalid, so a
 * fullscreen triangle, on the GL thread */
static void rb_ms_upscale(uint32_t src_tex, uint32_t dst_target, int w, int h)
{
    MsUpArgs a;
    a.src_tex = src_tex; a.dst_fbo = dst_target; a.w = w; a.h = h;
    gt_call_sync(ms_up_run, &a);
}

/* v312e: the new boost effect (shared with the other backend) */
#include "boost_fx.h"

/* ── the window: presenting (moved from the renderer) ──────────────────────────
 * WGL (the game window's DC), DXGI flip model (RECOMP_GL_PRESENT=dxgi) and
 * SDL (Linux); on the GL thread when that is on; the GPU timing of frames. */

/* a finished frame: its framebuffer and texture, and with MSAA the framebuffer it was resolved into */
typedef struct { GLuint fbo, tex, resolve; int w, h; double rowk; } GlFrame;

static void (*s_rb_overlay)(int cw, int ch, int flip);   /* our menus, over the frame */
static SDL_Window *s_rb_win;                               /* Linux: the GL context's window */
void xbox_PresentFit(int cw, int ch, int *dw, int *dh);    /* window.c */
int xbox_PresentEdgeBars(void);
void rb_set_overlay(void (*fn)(int cw, int ch, int flip)) { s_rb_overlay = fn; }

/* v213: the bars' colour: black, or (edge bars) the colour of the picture's
 * own left edge (one pixel of the read framebuffer, halfway down) */
static void rbg_bar_color(GLint sw, GLint sh)
{
    GLubyte px[4] = {0, 0, 0, 255};
    if (xbox_PresentEdgeBars() && sw > 4 && sh > 4) {
        GLint pb = 0;
        glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &pb);   /* read to memory, not a PBO */
        if (pb) glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        glReadPixels(2, sh / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
        if (pb) glBindBuffer(GL_PIXEL_PACK_BUFFER, (GLuint)pb);
        glClearColor(px[0] / 255.0f, px[1] / 255.0f, px[2] / 255.0f, 1.0f);
    } else
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
}

static void rbg_row_fill(double k, GLint sw, GLint sh, int dx, int y0, int dw, int y1)
{
    GLint el, in, ex;
    if (k <= 0.0 || sw < 16 || sh < 16 || dw < 16)
        return;
    el = (GLint)(sw * (1.0 - k) * 0.5 + 0.5);       /* source x of the 4:3 left edge */
    in = sw / 320 > 1 ? sw / 320 : 1;               /* a pixel or two inside it */
    if (el <= in || el + in >= sw / 2)
        return;
    ex = (GLint)((double)dw * (el + in) / sw + 0.5);  /* shown width to fill, each side */
    glBlitFramebuffer(el + in, 0, el + in + 1, sh, dx, y0, dx + ex, y1,
                      GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBlitFramebuffer(sw - el - in - 1, 0, sw - el - in, sh, dx + dw - ex, y0, dx + dw, y1,
                      GL_COLOR_BUFFER_BIT, GL_NEAREST);
}

extern void *window_Hwnd(void);
extern void window_GLOwned(void);

#if defined(_WIN32)
typedef BOOL  (WINAPI *wgl_make_t)(HDC, HGLRC);
typedef HGLRC (WINAPI *wgl_getctx_t)(void);
typedef HDC   (WINAPI *wgl_getdc_t)(void);
typedef PROC  (WINAPI *wgl_proc_t)(LPCSTR);
typedef int   (WINAPI *gdi_getpf_t)(HDC);
typedef int   (WINAPI *gdi_descpf_t)(HDC, int, UINT, LPPIXELFORMATDESCRIPTOR);
typedef BOOL  (WINAPI *gdi_setpf_t)(HDC, int, const PIXELFORMATDESCRIPTOR *);
typedef BOOL  (WINAPI *gdi_swap_t)(HDC);
#endif /* _WIN32: v244, the timing below is shared with Linux */
/* v89: how the window path is really doing. A fence goes in after each
 * present; at the next present, the fences not yet passed say how many
 * frames the GPU is still behind (2+ all the time = the GPU is the limit,
 * and each frame is shown that much later). The CPU-side interval between
 * SwapBuffers calls is the pacing the eye sees. */
#define GW_F 8
static struct {
    GLsync f[GW_F]; int fn;
    uint64_t frames, behind_sum, behind_max, behind2;
    uint64_t last_qpc, iv_max_us, iv_over20, iv_over34;
} s_gwt;

static void gw_timing_swap(void)
{
    uint64_t now = SDL_GetPerformanceCounter(), fq = SDL_GetPerformanceFrequency();
    int i, behind = 0;
    if (s_gwt.last_qpc) {
        uint64_t iv = (now - s_gwt.last_qpc) * 1000000ull / fq;
        if (iv > s_gwt.iv_max_us) s_gwt.iv_max_us = iv;
        if (iv > 20000) s_gwt.iv_over20++;
        if (iv > 34000) s_gwt.iv_over34++;
    }
    s_gwt.last_qpc = now;
    for (i = 0; i < GW_F; i++)
        if (s_gwt.f[i]) {
            if (glClientWaitSync(s_gwt.f[i], 0, 0) == GL_TIMEOUT_EXPIRED) {
                behind++;
            } else {
                glDeleteSync(s_gwt.f[i]);
                s_gwt.f[i] = 0;
            }
        }
    s_gwt.behind_sum += (uint64_t)behind;
    if ((uint64_t)behind > s_gwt.behind_max) s_gwt.behind_max = (uint64_t)behind;
    if (behind >= 2) s_gwt.behind2++;
    i = s_gwt.fn++ % GW_F;
    if (s_gwt.f[i]) glDeleteSync(s_gwt.f[i]);
    s_gwt.f[i] = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    s_gwt.frames++;
}

/* v101: when the GPU actually gets to each present. A timestamp query goes
 * in just before SwapBuffers and another at the frame's first draw; read
 * back when ready (never waited on), they give the GPU-side spacing of
 * finished frames -- the cadence the screen can show, which the CPU-side
 * present intervals above do not see -- and the span from the first draw to
 * the present on the GPU (when the GPU keeps up, about the CPU's submission
 * time; when it is the limit, its own time for the frame).
 * v102: no more glGetInteger64v(GL_TIMESTAMP) beside each present: it is a
 * round trip to the GPU that waits for it, and cost 6-11 ms a frame (run
 * 101: "present" 3.5-7 s of every 10, against 0.2-0.5 s before). */
#define GQ_N 16
static struct {
    GLuint q[GQ_N], qs[GQ_N]; unsigned char has_start[GQ_N];
    unsigned issued, done; int ok, need_start;
    GLuint64 last;
    uint64_t n, iv_sum_us, iv_max_us, iv20, iv34, iv_short;
    uint64_t sn, span_sum_us, span_max_us, span16;
    double iv_sq;
} s_gq;

static void gq_poll(void)
{
    while (s_gq.done < s_gq.issued) {
        unsigned k = s_gq.done % GQ_N;
        GLuint avail = 0;
        GLuint64 t = 0;
        glGetQueryObjectuiv(s_gq.q[k], GL_QUERY_RESULT_AVAILABLE, &avail);
        if (!avail)
            break;
        glGetQueryObjectui64v(s_gq.q[k], GL_QUERY_RESULT, &t);
        if (s_gq.has_start[k]) {
            GLuint64 t0 = 0;
            glGetQueryObjectui64v(s_gq.qs[k], GL_QUERY_RESULT, &t0);
            if (t > t0) {
                uint64_t sp = (uint64_t)(t - t0) / 1000u;
                s_gq.sn++;
                s_gq.span_sum_us += sp;
                if (sp > s_gq.span_max_us) s_gq.span_max_us = sp;
                if (sp > 16000) s_gq.span16++;
            }
        }
        if (s_gq.last && t > s_gq.last) {
            uint64_t iv = (uint64_t)(t - s_gq.last) / 1000u;
            s_gq.n++;
            s_gq.iv_sum_us += iv;
            s_gq.iv_sq += (double)iv * (double)iv;
            if (iv > s_gq.iv_max_us) s_gq.iv_max_us = iv;
            if (iv > 20000) s_gq.iv20++;
            if (iv > 34000) s_gq.iv34++;
            if (iv < 12000) s_gq.iv_short++;
        }
        s_gq.last = t;
        s_gq.done++;
    }
}

/* at each draw: the first one of a frame gets its start stamp */
static void gq_frame_start(void)
{
    if (s_gq.ok && s_gq.need_start && s_gq.issued - s_gq.done < GQ_N) {
        unsigned k = s_gq.issued % GQ_N;
        glQueryCounter(s_gq.qs[k], GL_TIMESTAMP);
        s_gq.has_start[k] = 1;
        s_gq.need_start = 0;
    }
}

static void gq_mark(void)
{
    unsigned k;
    if (!s_gq.ok) {
        if (getenv("RECOMP_GL_NO_GPU_TIMING") || !glad_glQueryCounter || s_gt_on)
            return;
        glGenQueries(GQ_N, s_gq.q);
        glGenQueries(GQ_N, s_gq.qs);
        s_gq.ok = 1;
    }
    gq_poll();
    if (s_gq.issued - s_gq.done >= GQ_N) {
        /* 16 frames unread: the GPU is that far behind; skip a mark rather
         * than wait for it */
        s_gq.need_start = 1;
        return;
    }
    k = s_gq.issued % GQ_N;
    glQueryCounter(s_gq.q[k], GL_TIMESTAMP);
    s_gq.issued++;
    s_gq.has_start[s_gq.issued % GQ_N] = 0;
    s_gq.need_start = 1;
}

int rb_gpu_frame_stats(char *buf, size_t n)
{
    double avg, sd;
    if (!s_gq.ok)
        return 0;
    gq_poll();
    if (!s_gq.n)
        return 0;
    avg = (double)s_gq.iv_sum_us / (double)s_gq.n;
    sd = s_gq.iv_sq / (double)s_gq.n - avg * avg;
    sd = sd > 0 ? sqrt(sd) : 0;
    snprintf(buf, n, "%llu frames finished; spacing %.1f ms average, %.1f ms spread,"
             " up to %.1f ms, %llu under 12 ms, %llu over 20 ms, %llu over 34 ms;"
             " first draw to present %.1f ms average, up to %.1f ms, %llu over 16 ms",
             (unsigned long long)s_gq.n, avg / 1000.0, sd / 1000.0,
             s_gq.iv_max_us / 1000.0, (unsigned long long)s_gq.iv_short,
             (unsigned long long)s_gq.iv20, (unsigned long long)s_gq.iv34,
             s_gq.sn ? s_gq.span_sum_us / 1000.0 / (double)s_gq.sn : 0.0,
             s_gq.span_max_us / 1000.0, (unsigned long long)s_gq.span16);
    s_gq.n = s_gq.iv_sum_us = s_gq.iv_max_us = s_gq.iv20 = s_gq.iv34 = 0;
    s_gq.iv_short = s_gq.sn = s_gq.span_sum_us = s_gq.span_max_us = s_gq.span16 = 0;
    s_gq.iv_sq = 0;
    return 1;
}

void rb_window_stats(uint64_t *frames, double *behind_avg, uint64_t *behind_max,
                     uint64_t *behind2, double *iv_max_ms, uint64_t *iv20, uint64_t *iv34)
{
    *frames = s_gwt.frames;
    *behind_avg = s_gwt.frames ? (double)s_gwt.behind_sum / (double)s_gwt.frames : 0.0;
    *behind_max = s_gwt.behind_max;
    *behind2 = s_gwt.behind2;
    *iv_max_ms = s_gwt.iv_max_us / 1000.0;
    *iv20 = s_gwt.iv_over20;
    *iv34 = s_gwt.iv_over34;
    s_gwt.frames = s_gwt.behind_sum = s_gwt.behind_max = s_gwt.behind2 = 0;
    s_gwt.iv_max_us = s_gwt.iv_over20 = s_gwt.iv_over34 = 0;
}

/* V-sync: RECOMP_GL_VSYNC at start, then the settings menu's choice (host/settings_menu.cpp), taken
   at the next frame by whichever path presents it */
static volatile int s_vsync_want = -1;

int vsync_want(void)
{
    if (s_vsync_want < 0) {
        const char *v = getenv("RECOMP_GL_VSYNC");
        s_vsync_want = v && v[0] == '1';
    }
    return s_vsync_want;
}

void rb_set_vsync(int on)
{
    s_vsync_want = on ? 1 : 0;
}

#if defined(_WIN32)

/* v108: presenting through a DXGI flip-model swap chain. GL still renders;
 * the finished frame is blitted into a D3D11 texture shared with GL
 * (WGL_NV_DX_interop2), copied to the swap chain's back buffer and shown
 * with Present. A flip-model swap chain is what Windows and the driver
 * treat as a game's output: it gets independent flip and the game power
 * profile, presents are paced by DXGI rather than by GL's SwapBuffers on a
 * borrowed window DC, and vsync (RECOMP_GL_VSYNC=1) waits for at most one
 * refresh with one frame queued (SetMaximumFrameLatency 1). Without vsync
 * it presents with tearing allowed where the system supports it.
 * RECOMP_GL_PRESENT=gl keeps v88's SwapBuffers path, which is also the
 * fallback when anything here is unavailable. */
#ifndef DXGI_SWAP_EFFECT_FLIP_DISCARD
#define DXGI_SWAP_EFFECT_FLIP_DISCARD ((DXGI_SWAP_EFFECT)4)
#endif
#define DXP_TEARING_FLAG 2048u          /* DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING */
#define DXP_PRESENT_TEARING 0x200u      /* DXGI_PRESENT_ALLOW_TEARING */
#define WGL_ACCESS_WRITE_DISCARD_NV_ 0x0002
static const GUID dxp_IID_IDXGIDevice  = {0x54ec77fa,0x1377,0x44e6,{0x8c,0x32,0x88,0xfd,0x5f,0x44,0xc8,0x4c}};
static const GUID dxp_IID_IDXGIDevice1 = {0x77db970f,0x6276,0x48ba,{0xba,0x28,0x07,0x01,0x43,0xb4,0x39,0x2c}};
static const GUID dxp_IID_IDXGIFactory2 = {0x50c83a1c,0xe072,0x4c48,{0x87,0xb0,0x36,0x30,0xfa,0x36,0xa6,0xd0}};
static const GUID dxp_IID_IDXGIFactory5 = {0x7632e1f5,0xee65,0x4dca,{0x87,0xfd,0x84,0xcd,0x75,0xf8,0x83,0x8d}};
static const GUID dxp_IID_ID3D11Texture2D = {0x6f15aaf2,0xd208,0x4e89,{0x9a,0xb4,0x48,0x95,0x35,0xd3,0x4f,0x9c}};
typedef HANDLE (WINAPI *dxo_t)(void *);
typedef BOOL   (WINAPI *dxc_t)(HANDLE);
typedef HANDLE (WINAPI *dxr_t)(HANDLE, void *, GLuint, GLenum, GLenum);
typedef BOOL   (WINAPI *dxu_t)(HANDLE, HANDLE);
typedef BOOL   (WINAPI *dxl_t)(HANDLE, GLint, HANDLE *);
typedef HRESULT (WINAPI *d3dcreate_t)(IDXGIAdapter *, D3D_DRIVER_TYPE, HMODULE, UINT,
                                       const D3D_FEATURE_LEVEL *, UINT, UINT,
                                       ID3D11Device **, D3D_FEATURE_LEVEL *,
                                       ID3D11DeviceContext **);
static struct {
    int state;                          /* 0 untried, 1 working, -1 off */
    ID3D11Device *dev; ID3D11DeviceContext *ctx;
    IDXGISwapChain1 *sc; ID3D11Texture2D *tex;
    HANDLE hdev, hobj;
    GLuint rb, fbo;
    int w, h, tearing, vsync;
    UINT scflags;
    dxo_t open; dxc_t close; dxr_t reg; dxu_t unreg; dxl_t lock, unlock;
} s_dx;

static void dxp_drop_tex(void)
{
    if (s_dx.hobj) { s_dx.unreg(s_dx.hdev, s_dx.hobj); s_dx.hobj = NULL; }
    if (s_dx.tex) { ID3D11Texture2D_Release(s_dx.tex); s_dx.tex = NULL; }
}

static int dxp_make_tex(int w, int h)
{
    D3D11_TEXTURE2D_DESC td;
    memset(&td, 0, sizeof td);
    td.Width = (UINT)w; td.Height = (UINT)h; td.MipLevels = 1; td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM; td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(ID3D11Device_CreateTexture2D(s_dx.dev, &td, NULL, &s_dx.tex)))
        return 0;
    if (!s_dx.rb) glGenRenderbuffers(1, &s_dx.rb);
    if (!s_dx.fbo) glGenFramebuffers(1, &s_dx.fbo);
    s_dx.hobj = s_dx.reg(s_dx.hdev, s_dx.tex, s_dx.rb, GL_RENDERBUFFER, WGL_ACCESS_WRITE_DISCARD_NV_);
    if (!s_dx.hobj)
        return 0;
    if (!s_dx.lock(s_dx.hdev, 1, &s_dx.hobj))
        return 0;
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, s_dx.fbo);
    glFramebufferRenderbuffer(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, s_dx.rb);
    {
        GLenum st = glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER);
        s_dx.unlock(s_dx.hdev, 1, &s_dx.hobj);
        if (st != GL_FRAMEBUFFER_COMPLETE)
            return 0;
    }
    s_dx.w = w; s_dx.h = h;
    return 1;
}

static int dxp_fail(const char *why)
{
    fprintf(stderr, "[GL] DXGI presentation unavailable (%s) -- presenting with SwapBuffers\n", why);
    s_dx.state = -1;
    return 0;
}

static int dxp_init(HWND hwnd, int cw, int ch)
{
    HMODULE gl = GetModuleHandleA("opengl32.dll"), d3d;
    PROC (WINAPI *gp)(LPCSTR) = gl ? (PROC (WINAPI *)(LPCSTR))(void *)GetProcAddress(gl, "wglGetProcAddress") : NULL;
    d3dcreate_t create;
    IDXGIDevice *xd = NULL; IDXGIAdapter *ad = NULL; IDXGIFactory2 *f2 = NULL;
    DXGI_SWAP_CHAIN_DESC1 sd;
    const char *e = getenv("RECOMP_GL_PRESENT");
    /* v109: opt-in. Handing the frame from GL to D3D (wglDXUnlockObjectsNV)
     * waits for GL to finish it, so each present waited out the frame's GPU
     * work -- "present" 4.8 s of every 10 and frames 20+ ms apart (run 108),
     * where SwapBuffers holds 60. RECOMP_GL_PRESENT=dxgi turns it on. */
    if (!(e && !strcmp(e, "dxgi"))) {
        s_dx.state = -1;
        return 0;
    }
    if (!gp)
        return dxp_fail("no wglGetProcAddress");
    s_dx.open = (dxo_t)(void *)gp("wglDXOpenDeviceNV");
    s_dx.close = (dxc_t)(void *)gp("wglDXCloseDeviceNV");
    s_dx.reg = (dxr_t)(void *)gp("wglDXRegisterObjectNV");
    s_dx.unreg = (dxu_t)(void *)gp("wglDXUnregisterObjectNV");
    s_dx.lock = (dxl_t)(void *)gp("wglDXLockObjectsNV");
    s_dx.unlock = (dxl_t)(void *)gp("wglDXUnlockObjectsNV");
    if (!s_dx.open || !s_dx.reg || !s_dx.unreg || !s_dx.lock || !s_dx.unlock)
        return dxp_fail("the driver has no WGL_NV_DX_interop");
    d3d = LoadLibraryA("d3d11.dll");
    create = d3d ? (d3dcreate_t)(void *)GetProcAddress(d3d, "D3D11CreateDevice") : NULL;
    if (!create || FAILED(create(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                 NULL, 0, D3D11_SDK_VERSION, &s_dx.dev, NULL, &s_dx.ctx)))
        return dxp_fail("no D3D11 device");
    if (FAILED(ID3D11Device_QueryInterface(s_dx.dev, &dxp_IID_IDXGIDevice, (void **)&xd))
            || FAILED(IDXGIDevice_GetAdapter(xd, &ad))
            || FAILED(IDXGIAdapter_GetParent(ad, &dxp_IID_IDXGIFactory2, (void **)&f2))) {
        if (ad) IDXGIAdapter_Release(ad);
        if (xd) IDXGIDevice_Release(xd);
        return dxp_fail("no DXGI 1.2 factory");
    }
    {
        IDXGIFactory5 *f5 = NULL;
        BOOL t = FALSE;
        if (SUCCEEDED(IDXGIFactory2_QueryInterface(f2, &dxp_IID_IDXGIFactory5, (void **)&f5))) {
            if (SUCCEEDED(IDXGIFactory5_CheckFeatureSupport(f5, (DXGI_FEATURE)0, &t, sizeof t)) && t)
                s_dx.tearing = 1;
            IDXGIFactory5_Release(f5);
        }
    }
    s_dx.vsync = vsync_want();
    s_dx.scflags = s_dx.tearing ? DXP_TEARING_FLAG : 0;
    memset(&sd, 0, sizeof sd);
    sd.Width = (UINT)cw; sd.Height = (UINT)ch;
    sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = 2;
    sd.Scaling = DXGI_SCALING_STRETCH;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    sd.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    sd.Flags = s_dx.scflags;
    if (FAILED(IDXGIFactory2_CreateSwapChainForHwnd(f2, (IUnknown *)s_dx.dev, hwnd, &sd, NULL, NULL, &s_dx.sc))) {
        IDXGIFactory2_Release(f2); IDXGIAdapter_Release(ad); IDXGIDevice_Release(xd);
        return dxp_fail("CreateSwapChainForHwnd failed");
    }
    IDXGIFactory2_MakeWindowAssociation(f2, hwnd, DXGI_MWA_NO_ALT_ENTER);
    {
        IDXGIDevice1 *d1 = NULL;
        if (SUCCEEDED(ID3D11Device_QueryInterface(s_dx.dev, &dxp_IID_IDXGIDevice1, (void **)&d1))) {
            IDXGIDevice1_SetMaximumFrameLatency(d1, 1);
            IDXGIDevice1_Release(d1);
        }
    }
    IDXGIFactory2_Release(f2); IDXGIAdapter_Release(ad); IDXGIDevice_Release(xd);
    s_dx.hdev = s_dx.open(s_dx.dev);
    if (!s_dx.hdev)
        return dxp_fail("wglDXOpenDeviceNV failed");
    if (!dxp_make_tex(cw, ch))
        return dxp_fail("could not share a D3D11 texture with GL");
    s_dx.state = 1;
    fprintf(stderr, "[GL] frames presented through a DXGI flip-model swap chain (%s%s;"
            " without RECOMP_GL_PRESENT=dxgi it is SwapBuffers)\n",
            s_dx.vsync ? "vsync" : "no vsync",
            !s_dx.vsync ? (s_dx.tearing ? ", tearing allowed" : ", tearing not supported") : "");
    return 1;
}

#endif /* _WIN32 (DXGI) */

#if defined(_WIN32)
/* Present s through DXGI; 0 = not available (caller falls back). */
static int dxp_present(const GlFrame *f, HWND hwnd, int cw, int ch, int dx, int dy, int dw, int dh)
{
    ID3D11Texture2D *bb = NULL;
    if (s_dx.state < 0)
        return 0;
    if (s_dx.state == 0 && !dxp_init(hwnd, cw, ch))
        return 0;
    if (cw != s_dx.w || ch != s_dx.h) {
        dxp_drop_tex();
        if (FAILED(IDXGISwapChain1_ResizeBuffers(s_dx.sc, 0, (UINT)cw, (UINT)ch,
                                                 DXGI_FORMAT_UNKNOWN, s_dx.scflags))
                || !dxp_make_tex(cw, ch)) {
            fprintf(stderr, "[GL] DXGI resize to %dx%d failed\n", cw, ch);
            return 1;                       /* skip this frame */
        }
    }
    if (!s_dx.lock(s_dx.hdev, 1, &s_dx.hobj))
        return 1;
    {
        GLuint fx = rb_present_aa(f->tex, f->resolve ? f->resolve : f->fbo, f->w, f->h);   /* v238 */
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, s_dx.fbo);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, fx ? fx
                         : f->resolve ? f->resolve : f->fbo);
    }
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glViewport(0, 0, cw, ch);
    rbg_bar_color(f->w, f->h);   /* v213 */
    glClear(GL_COLOR_BUFFER_BIT);
    /* D3D's row 0 is the top: flip vertically on the way in */
    glBlitFramebuffer(0, 0, f->w, f->h, dx, dy + dh, dx + dw, dy,
                      GL_COLOR_BUFFER_BIT, GL_LINEAR);
    rbg_row_fill(f->rowk, f->w, f->h, dx, dy + dh, dw, dy);   /* v217b */
    if (s_rb_overlay) s_rb_overlay(cw, ch, 1);   /* v250: D3D's row 0 is the top */
    gq_mark();
    s_dx.unlock(s_dx.hdev, 1, &s_dx.hobj);
    if (SUCCEEDED(IDXGISwapChain1_GetBuffer(s_dx.sc, 0, &dxp_IID_ID3D11Texture2D, (void **)&bb))) {
        ID3D11DeviceContext_CopyResource(s_dx.ctx, (ID3D11Resource *)bb, (ID3D11Resource *)s_dx.tex);
        ID3D11Texture2D_Release(bb);
    }
    s_dx.vsync = vsync_want();
    IDXGISwapChain1_Present(s_dx.sc, s_dx.vsync ? 1 : 0,
                            (!s_dx.vsync && s_dx.tearing) ? DXP_PRESENT_TEARING : 0);
    gw_timing_swap();
    glEnable(GL_SCISSOR_TEST);
    rb_bindings_lost();
    rb_fixed_lost();
    return 1;
}

static struct {
    int state;                 /* 0 untried, 1 working, -1 off */
    HWND hwnd; HDC hdc, own_hdc; HGLRC ctx;
    wgl_make_t make; gdi_swap_t swap;
    BOOL (WINAPI *swapint)(int);
    int vsync;                 /* the swap interval set */
} s_gw;
static int s_gw_tries, s_gw_wait;   /* v147: retries of the window setup */

/* the swap interval of the game window's context, set again when the settings menu changes it */
static void gw_vsync(void)
{
    int want = vsync_want();
    if (want != s_gw.vsync && s_gw.swapint) {
        s_gw.swapint(want);
        s_gw.vsync = want;
        fprintf(stderr, "[GL] v-sync %s\n", want ? "on" : "off");
    }
}

static int gl_window_present_impl(const GlFrame *f)
{
    RECT cr;
    int cw, ch, dw, dh, dx, dy;
    if (s_gw.state < 0)
        return 0;
    /* v108: DXGI first; the window's own GL setup only if that is off */
    if (s_dx.state >= 0) {
        HWND hw = (HWND)window_Hwnd();
        if (!hw)
            return 0;
        if (GetClientRect(hw, &cr)) {
            cw = cr.right - cr.left; ch = cr.bottom - cr.top;
            if (cw <= 0 || ch <= 0)
                return 1;
            xbox_PresentFit(cw, ch, &dw, &dh);   /* v187: 4:3 or widescreen */
            dx = (cw - dw) / 2; dy = (ch - dh) / 2;
            if (dxp_present(f, hw, cw, ch, dx, dy, dw, dh)) {
                if (s_dx.state == 1 && !s_gw.state) {
                    s_gw.state = 2;            /* GL never touches the window */
                    window_GLOwned();
                }
                return 1;
            }
        }
        if (s_dx.state >= 0)
            return 0;
    }
    if (s_gw.state == 2)
        return 0;
    if (s_gw.state == 0 && s_gw_wait > 0) {
        s_gw_wait--;                        /* v147: a retry is due later */
        return 0;
    }
    if (s_gw.state == 0) {
        HMODULE gl = LoadLibraryA("opengl32.dll"), gdi = LoadLibraryA("gdi32.dll");
        wgl_getctx_t getctx = gl ? (wgl_getctx_t)GetProcAddress(gl, "wglGetCurrentContext") : NULL;
        wgl_getdc_t getdc = gl ? (wgl_getdc_t)GetProcAddress(gl, "wglGetCurrentDC") : NULL;
        wgl_proc_t getproc = gl ? (wgl_proc_t)GetProcAddress(gl, "wglGetProcAddress") : NULL;
        gdi_getpf_t getpf = gdi ? (gdi_getpf_t)GetProcAddress(gdi, "GetPixelFormat") : NULL;
        gdi_descpf_t descpf = gdi ? (gdi_descpf_t)GetProcAddress(gdi, "DescribePixelFormat") : NULL;
        gdi_setpf_t setpf = gdi ? (gdi_setpf_t)GetProcAddress(gdi, "SetPixelFormat") : NULL;
        PIXELFORMATDESCRIPTOR pfd;
        int fmt;
        s_gw.make = gl ? (wgl_make_t)GetProcAddress(gl, "wglMakeCurrent") : NULL;
        s_gw.swap = gdi ? (gdi_swap_t)GetProcAddress(gdi, "SwapBuffers") : NULL;
        if (getenv("RECOMP_GL_WINDOW_CPU") || !getctx || !getdc || !getpf || !descpf
                || !setpf || !s_gw.make || !s_gw.swap) {
            s_gw.state = -1;
            return 0;
        }
        s_gw.hwnd = (HWND)window_Hwnd();
        if (!s_gw.hwnd)
            return 0;                       /* window not open yet: next flip */
        s_gw.ctx = getctx();
        s_gw.own_hdc = getdc();
        s_gw.hdc = GetDC(s_gw.hwnd);
        fmt = s_gw.own_hdc ? getpf(s_gw.own_hdc) : 0;
        memset(&pfd, 0, sizeof pfd);
        {
            /* v147: under Proton this failed now and then at startup (run
             * 146b: SetPixelFormat refused, every frame then read back
             * through the CPU, 2-4.6 s in 10). A window that already has
             * another format may still take the context, so that is tried;
             * and a failure is retried a few times, a second apart, before
             * giving up on the GPU path. */
            int wfmt = s_gw.hdc ? getpf(s_gw.hdc) : 0, ok = 1;
            unsigned long err = 0;
            const char *why = NULL;
            if (!s_gw.ctx || !s_gw.hdc || !fmt
                    || !descpf(s_gw.own_hdc, fmt, sizeof pfd, &pfd)
                    || !(pfd.dwFlags & PFD_DOUBLEBUFFER)) {
                ok = 0; why = "no usable format";
            } else if (wfmt != fmt && !setpf(s_gw.hdc, fmt, &pfd)) {
                err = GetLastError();
                if (!wfmt) { ok = 0; why = "SetPixelFormat failed"; }
                /* else: the window has format wfmt; try the context on it */
            }
            if (ok && !s_gw.make(s_gw.hdc, s_gw.ctx)) {
                err = GetLastError();
                s_gw.make(s_gw.own_hdc, s_gw.ctx);
                ok = 0; why = "wglMakeCurrent failed";
            }
            if (!ok) {
                fprintf(stderr, "[GL] cannot draw into the game window yet (%s; format %d,"
                        " window format %d, flags 0x%lX, error %lu)%s\n", why, fmt, wfmt,
                        (unsigned long)pfd.dwFlags, err,
                        s_gw_tries < 9 ? " -- trying again shortly" : " -- frames go through the CPU");
                if (s_gw.hdc) ReleaseDC(s_gw.hwnd, s_gw.hdc);
                s_gw.hdc = NULL;
                if (++s_gw_tries < 10) {
                    s_gw_wait = 60;          /* flips: about a second */
                    return 0;
                }
                s_gw.state = -1;
                return 0;
            }
            if (wfmt && wfmt != fmt)
                fprintf(stderr, "[GL] game window keeps its format %d (the context's is %d)\n",
                        wfmt, fmt);
        }
        {
            typedef BOOL (WINAPI *swapint_t)(int);
            swapint_t si = getproc ? (swapint_t)getproc("wglSwapIntervalEXT") : NULL;
            s_gw.swapint = si;
            s_gw.vsync = vsync_want();
            if (si) si(s_gw.vsync);
        }
        s_gw.make(s_gw.own_hdc, s_gw.ctx);
        s_gw.state = 1;
        window_GLOwned();
        fprintf(stderr, "[GL] frames drawn into the game window on the GPU\n");
    }
    if (!GetClientRect(s_gw.hwnd, &cr))
        return 0;
    cw = cr.right - cr.left; ch = cr.bottom - cr.top;
    if (cw <= 0 || ch <= 0)
        return 1;                           /* minimised: nothing to show */
    xbox_PresentFit(cw, ch, &dw, &dh);   /* v187: 4:3 or widescreen */
    dx = (cw - dw) / 2; dy = (ch - dh) / 2;
    if (!s_gw.make(s_gw.hdc, s_gw.ctx)) {
        s_gw.make(s_gw.own_hdc, s_gw.ctx);
        return 0;
    }
    {
        GLuint fx = rb_present_aa(f->tex, f->resolve ? f->resolve : f->fbo, f->w, f->h);   /* v238 */
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, fx ? fx
                         : f->resolve ? f->resolve : f->fbo);
    }
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glViewport(0, 0, cw, ch);
    rbg_bar_color(f->w, f->h);   /* v213 */
    glClear(GL_COLOR_BUFFER_BIT);
    glBlitFramebuffer(0, 0, f->w, f->h, dx, dy, dx + dw, dy + dh,
                      GL_COLOR_BUFFER_BIT, GL_LINEAR);
    rbg_row_fill(f->rowk, f->w, f->h, dx, dy, dw, dy + dh);   /* v217b */
    if (s_rb_overlay) s_rb_overlay(cw, ch, 0);   /* v250 */
    gq_mark();
    gw_vsync();
    s_gw.swap(s_gw.hdc);
    gw_timing_swap();
    s_gw.make(s_gw.own_hdc, s_gw.ctx);
    /* everything cached about bindings and fixed state is stale now */
    glEnable(GL_SCISSOR_TEST);
    rb_bindings_lost();
    rb_fixed_lost();
    return 1;
}

/* v172: with the GL thread, a frame into the game window once that is set
 * up: the blit and SwapBuffers on the GL thread (queued); the caches of
 * what is bound are dropped here, where they are kept */
typedef struct { GlFrame fr; uint64_t queued; } GwFrame;
/* v172b: how long a finished frame waited in the queue before SwapBuffers --
 * the delay the GL thread adds to what the player sees */
static volatile uint64_t s_gt_lat_sum, s_gt_lat_max, s_gt_lat_n;
static void gw_present_gl(void *arg)
{
    const GwFrame *gf = (const GwFrame *)arg;
    const GlFrame *f = &gf->fr;
    RECT cr;
    int cw, ch, dw, dh, dx, dy;
    if (!GetClientRect(s_gw.hwnd, &cr))
        return;
    cw = cr.right - cr.left; ch = cr.bottom - cr.top;
    if (cw <= 0 || ch <= 0)
        return;                             /* minimised: nothing to show */
    xbox_PresentFit(cw, ch, &dw, &dh);   /* v187: 4:3 or widescreen */
    dx = (cw - dw) / 2; dy = (ch - dh) / 2;
    if (!s_gw.make(s_gw.hdc, s_gw.ctx)) {
        s_gw.make(s_gw.own_hdc, s_gw.ctx);
        return;
    }
    {
        GLuint fx = rb_present_aa(f->tex, f->resolve ? f->resolve : f->fbo, f->w, f->h);   /* v238 */
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, fx ? fx
                         : f->resolve ? f->resolve : f->fbo);
    }
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glViewport(0, 0, cw, ch);
    rbg_bar_color(f->w, f->h);   /* v213 */
    glClear(GL_COLOR_BUFFER_BIT);
    glBlitFramebuffer(0, 0, f->w, f->h, dx, dy, dx + dw, dy + dh,
                      GL_COLOR_BUFFER_BIT, GL_LINEAR);
    rbg_row_fill(f->rowk, f->w, f->h, dx, dy, dw, dy + dh);   /* v224 */
    if (s_rb_overlay) s_rb_overlay(cw, ch, 0);   /* v250 */
    gw_vsync();
    s_gw.swap(s_gw.hdc);
    {
        uint64_t d = TM_NOW() - gf->queued;
        s_gt_lat_sum += d;
        if (d > s_gt_lat_max) s_gt_lat_max = d;
        s_gt_lat_n++;
    }
    gw_timing_swap();
    s_gw.make(s_gw.own_hdc, s_gw.ctx);
    glEnable(GL_SCISSOR_TEST);
}
typedef struct { const GlFrame *f; int r; } GwSync;
static void gw_present_sync(void *arg)
{
    GwSync *a = (GwSync *)arg;
    a->r = gl_window_present_impl(a->f);
}
static int window_present(const GlFrame *fr)
{
    if (s_gt_on && t_gt_mode == 1) {
        if (s_gw.state == 1) {
            GwFrame f;
            f.fr = *fr;
            f.queued = TM_NOW();
            gt_call(gw_present_gl, &f, sizeof f);
            rb_bindings_lost();
            rb_fixed_lost();
            return 1;
        }
        {
            /* setting up (or not possible): all of it there, waited for */
            GwSync a;
            a.f = fr; a.r = 0;
            gt_call_sync(gw_present_sync, &a);
            return a.r;
        }
    }
    return gl_window_present_impl(fr);
}
#else
/* v244: Linux. The context's own SDL window is the game window (shown at
 * the first frame, window.c handles its events); each finished frame
 * is blitted into it, fitted, and swapped -- on the GL thread when that is
 * on, as on Windows. */
typedef struct { GlFrame fr; uint64_t queued; } GwFrame;
static volatile uint64_t s_gt_lat_sum, s_gt_lat_max, s_gt_lat_n;
static int s_sdlw_state;               /* 0 not shown yet, 1 shown */
extern void window_Attach(void *sdl_window);   /* window.c */
extern void window_Pump(void);
static void gw_present_sdl(void *arg)
{
    const GwFrame *gf = (const GwFrame *)arg;
    const GlFrame *f = &gf->fr;
    int cw = 0, ch = 0, dw, dh, dx, dy;
    SDL_GL_GetDrawableSize(s_rb_win, &cw, &ch);
    if (cw <= 0 || ch <= 0)
        return;
    xbox_PresentFit(cw, ch, &dw, &dh);
    dx = (cw - dw) / 2; dy = (ch - dh) / 2;
    {
        GLuint fx = rb_present_aa(f->tex, f->resolve ? f->resolve : f->fbo, f->w, f->h);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
        /* the default framebuffer takes no multisample blit (driver raises
         * INVALID_OPERATION), so under MSAA read the resolve target */
        glBindFramebuffer(GL_READ_FRAMEBUFFER, fx ? fx
                         : f->resolve ? f->resolve : f->fbo);
    }
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glViewport(0, 0, cw, ch);
    rbg_bar_color(f->w, f->h);
    glClear(GL_COLOR_BUFFER_BIT);
    glBlitFramebuffer(0, 0, f->w, f->h, dx, dy, dx + dw, dy + dh,
                      GL_COLOR_BUFFER_BIT, GL_LINEAR);
    rbg_row_fill(f->rowk, f->w, f->h, dx, dy, dw, dy + dh);
    if (s_rb_overlay) s_rb_overlay(cw, ch, 0);   /* v250 */
    gq_mark();
    {
        static int set = -1;               /* the settings menu's v-sync */
        if (set != vsync_want()) { set = vsync_want(); SDL_GL_SetSwapInterval(set); }
    }
    SDL_GL_SwapWindow(s_rb_win);
    {
        uint64_t d = TM_NOW() - gf->queued;
        s_gt_lat_sum += d;
        if (d > s_gt_lat_max) s_gt_lat_max = d;
        s_gt_lat_n++;
    }
    gw_timing_swap();
    glEnable(GL_SCISSOR_TEST);
}
static int window_present(const GlFrame *fr)
{
    GwFrame f;
    if (!s_rb_win)
        return 0;
    if (!s_sdlw_state) {
        s_sdlw_state = 1;
        if (s_gt_on && t_gt_mode == 1)
            glFinish();                    /* the context is the GL thread's now */
        SDL_GL_SetSwapInterval(vsync_want());
        window_Attach(s_rb_win);
        window_GLOwned();
        fprintf(stderr, "[GL] frames drawn into the game window (SDL)\n");
    }
    window_Pump();
    f.fr = *fr;
    f.queued = TM_NOW();
    if (s_gt_on && t_gt_mode == 1)
        gt_call(gw_present_sdl, &f, sizeof f);
    else
        gw_present_sdl(&f);
    rb_bindings_lost();
    rb_fixed_lost();
    return 1;
}
#endif

/* ── render targets and depth buffers ──────────────────────────────────── */

typedef struct { GLuint tex; GLenum target; GLsizei samples; GLenum internalformat;
                 GLsizei w, h; GLboolean fixed; } MsTexCreateArgs;
static void ms_tex_create_cb(void *p)
{
    MsTexCreateArgs *a = (MsTexCreateArgs *)p;
    glBindTexture(a->target, a->tex);
    glTexImage2DMultisample(a->target, a->samples, a->internalformat, a->w, a->h, a->fixed);
}

/* A target: its colour texture (RGBA8, or RGB8 without alpha) and the framebuffer drawn into. With
 * samples > 1 that framebuffer holds a multisampled image instead, and the texture has one of its
 * own (rfbo), which the image is resolved into wherever the picture is read. Handles carry a count,
 * so one given back is never taken for the target made in its place. */
#define RB_TARGETS 64
#define RB_DEPTHS 32
typedef struct {
    RbTargetDesc d;
    uint32_t     handle;                   /* 0: a free entry */
    GLuint       fbo, tex, ms_tex, rfbo;
    uint32_t     depth;                    /* the depth buffer attached (its handle) */
} RbTargetGL;
typedef struct {
    RbDepthDesc d;
    uint32_t    handle;
    GLuint      id;                        /* a renderbuffer, or with samples > 1 a texture */
} RbDepthGL;
static RbTargetGL s_tg[RB_TARGETS];
static RbDepthGL s_dp[RB_DEPTHS];
static uint32_t s_made;                    /* targets and depth buffers made so far */

static RbTargetGL *target_of(uint32_t h)
{
    RbTargetGL *x = &s_tg[(h & 0xFF) % RB_TARGETS];
    return h && x->handle == h ? x : NULL;
}
static RbDepthGL *depth_of(uint32_t h)
{
    RbDepthGL *x = &s_dp[(h & 0xFF) % RB_DEPTHS];
    return h && x->handle == h ? x : NULL;
}
static uint32_t new_handle(uint32_t i) { return (++s_made & 0xFFFFFFu) << 8 | i; }

static void ms_tex_make(GLuint *id, GLenum format, uint32_t w, uint32_t h, uint32_t samples)
{
    MsTexCreateArgs a;
    glGenTextures(1, id);
    a.tex = *id;
    a.target = GL_TEXTURE_2D_MULTISAMPLE;
    a.samples = (GLsizei)samples;
    a.internalformat = format;
    a.w = (GLsizei)w;
    a.h = (GLsizei)h;
    a.fixed = GL_TRUE;
    gt_call_sync(ms_tex_create_cb, &a);
}

/* a framebuffer given back: what was bound for drawing is not known then */
static void fbo_free(GLuint *fbo)
{
    if (!*fbo)
        return;
    if (s_bound_fbo == *fbo)
        s_bound_fbo = (GLuint)-1;
    glDeleteFramebuffers(1, fbo);
    *fbo = 0;
}

uint32_t rb_target_make(const RbTargetDesc *d)
{
    uint32_t i;
    RbTargetGL *x;
    GLenum format = d->alpha ? GL_RGBA8 : GL_RGB8;
    GLuint prev = rb_draw_bound();
    for (i = 0; i < RB_TARGETS && s_tg[i].handle; i++) {}
    if (i == RB_TARGETS)
        return 0;
    x = &s_tg[i];
    memset(x, 0, sizeof *x);
    x->d = *d;
    glGenFramebuffers(1, &x->fbo);
    glGenTextures(1, &x->tex);
    rb_unit_bind(RD_SCRATCH_UNIT, GL_TEXTURE_2D, x->tex); rb_active_unit(RD_SCRATCH_UNIT);
    glTexImage2D(GL_TEXTURE_2D, 0, (GLint)format, (GLsizei)d->w, (GLsizei)d->h, 0, GL_BGRA,
                 GL_UNSIGNED_INT_8_8_8_8_REV, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    if (d->samples > 1) {
        ms_tex_make(&x->ms_tex, format, d->w, d->h, d->samples);
        glGenFramebuffers(1, &x->rfbo);
        rb_bind_draw(x->rfbo);
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, x->tex, 0);
        rb_bind_draw(x->fbo);
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                               GL_TEXTURE_2D_MULTISAMPLE, x->ms_tex, 0);
    } else {
        rb_bind_draw(x->fbo);
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, x->tex, 0);
    }
    rb_bind_draw(prev == (GLuint)-1 ? 0 : prev);
    return x->handle = new_handle(i);
}

void rb_target_free(uint32_t target)
{
    RbTargetGL *x = target_of(target);
    if (!x)
        return;
    fbo_free(&x->fbo);
    fbo_free(&x->rfbo);
    if (x->ms_tex)
        tex_name_free(x->ms_tex);
    tex_name_free(x->tex);
    x->handle = 0;
}

/* a depth buffer onto the framebuffer bound for drawing (NULL: none) */
static void depth_attach(const RbDepthGL *z)
{
    if (z && z->d.samples > 1)
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT,
                               GL_TEXTURE_2D_MULTISAMPLE, z->id, 0);
    else
        glFramebufferRenderbuffer(GL_DRAW_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT,
                                  GL_RENDERBUFFER, z ? z->id : 0);
}

/* D24S8, or D32F S8 with float32 */
uint32_t rb_depth_make(const RbDepthDesc *d)
{
    uint32_t i;
    RbDepthGL *z;
    GLenum format = d->float32 ? GL_DEPTH32F_STENCIL8 : GL_DEPTH24_STENCIL8;
    GLuint tmp, prev = rb_draw_bound();
    for (i = 0; i < RB_DEPTHS && s_dp[i].handle; i++) {}
    if (i == RB_DEPTHS)
        return 0;
    z = &s_dp[i];
    memset(z, 0, sizeof *z);
    z->d = *d;
    if (d->samples > 1) {
        ms_tex_make(&z->id, format, d->w, d->h, d->samples);
    } else {
        glGenRenderbuffers(1, &z->id);
        glBindRenderbuffer(GL_RENDERBUFFER, z->id);
        glRenderbufferStorage(GL_RENDERBUFFER, format, (GLsizei)d->w, (GLsizei)d->h);
    }
    /* cleared through a framebuffer of its own */
    glGenFramebuffers(1, &tmp);
    rb_bind_draw(tmp);
    depth_attach(z);
    glDisable(GL_SCISSOR_TEST);
    glDepthMask(GL_TRUE);
    glStencilMask(0xFF);
    glClearDepth(d->clear);
    glClearStencil(0);
    glClear(GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    glEnable(GL_SCISSOR_TEST);
    fbo_free(&tmp);
    rb_fixed_lost();                       /* depth and stencil masks changed */
    rb_bind_draw(prev == (GLuint)-1 ? 0 : prev);
    return z->handle = new_handle(i);
}

/* (not one of the calls the GL thread forwards) */
static void rbo_free_run(void *a) { glad_glDeleteRenderbuffers(1, (const GLuint *)a); }
void rb_depth_free(uint32_t depth)
{
    RbDepthGL *z = depth_of(depth);
    if (!z)
        return;
    if (z->d.samples > 1)
        tex_name_free(z->id);
    else
        gt_call(rbo_free_run, &z->id, sizeof z->id);
    z->handle = 0;
}

void rb_pass(uint32_t target, uint32_t depth)
{
    RbTargetGL *x = target_of(target);
    if (!x)
        return;
    rb_bind_draw(x->fbo);
    if (x->depth != depth) {
        depth_attach(depth_of(depth));
        x->depth = depth;
        if (!s_gt_on) {                    /* asking waits for the GL thread */
            static int said;
            GLenum fs = glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER);
            if (fs != GL_FRAMEBUFFER_COMPLETE && said++ < 4)
                fprintf(stderr, "[GL] a %ux%u target can't be drawn into: 0x%X\n", x->d.w, x->d.h, fs);
        }
    }
    rb_viewport((int)x->d.w, (int)x->d.h);
}

void rb_clear(const int r[4], const RbClear *c)
{
    GLbitfield bits = 0;
    if (c->color) {
        glClearColor(c->rgba[0], c->rgba[1], c->rgba[2], c->rgba[3]);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, c->alpha ? GL_TRUE : GL_FALSE);
        bits |= GL_COLOR_BUFFER_BIT;
    }
    if (c->depth) {
        glDepthMask(GL_TRUE);
        glClearDepth(c->z);
        bits |= GL_DEPTH_BUFFER_BIT;
    }
    if (c->stencil) {
        glStencilMask(0xFF);
        glClearStencil((GLint)c->sval);
        bits |= GL_STENCIL_BUFFER_BIT;
    }
    if (!bits)
        return;
    rb_scissor(r[0], r[1], r[2], r[3]);    /* the draws after set their own (rb_scissor) */
    glClear(bits);
    rb_fixed_lost();                       /* masks changed above */
}

/* ── targets: written, read, resolved ──────────────────────────────────── */

static GLuint s_dn_fbo, s_dn_rb, s_up_fbo, s_up_tex;
static uint32_t s_dn_w, s_dn_h, s_up_w, s_up_h;

/* the framebuffer to read a target's picture from: its own, or resolved into its texture's */
static GLuint target_read_fbo(const RbTargetGL *x)
{
    GLuint prev = rb_draw_bound();
    GLsizei w = (GLsizei)x->d.w, h = (GLsizei)x->d.h;
    if (x->d.samples <= 1)
        return x->fbo;
    rb_bind_draw(x->rfbo);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, x->fbo);
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glEnable(GL_SCISSOR_TEST);
    rb_fixed_lost();
    rb_bind_draw(prev == (GLuint)-1 ? 0 : prev);
    return x->rfbo;
}

/* the same at gw x gh: a scaled copy when that isn't its size */
static GLuint target_read_fbo_at(const RbTargetGL *x, int gw, int gh)
{
    uint32_t w = (uint32_t)gw, h = (uint32_t)gh;
    GLuint src = target_read_fbo(x);
    if (w == x->d.w && h == x->d.h)
        return src;
    if (!s_dn_fbo) {
        glGenFramebuffers(1, &s_dn_fbo);
        glGenRenderbuffers(1, &s_dn_rb);
    }
    if (s_dn_w != w || s_dn_h != h) {
        GLuint prev = rb_draw_bound();
        glBindRenderbuffer(GL_RENDERBUFFER, s_dn_rb);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, (GLsizei)w, (GLsizei)h);
        rb_bind_draw(s_dn_fbo);
        glFramebufferRenderbuffer(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                  GL_RENDERBUFFER, s_dn_rb);
        rb_bind_draw(prev == (GLuint)-1 ? 0 : prev);
        s_dn_w = w; s_dn_h = h;
    }
    rb_copy_target(src, (int)x->d.w, (int)x->d.h, s_dn_fbo, gw, gh, GL_LINEAR);
    return s_dn_fbo;
}

/* straight into its texture, or scaled up through a staging one; with samples > 1 into its
 * multisampled image through a draw (a single to multi glBlitFramebuffer is invalid) */
void rb_target_write(uint32_t target, int gw, int gh, const uint32_t *px)
{
    RbTargetGL *x = target_of(target);
    int sw, sh;
    if (!x)
        return;
    sw = (int)x->d.w; sh = (int)x->d.h;
    if (sw == gw && sh == gh) {
        rb_unit_bind(RD_SCRATCH_UNIT, GL_TEXTURE_2D, x->tex); rb_active_unit(RD_SCRATCH_UNIT);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, (GLsizei)gw, (GLsizei)gh,
                        GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, px);
        if (x->d.samples > 1)
            rb_ms_upscale(x->tex, x->fbo, sw, sh);
        return;
    }
    if (!s_up_fbo) {
        glGenFramebuffers(1, &s_up_fbo);
        glGenTextures(1, &s_up_tex);
    }
    rb_unit_bind(RD_SCRATCH_UNIT, GL_TEXTURE_2D, s_up_tex); rb_active_unit(RD_SCRATCH_UNIT);
    if (s_up_w != (uint32_t)gw || s_up_h != (uint32_t)gh) {
        GLuint prev = rb_draw_bound();
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, (GLsizei)gw, (GLsizei)gh, 0,
                     GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, px);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        rb_bind_draw(s_up_fbo);
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                               GL_TEXTURE_2D, s_up_tex, 0);
        rb_bind_draw(prev == (GLuint)-1 ? 0 : prev);
        s_up_w = (uint32_t)gw; s_up_h = (uint32_t)gh;
    } else {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, (GLsizei)gw, (GLsizei)gh,
                        GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, px);
    }
    if (x->d.samples > 1)
        rb_ms_upscale(s_up_tex, x->fbo, sw, sh);     /* its LINEAR sampler does the upscale */
    else
        rb_copy_target(s_up_fbo, gw, gh, x->fbo, sw, sh, GL_LINEAR);
}

void rb_target_read(uint32_t target, int w, int h, uint32_t *px)
{
    const RbTargetGL *x = target_of(target);
    if (!x)
        return;
    glBindFramebuffer(GL_READ_FRAMEBUFFER, target_read_fbo_at(x, w, h));
    glReadPixels(0, 0, (GLsizei)w, (GLsizei)h, GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, px);
}

/* through a pixel-pack buffer */
static GLuint s_rd_buf;
static size_t s_rd_room, s_rd_bytes;
void rb_read_start(uint32_t target, int w, int h)
{
    const RbTargetGL *x = target_of(target);
    GLuint src;
    s_rd_bytes = 0;
    if (!x)
        return;
    src = target_read_fbo_at(x, w, h);
    s_rd_bytes = (size_t)w * (size_t)h * 4;
    if (!s_rd_buf)
        glGenBuffers(1, &s_rd_buf);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, s_rd_buf);
    if (s_rd_room < s_rd_bytes) {
        glBufferData(GL_PIXEL_PACK_BUFFER, (GLsizeiptr)s_rd_bytes, NULL, GL_STREAM_READ);
        s_rd_room = s_rd_bytes;
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, src);
    glReadPixels(0, 0, (GLsizei)w, (GLsizei)h, GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, (void *)0);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
}
const uint32_t *rb_read_map(void)
{
    const uint32_t *px;
    if (!s_rd_bytes)
        return NULL;
    glBindBuffer(GL_PIXEL_PACK_BUFFER, s_rd_buf);
    px = (const uint32_t *)glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, (GLsizeiptr)s_rd_bytes, GL_MAP_READ_BIT);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    if (!px)
        s_rd_bytes = 0;
    return px;
}
void rb_read_done(void)
{
    if (!s_rd_bytes)
        return;
    glBindBuffer(GL_PIXEL_PACK_BUFFER, s_rd_buf);
    glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    s_rd_bytes = 0;
}

/* through a copy of the picture, single-sampled, in a target of its own */
void rb_target_boost(uint32_t target, float strength, float t, float cx, float cy)
{
    static uint32_t tmp;
    const RbTargetGL *x = target_of(target), *c = target_of(tmp);
    RbTargetDesc d;
    BoostArgs a;
    if (!x)
        return;
    d = x->d;
    d.samples = 1;
    if (!c || memcmp(&c->d, &d, sizeof d)) {
        rb_target_free(tmp);
        tmp = rb_target_make(&d);
        if (!(c = target_of(tmp)))
            return;
    }
    a.dst_fbo = x->fbo; a.tmp_fbo = c->fbo; a.tmp_tex = c->tex;
    a.w = (int)d.w; a.h = (int)d.h; a.s = strength; a.t = t; a.cx = cx; a.cy = cy;
    gt_call_sync(boost_run, &a);
}

int rb_window_present(uint32_t target, double rowk)
{
    const RbTargetGL *x = target_of(target);
    GlFrame f;
    if (!x)
        return 0;
    f.fbo = x->fbo;
    f.tex = x->tex;
    f.resolve = x->d.samples > 1 ? target_read_fbo(x) : 0;
    f.w = (int)x->d.w; f.h = (int)x->d.h;
    f.rowk = rowk;
    return window_present(&f);
}

/* ── textures and samplers ─────────────────────────────────────────────────
 * A texture is a name and its shape here; OpenGL takes the shape with each level written. Written
 * and copied into on the scratch unit, so the stages' bindings stay as they are. */
#define RB_TEXTURES 2048
typedef struct {
    RbTexDesc d;
    GLuint    id;          /* 0: a free entry */
    int       stored;      /* level 0 has storage */
} RbTexGL;
static RbTexGL s_tx[RB_TEXTURES];              /* handle: index + 1 */

static RbTexGL *tex_of(uint32_t tex)
{
    return tex && tex <= RB_TEXTURES && s_tx[tex - 1].id ? &s_tx[tex - 1] : NULL;
}
static GLenum tex_kind(const RbTexGL *x) { return x->d.cube ? GL_TEXTURE_CUBE_MAP : GL_TEXTURE_2D; }
static GLenum tex_dxt(uint32_t f)
{
    return f == RB_TF_DXT1 ? GL_COMPRESSED_RGBA_S3TC_DXT1_EXT
         : f == RB_TF_DXT3 ? GL_COMPRESSED_RGBA_S3TC_DXT3_EXT
         : f == RB_TF_DXT5 ? GL_COMPRESSED_RGBA_S3TC_DXT5_EXT : 0;
}
static void tex_scratch(const RbTexGL *x)
{
    rb_unit_bind(RD_SCRATCH_UNIT, tex_kind(x), x->id);
    rb_active_unit(RD_SCRATCH_UNIT);
}

uint32_t rb_tex_make(const RbTexDesc *d)
{
    static uint32_t next;
    uint32_t n;
    for (n = 0; n < RB_TEXTURES; n++) {
        RbTexGL *x = &s_tx[next];
        uint32_t tex = ++next;
        if (next == RB_TEXTURES) next = 0;
        if (x->id)
            continue;
        glGenTextures(1, &x->id);
        if (!x->id)
            return 0;
        x->d = *d;
        x->stored = 0;
        tex_scratch(x);
        glTexParameteri(tex_kind(x), GL_TEXTURE_MAX_LEVEL, (GLint)d->levels - 1);
        if (d->format == RB_TF_BGRX8)
            glTexParameteri(tex_kind(x), GL_TEXTURE_SWIZZLE_A, GL_ONE);
        return tex;
    }
    return 0;
}

void rb_tex_free(uint32_t tex)
{
    RbTexGL *x = tex_of(tex);
    if (!x)
        return;
    tex_name_free(x->id);
    x->id = 0;
}

int rb_tex_write(uint32_t tex, int face, int level, uint32_t size, const void *data)
{
    /* v172: asking for errors waits for the GL thread; once 16 textures went through without one,
     * the format is taken as good */
    static int dxt_good;
    RbTexGL *x = tex_of(tex);
    GLenum c, at;
    GLsizei w, h;
    if (!x)
        return 0;
    w = (GLsizei)(x->d.w >> level); h = (GLsizei)(x->d.h >> level);
    if (!w) w = 1;
    if (!h) h = 1;
    at = x->d.cube ? GL_TEXTURE_CUBE_MAP_POSITIVE_X + (GLenum)face : GL_TEXTURE_2D;
    tex_scratch(x);
    if (!level)
        x->stored = 1;
    if ((c = tex_dxt(x->d.format)) != 0) {
        int check = !rb_threaded() || dxt_good < 16, q = 8;
        while (check && q-- && glGetError() != GL_NO_ERROR) {}
        glCompressedTexImage2D(at, level, c, w, h, 0, (GLsizei)size, data);
        if (check && glGetError() != GL_NO_ERROR)
            return 0;
        if (check && !level)
            dxt_good++;
        return 1;
    }
    glTexImage2D(at, level, GL_RGBA8, w, h, 0, GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, data);
    return 1;
}

void rb_tex_mips(uint32_t tex)
{
    RbTexGL *x = tex_of(tex);
    if (!x)
        return;
    tex_scratch(x);
    glGenerateMipmap(tex_kind(x));
}

void rb_tex_from_target(uint32_t tex, uint32_t target, int sw, int sh)
{
    static GLuint s_copy_fbo;
    RbTexGL *x = tex_of(tex);
    const RbTargetGL *g = target_of(target);
    GLuint prev = rb_draw_bound(), src;
    int w, h;
    if (!x || !g)
        return;
    src = target_read_fbo_at(g, sw, sh);
    w = (int)x->d.w; h = (int)x->d.h;
    if (!s_copy_fbo)
        glGenFramebuffers(1, &s_copy_fbo);
    if (!x->stored) {
        tex_scratch(x);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, (GLsizei)w, (GLsizei)h,
                     0, GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, NULL);
        x->stored = 1;
    }
    rb_bind_draw(s_copy_fbo);
    glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, x->id, 0);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, src);
    glDisable(GL_SCISSOR_TEST);             /* v172: as blit_fb */
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    /* flipped: a target's rows run bottom-up, a texture's top-down */
    glBlitFramebuffer(0, sh - h, w, sh, 0, h, w, 0, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glEnable(GL_SCISSOR_TEST);
    rb_fixed_lost();
    rb_bind_draw(prev == (GLuint)-1 ? 0 : prev);
}

/* A sampler's handle is its description packed (15 bits), plus one; the object behind it is made
 * on the GL thread at its first bind. The passes that draw on the stages' units (anti-aliasing, the
 * MSAA upscale, the boost effect, the menus) put back the samplers they found. */
static GLuint s_samp[1 << 15];                 /* the GL thread's */
static uint32_t s_unit_samp[RB_TS_N];

uint32_t rb_sampler(const RbSamplerDesc *d)
{
    uint32_t an = d->aniso < 1 ? 1 : d->aniso > 16 ? 16 : d->aniso;
    return 1u + ((d->mag & 1u) | (d->min & 1u) << 1 | (d->mip & 3u) << 2 | (d->addr_u & 3u) << 4
                 | (d->addr_v & 3u) << 6 | (d->addr_w & 3u) << 8 | (an - 1u) << 10);
}

typedef struct { GLuint unit; uint32_t samp; } SampBind;
static void samp_bind_run(void *a)
{
    static const GLint wrap[4] = {GL_REPEAT, GL_MIRRORED_REPEAT, GL_CLAMP_TO_EDGE, GL_CLAMP_TO_EDGE};
    static const GLint mins[4][2] = {
        {GL_NEAREST, GL_LINEAR},
        {GL_NEAREST_MIPMAP_NEAREST, GL_LINEAR_MIPMAP_NEAREST},
        {GL_NEAREST_MIPMAP_LINEAR, GL_LINEAR_MIPMAP_LINEAR},
        {GL_NEAREST, GL_LINEAR}
    };
    const SampBind *b = (const SampBind *)a;
    uint32_t k = b->samp - 1u;
    GLuint *s = &s_samp[k];
    if (!*s) {
        glad_glGenSamplers(1, s);
        glad_glSamplerParameteri(*s, GL_TEXTURE_MAG_FILTER, k & 1 ? GL_LINEAR : GL_NEAREST);
        glad_glSamplerParameteri(*s, GL_TEXTURE_MIN_FILTER, mins[k >> 2 & 3][k >> 1 & 1]);
        glad_glSamplerParameteri(*s, GL_TEXTURE_WRAP_S, wrap[k >> 4 & 3]);
        glad_glSamplerParameteri(*s, GL_TEXTURE_WRAP_T, wrap[k >> 6 & 3]);
        glad_glSamplerParameteri(*s, GL_TEXTURE_WRAP_R, wrap[k >> 8 & 3]);
        if (k >> 10)
            glad_glSamplerParameteri(*s, GL_TEXTURE_MAX_ANISOTROPY, (GLint)(k >> 10) + 1);
    }
    glad_glBindSampler(b->unit, *s);
}

void rb_tex_bind(int slot, uint32_t tex, uint32_t sampler)
{
    const RbTexGL *x = tex_of(tex);
    rb_unit_bind(slot, slot >= RB_TS_CUBE ? GL_TEXTURE_CUBE_MAP : GL_TEXTURE_2D, x ? x->id : 0);
    if (sampler && sampler <= 1u << 15 && s_unit_samp[slot] != sampler) {
        SampBind b;
        b.unit = (GLuint)slot; b.samp = sampler;
        gt_call(samp_bind_run, &b, sizeof b);
        s_unit_samp[slot] = sampler;
    }
}

/* ── buffers, fences, vertex layouts, draws ───────────────────────────── */

/* With ARB_buffer_storage a buffer is mapped once, persistently and coherently (v117): a write is a
 * memcpy, where glBufferSubData was a driver copy and its bookkeeping, 100-130 thousand of them a
 * second in play. Without it (or RECOMP_GL_PERSIST=0) the memory is ours and rb_buf_written sends
 * it. Made and filled through the copy binding, which no draw reads. */
#define RB_BUFS 16
typedef struct { GLuint id; uint8_t *mem; } RbBufGL;
static RbBufGL s_bf[RB_BUFS];              /* handle: index + 1 */
static unsigned s_bfs;
static RbCaps s_rb_caps;

static GLuint buf_id(uint32_t b) { return b && b <= s_bfs ? s_bf[b - 1].id : 0; }

void *rb_buf_make(int kind, size_t size, uint32_t *buf)
{
    const GLbitfield f = GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT;
    RbBufGL *b;
    static int said;
    (void)kind;                            /* OpenGL's buffers are for anything */
    *buf = 0;
    if (s_bfs >= RB_BUFS)
        return NULL;
    b = &s_bf[s_bfs];
    glGenBuffers(1, &b->id);
    glBindBuffer(GL_COPY_WRITE_BUFFER, b->id);
    if (s_rb_caps.shared_buffers) {
        glBufferStorage(GL_COPY_WRITE_BUFFER, (GLsizeiptr)size, NULL, f);
        b->mem = (uint8_t *)glMapBufferRange(GL_COPY_WRITE_BUFFER, 0, (GLsizeiptr)size, f);
        if (!b->mem && !s_bfs) {           /* the driver won't after all: storage is for good, so anew */
            glDeleteBuffers(1, &b->id);
            glGenBuffers(1, &b->id);
            glBindBuffer(GL_COPY_WRITE_BUFFER, b->id);
            s_rb_caps.shared_buffers = 0;
        }
    }
    if (!s_rb_caps.shared_buffers) {
        glBufferData(GL_COPY_WRITE_BUFFER, (GLsizeiptr)size, NULL, GL_DYNAMIC_DRAW);
        b->mem = (uint8_t *)malloc(size);
    }
    glBindBuffer(GL_COPY_WRITE_BUFFER, 0);
    if (!said++)
        fprintf(stderr, "[GL] vertex, index and constant data: %s\n", s_rb_caps.shared_buffers
                ? "persistent mapped rings (RECOMP_GL_PERSIST=0 for glBufferSubData)"
                : "glBufferSubData");
    if (!b->mem)
        return NULL;
    *buf = ++s_bfs;
    return b->mem;
}

void rb_buf_written(uint32_t buf, intptr_t off, intptr_t size)
{
    if (s_rb_caps.shared_buffers || !buf_id(buf))
        return;
    glBindBuffer(GL_COPY_WRITE_BUFFER, buf_id(buf));
    glBufferSubData(GL_COPY_WRITE_BUFFER, (GLintptr)off, (GLsizeiptr)size, s_bf[buf - 1].mem + off);
}

void *rb_fence(void) { return (void *)glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0); }
int rb_fence_wait(void *f, uint64_t ns)
{
    return glClientWaitSync((GLsync)f, GL_SYNC_FLUSH_COMMANDS_BIT, ns) != GL_TIMEOUT_EXPIRED;
}
void rb_fence_free(void *f) { glDeleteSync((GLsync)f); }
void rb_wait_idle(void) { glFinish(); }

static int s_attrib_binding;               /* vertex formats apart from buffers (VAB and multi bind) */
static GLuint s_va_bound;                  /* the vertex array object in use */
static uint32_t s_const_ok;                /* the inputs whose current value s_const holds */
static float s_const[16][4];

/* Vertex layouts. With vertex attribute binding (GL 4.3 / ARB_vertex_attrib_binding and multi
 * bind) each layout gets a vertex array object of its own, its formats set once: changing layout
 * is one glBindVertexArray and moving its streams one glBindVertexBuffers (v171's cache, moved
 * here). Without it, or past its limits (a stride over 2048, an offset over 2047), one shared
 * object takes pointers at each bind. A constant input is GL's current value for the location,
 * sent when it differs from what was last sent (an array drawn on a location leaves it unknown). */
#define RB_LAYOUTS 4096
typedef struct {
    RbLayoutDesc d;
    uint32_t     hash, en, vbuf, ibuf;
    GLuint       vao;
    int          own, offs_ok;
    GLintptr     off[16];
} RbLayoutGL;
static RbLayoutGL s_lay[RB_LAYOUTS];
static uint32_t s_lay_hash[RB_LAYOUTS];
static unsigned s_lays;
static GLuint s_va_shared;
static uint32_t s_shared_en, s_shared_key;   /* the shared object's enabled inputs, last layout */
static GLintptr s_shared_off[16];
static GLuint s_shared_vbuf, s_shared_ibuf;

static GLenum vt_gl(uint8_t t, int *size, GLboolean *norm)
{
    switch (t) {
    case RB_VT_BGRA8:  *size = GL_BGRA; *norm = GL_TRUE; return GL_UNSIGNED_BYTE;
    case RB_VT_FLOAT:  *norm = GL_FALSE; return GL_FLOAT;
    case RB_VT_UNORM8: *norm = GL_TRUE; return GL_UNSIGNED_BYTE;
    default:           *norm = GL_FALSE; return GL_SHORT;
    }
}

uint32_t rb_layout(const RbLayoutDesc *d)
{
    const uint8_t *p = (const uint8_t *)d;
    uint32_t h = 2166136261u, i, n;
    size_t b;
    for (b = 0; b < sizeof *d; b++)
        h = (h ^ p[b]) * 16777619u;
    if (!h) h = 1;
    i = h & (RB_LAYOUTS - 1);
    for (n = 0; n < RB_LAYOUTS; n++, i = (i + 1) & (RB_LAYOUTS - 1)) {
        if (!s_lay_hash[i]) {
            RbLayoutGL *L = &s_lay[i];
            uint32_t k;
            if (s_lays >= RB_LAYOUTS * 3 / 4) {
                static int said;
                if (!said++)
                    fprintf(stderr, "[GL] vertex layouts: table full (%u)\n", s_lays);
                return 0;                          /* the draw is skipped */
            }
            memset(L, 0, sizeof *L);
            L->d = *d;
            L->hash = h;
            L->own = s_attrib_binding && d->nattr <= 16 && d->nstream >= 1 && d->nstream <= 16;
            for (k = 0; k < d->nstream && L->own; k++)
                if (!d->stride[k] || d->stride[k] > 2048)
                    L->own = 0;
            for (k = 0; k < d->nattr; k++) {
                if (d->a[k].type == RB_VT_CONST)
                    continue;
                L->en |= 1u << (d->a[k].loc & 15);
                if (d->a[k].offset > 2047 || d->a[k].stream >= d->nstream)
                    L->own = 0;
            }
            s_lay_hash[i] = h;
            s_lays++;
            return i + 1;
        }
        if (s_lay_hash[i] == h && !memcmp(&s_lay[i].d, d, sizeof *d))
            return i + 1;
    }
    return 0;
}

void rb_bind_vertex(uint32_t layout, uint32_t vb, const intptr_t *offset, uint32_t ib,
                    const float (*cval)[4])
{
    const GLuint vbuf = buf_id(vb), ibuf = buf_id(ib);
    RbLayoutGL *L;
    const RbLayoutDesc *d;
    uint32_t k, en;
    if (!layout || layout > RB_LAYOUTS || !s_lay_hash[layout - 1])
        return;
    L = &s_lay[layout - 1];
    d = &L->d;
    en = L->en;
    if (L->own) {
        GLuint bufs[16];
        GLsizei strs[16];
        if (!L->vao) {
            glGenVertexArrays(1, &L->vao);
            glBindVertexArray(L->vao);
            for (k = 0; k < d->nattr; k++) {
                const RbVertexAttr *a = &d->a[k];
                int size = a->size;
                GLboolean norm;
                GLenum type;
                if (a->type == RB_VT_CONST)
                    continue;
                type = vt_gl(a->type, &size, &norm);
                glVertexAttribFormat(a->loc, size, type, norm, a->offset);
                glVertexAttribBinding(a->loc, a->stream);
                glEnableVertexAttribArray(a->loc);
            }
            L->ibuf = 0;
            L->offs_ok = 0;
        } else if (s_va_bound != L->vao) {
            glBindVertexArray(L->vao);
        }
        s_va_bound = L->vao;
        if (L->ibuf != ibuf) {
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibuf);
            L->ibuf = ibuf;
        }
        if (!L->offs_ok || L->vbuf != vbuf || memcmp(L->off, offset, d->nstream * sizeof *L->off)) {
            for (k = 0; k < d->nstream; k++) {
                bufs[k] = vbuf;
                strs[k] = (GLsizei)d->stride[k];
                L->off[k] = (GLintptr)offset[k];
            }
            glBindVertexBuffers(0, (GLsizei)d->nstream, bufs, L->off, strs);
            L->vbuf = vbuf;
            L->offs_ok = 1;
        }
    } else {
        if (!s_va_shared) {
            glGenVertexArrays(1, &s_va_shared);
            s_shared_en = 0;
            s_shared_key = 0;
            s_shared_ibuf = 0;
        }
        if (s_va_bound != s_va_shared)
            glBindVertexArray(s_va_shared);
        s_va_bound = s_va_shared;
        if (s_shared_ibuf != ibuf) {
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibuf);
            s_shared_ibuf = ibuf;
        }
        if (s_shared_key != layout || s_shared_vbuf != vbuf
                || memcmp(s_shared_off, offset, d->nstream * sizeof *s_shared_off)) {
            glBindBuffer(GL_ARRAY_BUFFER, vbuf);
            for (k = 0; k < d->nattr; k++) {
                const RbVertexAttr *a = &d->a[k];
                int size = a->size;
                GLboolean norm;
                GLenum type;
                if (a->type == RB_VT_CONST)
                    continue;
                type = vt_gl(a->type, &size, &norm);
                glVertexAttribPointer(a->loc, size, type, norm, (GLsizei)d->stride[a->stream],
                                      (const void *)(uintptr_t)(offset[a->stream] + a->offset));
            }
            for (k = 0; k < 16; k++) {
                uint32_t bit = 1u << k;
                if ((en & bit) && !(s_shared_en & bit)) glEnableVertexAttribArray(k);
                else if (!(en & bit) && (s_shared_en & bit)) glDisableVertexAttribArray(k);
            }
            s_shared_en = en;
            s_shared_key = layout;
            s_shared_vbuf = vbuf;
            memcpy(s_shared_off, offset, d->nstream * sizeof *s_shared_off);
        }
    }
    s_const_ok &= ~en;                      /* drawn from arrays: their current values unknown */
    for (k = 0; k < d->nattr; k++) {
        const RbVertexAttr *a = &d->a[k];
        uint32_t loc = a->loc & 15u;
        if (a->type != RB_VT_CONST || !cval)
            continue;
        if (!(s_const_ok & (1u << loc)) || memcmp(s_const[loc], cval[k], sizeof s_const[loc])) {
            glVertexAttrib4fv(loc, cval[k]);
            memcpy(s_const[loc], cval[k], sizeof s_const[loc]);
            s_const_ok |= 1u << loc;
        }
    }
}
void rb_draw(uint32_t count, uint32_t first, int32_t base)
{
    static int checks;
    glDrawElementsBaseVertex(GL_TRIANGLES, (GLsizei)count, GL_UNSIGNED_INT,
                             (const void *)((uintptr_t)first * 4), base);
    if (checks < 8) {                      /* the first few only: asking waits for the GL thread */
        GLenum e = glGetError();
        checks++;
        if (e != GL_NO_ERROR)
            fprintf(stderr, "[GL] error 0x%X after draw %d\n", e, checks);
    }
}

/* ── occlusion queries (samples passed) ───────────────────────────────── */
void rb_query_new(int n, uint32_t *ids) { glGenQueries(n, ids); }
void rb_query_begin(uint32_t id) { glBeginQuery(GL_SAMPLES_PASSED, id); }
void rb_query_end(void) { glEndQuery(GL_SAMPLES_PASSED); }
void rb_query_result(uint32_t id, uint32_t *v) { glGetQueryObjectuiv(id, GL_QUERY_RESULT, v); }   /* waits */

/* ── start-up (moved from the renderer's init_gl) ─────────────────────────── */

static SDL_GLContext s_rb_ctx;

int rb_init(void)
{
    GLint v;
    SDL_SetMainReady();
    if (SDL_InitSubSystem(SDL_INIT_VIDEO) != 0) {
        fprintf(stderr, "[GL] SDL video init failed: %s -- software renderer\n",
                SDL_GetError());
        return 0;
    }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    /* v88: double-buffered, so the context can present into the game's
     * window with SwapBuffers (rb_window_present); rendering itself still
     * goes to framebuffer objects. */
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    /* Rendering goes to framebuffer objects, so the window is only there to
     * own the context and never needs to be seen. */
    s_rb_win = SDL_CreateWindow("JSRF GL", 0, 0, 16, 16,
                                SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
    if (!s_rb_win) {
        fprintf(stderr, "[GL] no window for a context: %s -- software renderer\n",
                SDL_GetError());
        return 0;
    }
    s_rb_ctx = SDL_GL_CreateContext(s_rb_win);
    if (!s_rb_ctx) {
        fprintf(stderr, "[GL] OpenGL 3.3 core context failed: %s -- software renderer\n",
                SDL_GetError());
        return 0;
    }
    if (!gladLoadGL((GLADloadfunc)SDL_GL_GetProcAddress)) {
        fprintf(stderr, "[GL] could not load GL functions -- software renderer\n");
        return 0;
    }
    s_rb_caps.version  = (const char *)glGetString(GL_VERSION);
    s_rb_caps.renderer = (const char *)glGetString(GL_RENDERER);
    s_rb_caps.vendor   = (const char *)glGetString(GL_VENDOR);
    v = 0; glGetIntegerv(GL_MAX_RENDERBUFFER_SIZE, &v);          s_rb_caps.max_target = v;
    v = 0; glGetIntegerv(GL_MAX_SAMPLES, &v);                    s_rb_caps.max_samples = v;
    {
        const char *e = getenv("RECOMP_GL_PERSIST");
        s_rb_caps.shared_buffers = GLAD_GL_ARB_buffer_storage && glad_glBufferStorage && !(e && e[0] == '0');
    }
    v = 256; glGetIntegerv(GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT, &v);   s_rb_caps.cbuf_align = v > 0 ? v : 256;
    s_rb_caps.dxt = GLAD_GL_EXT_texture_compression_s3tc;
    if (GLAD_GL_ARB_texture_filter_anisotropic || GLAD_GL_EXT_texture_filter_anisotropic) {
        v = 0; glGetIntegerv(GL_MAX_TEXTURE_MAX_ANISOTROPY, &v);
        s_rb_caps.aniso = v >= 2 ? v : 0;
    }
    s_attrib_binding = GLAD_GL_ARB_vertex_attrib_binding && GLAD_GL_ARB_multi_bind
                               && glad_glBindVertexBuffers && glad_glVertexAttribFormat
                               && glad_glVertexAttribBinding;
    s_rb_caps.fp64 = GLAD_GL_ARB_gpu_shader_fp64;
    return 1;
}

const RbCaps *rb_caps(void) { return &s_rb_caps; }

/* constant buffers: glBindBufferRange on the uniform-buffer target; a program's blocks given the
   slots of their names (GL 3.3 has no layout(binding) for blocks) */
static const char *const s_cb_name[RB_CB_N] = { "VsConst", "FfXform", "FfLight", "VsDraw", "PsDraw" };
typedef struct { GLuint slot, buf; GLintptr off; GLsizeiptr size; } CbBind;
static uint64_t s_cb_binds, s_cb_tsc;       /* on the GL thread: binds made, their time */
static void cbuf_bind_run(void *a)
{
    const CbBind *b = (const CbBind *)a;
    uint64_t t = __rdtsc();
    glad_glBindBufferRange(GL_UNIFORM_BUFFER, b->slot, b->buf, b->off, b->size);
    s_cb_tsc += __rdtsc() - t;
    s_cb_binds++;
}
void rb_cbuf_bind(int slot, uint32_t buf, intptr_t off, intptr_t size)
{
    CbBind b;
    b.slot = (GLuint)slot; b.buf = buf_id(buf); b.off = (GLintptr)off; b.size = (GLsizeiptr)size;
    gt_call(cbuf_bind_run, &b, sizeof b);
}
static void program_slots_run(void *a)
{
    GLuint p = *(const GLuint *)a, i;
    GLint was = 0;
    for (i = 0; i < RB_CB_N; i++) {
        GLuint k = glad_glGetUniformBlockIndex(p, s_cb_name[i]);
        if (k != GL_INVALID_INDEX)
            glad_glUniformBlockBinding(p, k, i);
    }
    glad_glGetIntegerv(GL_CURRENT_PROGRAM, &was);
    glad_glUseProgram(p);
    for (i = 0; i < 4; i++) {
        char n[8];
        snprintf(n, sizeof n, "u_s%u", i);
        glad_glUniform1i(glad_glGetUniformLocation(p, n), RB_TS_2D + (GLint)i);
        snprintf(n, sizeof n, "u_c%u", i);
        glad_glUniform1i(glad_glGetUniformLocation(p, n), RB_TS_CUBE + (GLint)i);
    }
    glad_glUseProgram((GLuint)was);
}
void rb_program_slots(uint32_t prog)
{
    GLuint p = prog;
    gt_call(program_slots_run, &p, sizeof p);
}

void rb_init_state(int clip_planes)
{
    int ci;
    glEnable(GL_DEPTH_CLAMP);
    for (ci = 0; ci < clip_planes; ci++)
        glEnable(GL_CLIP_DISTANCE0 + ci);
    glEnable(GL_SCISSOR_TEST);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    while (glGetError() != GL_NO_ERROR) {}         /* start-up's tries */
}

void rb_thread_start(void)
{
    gt_start(s_rb_win, s_rb_ctx);
}
void rb_pump(void) { if (s_rb_win) SDL_PumpEvents(); }

/* ── our menus over the frame (moved from render_quit.h) ────────────────
 * One tiny shader draws coloured or font-textured triangles; the font is
 * on unit 15. The program, vertex array and buffer bound before are put
 * back (the renderer keeps them cached), and so is unit 15. */

#define RBG_OV_UNIT 15
static GLuint s_ov_prog, s_ov_vao, s_ov_vbo, s_ov_tex;
static GLint s_ov_l_vp, s_ov_l_tex;

static GLuint ov_shader(GLenum type, const char *src)
{
    GLuint sh = glCreateShader(type);
    GLint ok = 0;
    glShaderSource(sh, 1, &src, NULL);
    glCompileShader(sh);
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512];
        glGetShaderInfoLog(sh, sizeof log, NULL, log);
        fprintf(stderr, "[QUIT] window shader: %s\n", log);
        glDeleteShader(sh);
        return 0;
    }
    return sh;
}

static int ov_setup(const unsigned char *atlas, int aw, int ah)
{
    static const char *vs =
        "#version 330 core\n"
        "layout(location = 0) in vec2 p;\n"
        "layout(location = 1) in vec4 c;\n"
        "layout(location = 2) in vec2 t;\n"
        "uniform vec3 vp;\n"   /* width, height, 1 or -1 (DXGI: upside down) */
        "out vec4 vc;\n"
        "out vec2 vt;\n"
        "void main() { gl_Position = vec4(p.x / vp.x * 2.0 - 1.0, (1.0 - p.y / vp.y * 2.0) * vp.z, 0.0, 1.0); vc = c; vt = t; }\n";
    static const char *fs =
        "#version 330 core\n"
        "in vec4 vc;\n"
        "in vec2 vt;\n"
        "uniform sampler2D tex;\n"
        "out vec4 o;\n"
        "void main() { o = vt.x < 0.0 ? vc : vec4(vc.rgb, vc.a * texture(tex, vt).r); }\n";
    GLuint v = ov_shader(GL_VERTEX_SHADER, vs), f = ov_shader(GL_FRAGMENT_SHADER, fs);
    GLint ok = 0;
    if (!v || !f) return 0;
    s_ov_prog = glCreateProgram();
    glAttachShader(s_ov_prog, v);
    glAttachShader(s_ov_prog, f);
    glLinkProgram(s_ov_prog);
    glDeleteShader(v);
    glDeleteShader(f);
    glGetProgramiv(s_ov_prog, GL_LINK_STATUS, &ok);
    if (!ok) return 0;
    s_ov_l_vp = glGetUniformLocation(s_ov_prog, "vp");
    s_ov_l_tex = glGetUniformLocation(s_ov_prog, "tex");
    glGenVertexArrays(1, &s_ov_vao);
    glGenBuffers(1, &s_ov_vbo);
    glBindVertexArray(s_ov_vao);
    glBindBuffer(GL_ARRAY_BUFFER, s_ov_vbo);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(RbOvVert), (void *)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(RbOvVert), (void *)(4 * sizeof(float)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(RbOvVert), (void *)(2 * sizeof(float)));
    if (atlas) {   /* v266: the font into a texture, on unit 15, whatever was there put back */
        GLint unit0 = 0, tex0 = 0, smp0 = 0, align0 = 4;
        glGetIntegerv(GL_ACTIVE_TEXTURE, &unit0);
        glActiveTexture(GL_TEXTURE0 + RBG_OV_UNIT);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &tex0);
        glGetIntegerv(GL_SAMPLER_BINDING, &smp0);
        glGetIntegerv(GL_UNPACK_ALIGNMENT, &align0);
        glBindSampler(RBG_OV_UNIT, 0);
        glGenTextures(1, &s_ov_tex);
        glBindTexture(GL_TEXTURE_2D, s_ov_tex);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, aw, ah, 0, GL_RED, GL_UNSIGNED_BYTE, atlas);
        glPixelStorei(GL_UNPACK_ALIGNMENT, align0);
        glGenerateMipmap(GL_TEXTURE_2D);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindTexture(GL_TEXTURE_2D, (GLuint)tex0);
        glBindSampler(RBG_OV_UNIT, (GLuint)smp0);
        glActiveTexture((GLenum)unit0);
    }
    return 1;
}

int rb_overlay_init(const unsigned char *atlas, int w, int h)
{
    GLint p0 = 0, va0 = 0, ab0 = 0;
    int ok;
    glGetIntegerv(GL_CURRENT_PROGRAM, &p0);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &va0);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &ab0);
    ok = ov_setup(atlas, w, h);
    glBindVertexArray((GLuint)va0);
    glBindBuffer(GL_ARRAY_BUFFER, (GLuint)ab0);
    glUseProgram((GLuint)p0);
    return ok;
}

void rb_overlay_draw(const RbOvVert *v, int n, int cw, int ch, int flip, int font)
{
    GLint p0 = 0, va0 = 0, ab0 = 0;
    GLint unit0 = 0, tex0 = 0, smp0 = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &p0);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &va0);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &ab0);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_STENCIL_TEST);
    glEnable(GL_BLEND);
    glBlendEquation(GL_FUNC_ADD);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glViewport(0, 0, cw, ch);
    glUseProgram(s_ov_prog);
    glUniform3f(s_ov_l_vp, (float)cw, (float)ch, flip ? -1.0f : 1.0f);
    if (font) {            /* v266: the font on unit 15; what was there put back after */
        glGetIntegerv(GL_ACTIVE_TEXTURE, &unit0);
        glActiveTexture(GL_TEXTURE0 + RBG_OV_UNIT);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &tex0);
        glGetIntegerv(GL_SAMPLER_BINDING, &smp0);
        glBindTexture(GL_TEXTURE_2D, s_ov_tex);
        glBindSampler(RBG_OV_UNIT, 0);
        glUniform1i(s_ov_l_tex, RBG_OV_UNIT);
    }
    glBindVertexArray(s_ov_vao);
    glBindBuffer(GL_ARRAY_BUFFER, s_ov_vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((size_t)n * sizeof(RbOvVert)), v, GL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, n);
    if (font) {
        glBindTexture(GL_TEXTURE_2D, (GLuint)tex0);
        glBindSampler(RBG_OV_UNIT, (GLuint)smp0);
        glActiveTexture((GLenum)unit0);
    }
    glDisable(GL_BLEND);
    glBindVertexArray((GLuint)va0);
    glBindBuffer(GL_ARRAY_BUFFER, (GLuint)ab0);
    glUseProgram((GLuint)p0);
}

/* ── the GL thread and the call counts (v169 / v172) ──────────────────── */

int  rb_threaded(void) { return s_gt_on; }
void rb_frame_end(void) { gt_frame_end(); }
void rb_gpu_frame_mark(void) { gq_frame_start(); }
int  rb_shader_cache_on(void) { return shader_cache_on(); }
void rb_shader_cache_path(char *b, size_t n, const char *vsrc, const char *fsrc) { cache_path(b, n, vsrc, fsrc); }

/* v169: the GL calls made since the last report: per draw, and the ones
 * made most (each is a driver call; under Proton a crossing into Wine's
 * unix side, which the executor profile cannot see into) */
int rb_call_stats(char *buf, size_t n, uint64_t draws)
{
#ifndef RD_NO_COUNT
    static unsigned long long l_c[RD_GLC_N], l_d;
    unsigned long long tot = 0, d = draws - l_d;
    int top[8], nt = 0, i, j;
    size_t k;
    if (!buf || !n)
        return 0;
    for (i = 0; i < RD_GLC_N; i++) {
        unsigned long long c = s_glc[i] - l_c[i];
        tot += c;
        for (j = nt; j > 0 && s_glc[top[j - 1]] - l_c[top[j - 1]] < c; j--)
            if (j < 8) top[j] = top[j - 1];
        if (j < 8) { top[j] = i; if (nt < 8) nt++; }
    }
    {
        snprintf(buf, n, "GL calls: %llu in all, %.1f a draw; most:", tot, d ? (double)tot / (double)d : 0.0);
    }
    for (i = 0; i < nt; i++) {
        unsigned long long c = s_glc[top[i]] - l_c[top[i]];
        if (!c) break;
        k = strlen(buf);
        snprintf(buf + k, n - k, " %s %llu", s_glc_name[top[i]] + 2, c);
    }
    if (s_gt_on) {
        /* v172: how often the executor had to wait for the GL thread */
        static uint64_t l_sy, l_pw, l_cm;
        k = strlen(buf);
        snprintf(buf + k, n - k, "; GL thread: %llu queued, %llu waited for, %llu waits for room/frames/fences",
                 (unsigned long long)(s_gt_n_cmds - l_cm), (unsigned long long)(s_gt_n_sync - l_sy),
                 (unsigned long long)(s_gt_n_pwait - l_pw));
        l_sy = s_gt_n_sync; l_pw = s_gt_n_pwait; l_cm = s_gt_n_cmds;
        if (s_gt_tsc_ms) {
            /* step 6.5: how busy the GL thread was (wall time less its idle spins and sleeps),
               and the constant-buffer binds' share */
            static uint64_t l_idle, l_wall, l_cb, l_cbt;
            uint64_t wall = __rdtsc(), dw, di = s_gt_idle_tsc - l_idle;
            if (!l_wall)
                l_wall = s_gt_start_tsc;
            dw = l_wall ? wall - l_wall : 0;
            double ms = (double)s_gt_tsc_ms;
            if (dw) {
                k = strlen(buf);
                snprintf(buf + k, n - k, "; GL thread busy %.0f of %.0f ms; constant buffer binds %llu"
                         " in %.0f ms", (double)(dw > di ? dw - di : 0) / ms, (double)dw / ms,
                         (unsigned long long)(s_cb_binds - l_cb), (double)(s_cb_tsc - l_cbt) / ms);
            }
            l_wall = wall; l_idle = s_gt_idle_tsc; l_cb = s_cb_binds; l_cbt = s_cb_tsc;
        }
        {
            static uint64_t l_ls, l_ln;
            uint64_t ln = s_gt_lat_n - l_ln;
            double fq = 1000.0 / (double)SDL_GetPerformanceFrequency();
            if (ln) {
                k = strlen(buf);
                snprintf(buf + k, n - k, "; frames shown %.2f ms after they were finished"
                         " on average, %.2f ms at most", (double)(s_gt_lat_sum - l_ls) * fq / (double)ln,
                         (double)s_gt_lat_max * fq);
            }
            l_ls = s_gt_lat_sum; l_ln = s_gt_lat_n;
            s_gt_lat_max = 0;
        }
    }
    memcpy(l_c, s_glc, sizeof l_c);
    l_d = draws;
    return 1;
#else
    (void)buf; (void)n; (void)draws; (void)layouts_new;
    return 0;
#endif
}

/* ── the table (backend_ops.h) ─────────────────────────────────────────── */
const RbOps rbgl_ops = RB_OPS_TABLE("OpenGL");
