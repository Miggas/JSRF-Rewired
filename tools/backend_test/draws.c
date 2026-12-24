/* tools/backend_test/draws.c: the backend interface's drawing, on either backend: draws <gl|vk>
 * [samples].
 * Programs, layouts, textures, samplers, constant buffers, the pipelines' state, depth, queries.
 * What each check wants is the same for both. */
#include "backend.h"
#include "backend_ops.h"
#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern const RbOps rbgl_ops, rbvk_ops;
#define SZ 64
static int s_n, s_bad;
static uint32_t px[SZ * SZ], tgt, dep, noalpha, vb, ib, cb, white, cube, nearest;
static uint8_t *vm, *im, *cm;
static RbPipeDesc D;                       /* the state of the draws that follow */
static RbDynamic Y;
static uint32_t samples = 1;

static void say(int ok, const char *what) { s_n++; if (!ok) s_bad++; printf("%s %s\n", ok ? "ok  " : "FAIL", what); }
static void is(const char *what, int x, int y, uint32_t want, int tol)       /* want: AARRGGBB */
{
    uint32_t got = px[y * SZ + x];
    int k, ok = 1;
    for (k = 0; k < 32; k += 8) ok &= abs((int)(got >> k & 255) - (int)(want >> k & 255)) <= tol;
    s_n++; if (!ok) s_bad++;
    printf("%s %-52s %08X", ok ? "ok  " : "FAIL", what, got);
    if (ok) puts(""); else printf(" wanted %08X\n", want);
}

typedef struct { float x, y, z; uint8_t c[4]; float u, v; } V;               /* c: B G R A */
#define VS_IN "#version 330 core\nlayout(location=0) in vec3 p; layout(location=3) in vec4 c; layout(location=9) in vec2 t;\n"
static const char *VS = VS_IN "out vec4 vc; out vec2 vt; void main() { gl_Position = vec4(p, 1.0); vc = c; vt = t; }\n";
static const char *FS = "#version 330 core\nin vec4 vc; in vec2 vt; out vec4 o; uniform sampler2D u_s0; uniform sampler2D u_s1;"
                        " uniform samplerCube u_c0;\nvoid main() { o = vc * texture(u_s0, vt) * texture(u_s1, vt) * texture(u_c0, vec3(1, 0, 0)); }\n";
static uint32_t prog, lay_v, lay_c;
static const float ONE[3][4] = { { 0 }, { 1, 1, 1, 1 }, { 0 } };

static uint32_t program(const char *v, const char *f) { uint32_t p = rb_program_build(v, f, 0); if (!p) say(0, "a program"); return p; }
static uint32_t samp(int mag, int min, int mip, int a, int an) { RbSamplerDesc d = { mag, min, mip, a, a, RB_ADDR_CLAMP, an }; return rb_sampler(&d); }
static uint32_t tex(int f, int cb_, int w, int h, int l) { RbTexDesc d = { f, cb_, w, h, l }; return rb_tex_make(&d); }

/* four corners from (x0,y0) to (x1,y1) at depth z (OpenGL's -1..1), as vertices at `at` */
static void quad(int at, float x0, float y0, float x1, float y1, float z, float s, uint32_t c)
{
    V *v = (V *)vm + at;
    int i;
    for (i = 0; i < 4; i++) {
        const int r = i == 1 || i == 2, t = i >= 2;
        v[i].x = r ? x1 : x0; v[i].y = t ? y1 : y0; v[i].z = z;
        memcpy(v[i].c, &c, 4);
        v[i].u = r ? s : 0; v[i].v = t ? s : 0;
    }
    rb_buf_written(vb, at * (int)sizeof(V), 4 * sizeof(V));
}
static void clear_to(uint32_t c, double z, int st)
{
    int r[4] = { 0, 0, SZ, SZ }, i;
    RbClear k;
    memset(&k, 0, sizeof k);
    k.color = k.alpha = k.depth = k.stencil = 1; k.z = z; k.sval = (uint8_t)st;
    for (i = 0; i < 3; i++) k.rgba[i] = (float)(c >> (16 - 8 * i) & 255) / 255.0f;
    k.rgba[3] = (float)(c >> 24) / 255.0f;
    rb_scissor(0, 0, SZ, SZ);
    rb_clear(r, &k);
}
static void state0(void)
{
    memset(&D, 0, sizeof D); memset(&Y, 0, sizeof Y);
    D.prog = prog; D.layout = lay_v; D.cmask = 15; D.stencil_wmask = 0xFF;
}
static void draw(int at, const float (*cv)[4])     /* the quad at `at` */
{
    intptr_t off = at * (int)sizeof(V);
    rb_bind_pipeline(rb_pipeline(&D), &Y);
    rb_bind_vertex(D.layout, vb, &off, ib, cv);
    rb_draw(6, 0, 0);
}
static void get(uint32_t t) { rb_target_read(t, SZ, SZ, px); }
static void one(int at, const float (*cv)[4]) { clear_to(0, 0, 0); draw(at, cv); get(tgt); }

static void layouts(void)
{
    static const float g[3][4] = { { 0 }, { 0, 1, 0, 1 }, { 0 } }, b[3][4] = { { 0 }, { 0, 0, 1, 1 }, { 0 } };
    RbLayoutDesc L;
    intptr_t off[2];
    int i;
    uint32_t two;
    one(0, NULL); is("a colour from an array", 32, 32, 0xFFFF0000, 0);
    D.layout = lay_c; one(0, g); is("a constant input", 32, 32, 0xFF00FF00, 0);
    D.layout = lay_v; one(0, NULL); D.layout = lay_c; one(0, g); is("  again after an array", 32, 32, 0xFF00FF00, 0);
    clear_to(0, 0, 0); rb_scissor(0, 0, 32, SZ); draw(0, g); rb_scissor(32, 0, 32, SZ); draw(0, b); get(tgt);
    is("  two values in a pass: the first", 10, 32, 0xFF00FF00, 0); is("  the second", 50, 32, 0xFF0000FF, 0);
    /* two streams, a short position, unsigned bytes */
    memset(&L, 0, sizeof L); L.nattr = 3; L.nstream = 2; L.stride[0] = 8; L.stride[1] = 4;
    L.a[0] = (RbVertexAttr){ 0, RB_VT_SHORT, 2, 0, 0 }; L.a[1] = (RbVertexAttr){ 3, RB_VT_UNORM8, 4, 1, 0 };
    L.a[2] = (RbVertexAttr){ 9, RB_VT_CONST, 4, 0, 0 };
    two = rb_layout(&L);
    for (i = 0; i < 4; i++) {
        int16_t *s = (int16_t *)(vm + 60000 + i * 8);
        s[0] = i == 1 || i == 2 ? 1 : -1; s[1] = i >= 2 ? 1 : -1;
        vm[61000 + i * 4] = 10; vm[61001 + i * 4] = 20; vm[61002 + i * 4] = 30; vm[61003 + i * 4] = 255;
    }
    rb_buf_written(vb, 60000, 2000);
    off[0] = 60000; off[1] = 61000;
    D.layout = two; clear_to(0, 0, 0); rb_bind_pipeline(rb_pipeline(&D), &Y); rb_bind_vertex(two, vb, off, ib, ONE); rb_draw(6, 0, 0); get(tgt);
    is("two streams: shorts, bytes in R G B A order", 32, 32, 0xFF0A141E, 0);
    /* index offset, base vertex */
    state0(); clear_to(0, 0, 0); rb_bind_pipeline(rb_pipeline(&D), &Y); off[0] = 0; rb_bind_vertex(lay_v, vb, off, ib, NULL);
    rb_draw(6, 600, 0); get(tgt); is("indices from the 600th on", 32, 32, 0xFFFF0000, 0);
    clear_to(0, 0, 0); rb_draw(6, 0, 4); get(tgt); is("a base vertex", 32, 32, 0xFFFFFFFF, 0);
    for (i = 0; i < 20; i++) {
        void *f;
        quad(100 + i * 4, -1, -1, 1, 1, 0, 1, 0xFF000000u | (uint32_t)(i * 12));
        one(100 + i * 4, NULL);
        if (i % 5 == 0) is("a new batch, drawn", 32, 32, 0xFF000000u | (uint32_t)(i * 12), 0);
        f = rb_fence(); if (!rb_fence_wait(f, 2000000000ull)) say(0, "its fence"); rb_fence_free(f);
    }
}

static void textures(void)
{
    static uint32_t big[256 * 256];
    uint32_t t4[4] = { 0xFFFF0000, 0xFF00FF00, 0xFF0000FF, 0xFFFFFFFF }, z = 0x00102030, T, X, M, C, G, x, face[6];
    int k;
    state0(); D.layout = lay_c;
#define T0(t, s) rb_tex_bind(0, t, s)
    T = tex(RB_TF_BGRA8, 0, 2, 2, 1); rb_tex_write(T, 0, 0, 16, t4);
    T0(T, nearest); one(0, ONE);
    is("nearest: the first texel", 8, 8, 0xFFFF0000, 0); is("  the next in its row", 56, 8, 0xFF00FF00, 0); is("  the next row", 8, 56, 0xFF0000FF, 0);
    T0(T, samp(1, 1, 0, RB_ADDR_CLAMP, 1)); one(0, ONE); is("the same, linear", 32, 8, 0xFF827D00, 8);
    T0(T, samp(0, 0, 0, RB_ADDR_WRAP, 1)); one(4, ONE); is("wrap", 18, 2, 0xFFFF0000, 0); is("  its other half", 26, 2, 0xFF00FF00, 0);
    T0(T, samp(0, 0, 0, RB_ADDR_MIRROR, 1)); one(4, ONE); is("mirror", 18, 2, 0xFF00FF00, 0);
    T0(T, samp(0, 0, 0, RB_ADDR_CLAMP, 1)); one(4, ONE); is("clamp", 40, 2, 0xFF00FF00, 0);
    X = tex(RB_TF_BGRX8, 0, 1, 1, 1); rb_tex_write(X, 0, 0, 4, &z); T0(X, nearest); one(0, ONE); is("a format without alpha reads 1", 32, 32, 0xFF102030, 0);
    /* written while it is in use, within a pass */
    clear_to(0, 0, 0); rb_scissor(0, 0, 32, SZ); draw(0, ONE); z = 0xFF405060; rb_tex_write(X, 0, 0, 4, &z);
    rb_scissor(32, 0, 32, SZ); draw(0, ONE); get(tgt);
    is("written between two draws: before", 5, 5, 0xFF102030, 0); is("  after", 60, 5, 0xFF405060, 0);
    /* levels */
    for (k = 0; k < 65536; k++) big[k] = ((k ^ (k >> 8)) & 1) ? 0xFFFFFFFF : 0xFF000000;
    M = tex(RB_TF_BGRA8, 0, 256, 256, 9); rb_tex_write(M, 0, 0, 262144, big); rb_tex_mips(M);
    T0(M, samp(1, 1, 2, RB_ADDR_WRAP, 16)); one(0, ONE); is("made levels, trilinear: grey", 20, 20, 0xFF7F7F7F, 3);
    T0(M, nearest); one(0, ONE); x = px[20 * SZ + 20] & 0xFFFFFF; say(!x || x == 0xFFFFFF, "  level 0 alone without a mip filter");
    M = tex(RB_TF_BGRA8, 0, 64, 64, 3);
    for (k = 0; k < 3; k++) { int i; for (i = 0; i < 4096; i++) big[i] = k == 0 ? 0xFFFF0000 : k == 1 ? 0xFF00FF00 : 0xFF0000FF; rb_tex_write(M, 0, k, (64u >> k) * (64u >> k) * 4, big); }
    T0(M, samp(0, 0, 1, RB_ADDR_WRAP, 1)); one(0, ONE); is("given levels: 1:1 reads the first", 32, 32, 0xFFFF0000, 0);
    one(8, ONE); is("  2:1 the second", 32, 32, 0xFF00FF00, 0); one(4, ONE); is("  4:1 the third", 32, 32, 0xFF0000FF, 0);
    /* compressed, a block's four texel rows told apart */
    if (rb_caps()->dxt) {
        uint8_t b1[8] = { 0x00, 0xF8, 0xE0, 0x07, 0x00, 0x00, 0x55, 0x55 }, b3[16], b5[16];     /* rows 0, 1 red; 2, 3 green */
        T = tex(RB_TF_DXT1, 0, 4, 4, 1); say(rb_tex_write(T, 0, 0, 8, b1), "DXT1 written");
        T0(T, nearest); one(0, ONE); is("  low rows first", 32, 4, 0xFFFF0000, 0); is("  high rows last", 32, 60, 0xFF00FF00, 0);
        memset(b3, 0x88, 8); memcpy(b3 + 8, b1, 8); T = tex(RB_TF_DXT3, 0, 4, 4, 1); rb_tex_write(T, 0, 0, 16, b3);
        T0(T, nearest); one(0, ONE); is("DXT3 with alpha", 32, 4, 0x88FF0000, 1);
        memset(b5, 0, 8); b5[0] = 0x40; memcpy(b5 + 8, b1, 8); T = tex(RB_TF_DXT5, 0, 4, 4, 1); rb_tex_write(T, 0, 0, 16, b5);
        T0(T, nearest); one(0, ONE); is("DXT5 with alpha", 32, 4, 0x40FF0000, 1);
        T = tex(RB_TF_DXT1, 0, 2, 1, 1); say(rb_tex_write(T, 0, 0, 8, b1), "DXT1 smaller than a block");
    }
    for (k = 0; k < 300; k++) {
        uint32_t c = 0xFF000000u | (k & 1 ? 0x00FF00 : 0xFF0000), F = tex(RB_TF_BGRA8, 0, 1, 1, 1);
        rb_tex_write(F, 0, 0, 4, &c); T0(F, nearest);
        if (k >= 298) { one(0, ONE); is("made and given back over and over", 32, 32, c, 0); }
        rb_tex_free(F);
    }
    /* cubes: each face where its direction says */
    T0(white, nearest);
    for (k = 0; k < 6; k++) face[k] = 0xFF000000u | (uint32_t)(k + 1) * 0x202020u;
    C = tex(RB_TF_BGRA8, 1, 1, 1, 1); for (k = 0; k < 6; k++) rb_tex_write(C, k, 0, 4, &face[k]);
    rb_tex_bind(RB_TS_CUBE, C, nearest); one(0, ONE); is("a cube: +X", 32, 32, face[0], 0);
    {
        static const char *const dir[6] = { "1,0.1,0.1", "-1,0.1,0.1", "0.1,1,0.1", "0.1,-1,0.1", "0.1,0.1,1", "0.1,0.1,-1" };
        uint32_t q4[6][4];
        int ok = 1, up = 1, i;
        for (k = 0; k < 6; k++) for (i = 0; i < 4; i++) q4[k][i] = 0xFF000000u | (uint32_t)(i + 1) * 0x3Fu << 8 | (uint32_t)k;
        C = tex(RB_TF_BGRA8, 1, 2, 2, 1); for (k = 0; k < 6; k++) rb_tex_write(C, k, 0, 16, q4[k]);
        for (k = 0; k < 6; k++) {
            /* the texel +0.5,+0.5 from each face's middle, by OpenGL's table of s and t */
            static const int want[6] = { 0, 1, 3, 1, 1, 0 };
            char f[400];
            snprintf(f, sizeof f, "#version 330 core\nin vec4 vc; in vec2 vt; out vec4 o; uniform samplerCube u_c0; void main() { o = texture(u_c0, vec3(%s)); }\n", dir[k]);
            D.prog = program(VS, f); rb_tex_bind(RB_TS_CUBE, C, nearest); one(0, ONE);
            ok &= (px[0] & 0xFF) == (uint32_t)k; up &= px[0] == q4[k][want[k]];
            if (px[0] != q4[k][want[k]]) printf("     face %d: %08X\n", k, px[0]);
        }
        say(ok, "  every face by its direction"); say(up, "  and the texel within it");
        D.prog = prog; rb_tex_bind(RB_TS_CUBE, cube, nearest);
    }
    /* from a target: its bottom row is the texture's last */
    T = tex(RB_TF_BGRA8, 0, 2, 2, 1); rb_tex_write(T, 0, 0, 16, t4); T0(T, nearest);
    clear_to(0, 0, 0); draw(0, ONE); G = tex(RB_TF_BGRX8, 0, SZ, SZ, 1); rb_tex_from_target(G, tgt, SZ, SZ); T0(G, nearest); one(0, ONE);
    is("copied from a target: turned over", 8, 8, 0xFF0000FF, 0); is("  its other end", 8, 56, 0xFFFF0000, 0);
    rb_target_write(tgt, 2, 2, t4); G = tex(RB_TF_BGRA8, 0, 8, 8, 1); rb_tex_from_target(G, tgt, 16, 16); T0(G, nearest); one(0, ONE);
    is("  scaled down, its top left part", 32, 32, 0xFF0000FF, 40);
    T0(white, nearest);
}

static void constants(void)
{
    const char *v = VS_IN "layout(std140) uniform VsConst { vec4 u_c[192]; }; out vec4 vc; out vec2 vt; void main() { gl_Position = vec4(p, 1.0); vc = u_c[191]; vt = t * 0.0; }\n";
    const char *f = "#version 330 core\nin vec4 vc; out vec4 o; layout(std140) uniform PsDraw { vec4 k; ivec4 n[2]; }; layout(std140) uniform VsDraw { vec4 w; };\n"
                    "void main() { o = vec4(vc.r, k.g, w.b, float(n[1].y) / 255.0); }\n";
    float *c = (float *)cm;
    int k;
    memset(cm, 0, 32768);
    c[1024 + 191 * 4] = 1.0f; c[2048 + 191 * 4] = 0.2f;                       /* VsConst at 4096 and at 8192 */
    c[4096 + 1] = 0.4f; ((int32_t *)c)[4096 + 9] = 128;                       /* PsDraw at 16384 */
    c[5120 + 2] = 0.6f;                                                       /* VsDraw at 20480 */
    rb_buf_written(cb, 0, 32768);
    state0(); D.prog = program(v, f);
    rb_cbuf_bind(RB_CB_VSCONST, cb, 4096, 3072); rb_cbuf_bind(RB_CB_PSDRAW, cb, 16384, 48); rb_cbuf_bind(RB_CB_VSDRAW, cb, 20480, 16);
    clear_to(0, 0, 0); rb_scissor(0, 0, 32, SZ); draw(0, NULL); rb_cbuf_bind(RB_CB_VSCONST, cb, 8192, 3072); rb_scissor(32, 0, 32, SZ); draw(0, NULL); get(tgt);
    is("constants of three blocks, both stages", 8, 32, 0x80FF6699, 1); is("  another range in the same pass", 50, 32, 0x80336699, 1);
    for (k = 0; k < 4; k++) {
        char s[900];
        uint32_t old = D.prog;
        snprintf(s, sizeof s, "%s//%d\n", v, k);
        D.prog = program(s, f); rb_program_delete(old); one(0, NULL);
        if (k == 3) is("programs deleted in use, others made", 32, 32, 0x80336699, 1);
    }
    say(program(VS, FS) != 0, "a program built again"); 
    printf("     (an error of the shader compiler is meant to follow)\n");
    D.prog = rb_program_build(VS, "#version 330 core\nout vec4 o; void main() { o = nothing; }\n", 0);
    one(0, NULL); is("a program that doesn't compile draws nothing", 32, 32, 0, 0);
    state0();
}

static void states(void)
{
    int i;
    static const uint32_t ORDER[4] = { 0x0900, 0x0901 };
    /* the scissor */
    state0(); clear_to(0xFF000000, 0, 0); rb_scissor(10, 20, 8, 8); draw(0, NULL); get(tgt);
    is("scissor: inside", 10, 20, 0xFFFF0000, 0); is("  its far corner", 17, 27, 0xFFFF0000, 0); is("  left of it", 9, 20, 0xFF000000, 0); is("  above it", 10, 28, 0xFF000000, 0);
    clear_to(0xFF000000, 0, 0); rb_scissor(-5, -5, 10, 200); draw(0, NULL); get(tgt); is("  over the edge", 4, 60, 0xFFFF0000, 0); is("  and no further", 5, 60, 0xFF000000, 0);
    /* where a triangle lands: up is up */
    quad(40, -1, 0, 0, 1, 0, 1, 0xFFFFFFFF); one(40, NULL); is("the upper left quarter", 5, 60, 0xFFFFFFFF, 0); is("  nothing below it", 5, 5, 0, 0); is("  nor beside it", 60, 60, 0, 0);
    /* culling: the quad is counter-clockwise */
    for (i = 0; i < 2; i++) {
        state0(); D.cull = 1; D.cull_face = 0x0405; D.front_face = ORDER[i]; one(0, NULL);
        is(i ? "culling the back: CCW in front, drawn" : "culling the back: CW in front, not drawn", 32, 32, i ? 0xFFFF0000 : 0, 0);
        D.cull_face = 0x0404; one(0, NULL); is("  culling the front, the opposite", 32, 32, i ? 0 : 0xFFFF0000, 0);
    }
    D.cull_face = 0x0408; one(0, NULL); is("  culling both", 32, 32, 0, 0);
    /* blending */
    state0(); D.blend = 1; D.blend_eq = 0x8006;
#define BLEND(s, d, e, name, want) do { D.blend_src = s; D.blend_dst = d; D.blend_eq = e; clear_to(0x80204060, 0, 0); draw(44, NULL); get(tgt); is(name, 32, 32, want, 1); } while (0)
    quad(44, -1, -1, 1, 1, 0, 1, 0x40C08040);
    BLEND(0x0302, 0x0303, 0x8006, "blend: source alpha", 0x70485058);
    BLEND(1, 1, 0x8006, "blend: added", 0xC0E0C0A0);
    BLEND(0, 1, 0x8006, "blend: nothing", 0x80204060);
    BLEND(0x0306, 0, 0x8006, "blend: multiplied", 0x20182018);
    BLEND(0x0304, 0x0305, 0x8006, "blend: destination alpha", 0x60706050);
    BLEND(1, 1, 0x800A, "blend: subtracted", 0x00A04000);
    BLEND(1, 1, 0x800B, "blend: subtracted the other way", 0x40000020);
    BLEND(1, 1, 0x8007, "blend: the smaller", 0x40204040);
    BLEND(1, 1, 0x8008, "blend: the larger", 0x80C08060);
    Y.blend_color[0] = 1.0f; Y.blend_color[3] = 0.5f;
    BLEND(0x8001, 0, 0x8006, "blend: a constant colour", 0x20C00000);
    BLEND(0x8003, 0x8004, 0x8006, "blend: a constant alpha", 0x60706050);
    state0(); D.cmask = 1 | 8; clear_to(0x80204060, 0, 0); draw(0, NULL); get(tgt); is("written: red and alpha alone", 32, 32, 0xFFFF4060, 0);
    /* a target without alpha */
    D.cmask = 7; rb_pass(noalpha, dep); clear_to(0x00000000, 0, 0); draw(44, NULL); get(noalpha); is("a target without alpha", 32, 32, 0xFFC08040, 0);
    rb_pass(tgt, dep);
}

static void depth(void)
{
    const char *vz = VS_IN "noperspective out float d; void main() { gl_Position = vec4(p, 1.0); d = p.z * 0.5 + 0.5; }\n";
    const char *fz = "#version 330 core\nnoperspective in float d; out vec4 o; void main() { o = vec4(gl_FragCoord.z, d, 0.0, 1.0); }\n";
    const char *fd = "#version 330 core\nnoperspective in float d; out vec4 o; void main() { o = vec4(1.0); gl_FragDepth = 0.25; }\n";
    const char *vf = VS_IN "flat out vec4 fc; void main() { gl_Position = vec4(p, 1.0); fc = c; }\n";
    const char *ff = "#version 330 core\nflat in vec4 fc; out vec4 o; void main() { o = fc; }\n";
    const char *vp = VS_IN "out vec4 pc; noperspective out vec4 nc; void main() { float w = p.x < 0.0 ? 1.0 : 4.0; gl_Position = vec4(p * w, w); pc = vec4(p.x * 0.5 + 0.5); nc = pc; }\n";
    const char *fp = "#version 330 core\nin vec4 pc; noperspective in vec4 nc; out vec4 o; void main() { o = vec4(pc.r, nc.r, 0.0, 1.0); }\n";
    uint32_t pz = program(vz, fz), pd = program(vz, fd), pf = program(vf, ff), pw = program(vp, fp), q[3], r;
    int i;
    /* z -1..1 is depth 0..1, and beyond is kept (depth clamping) */
    quad(48, -1, -1, 1, 1, -0.5f, 1, ~0u); quad(52, -1, -1, 1, 1, 0.5f, 1, 0xFF00FF00); quad(56, -1, -1, 1, 1, 3.0f, 1, ~0u); quad(60, -1, -1, 1, 1, -3.0f, 1, ~0u);
    state0(); D.prog = pz; D.depth_test = 1; D.depth_func = 0x0207; D.depth_mask = 1;
    one(48, NULL); is("z -0.5 is depth 0.25", 32, 32, 0xFF404000, 1);
    one(52, NULL); is("z 0.5 is depth 0.75", 32, 32, 0xFFBFBF00, 1);
    state0(); D.depth_test = 1; D.depth_mask = 1; D.depth_func = 0x0204;
    clear_to(0, 0.5, 0); draw(48, NULL); get(tgt); is("depth: greater, a lesser one isn't drawn", 32, 32, 0, 0);
    draw(52, NULL); get(tgt); is("  a greater one is", 32, 32, 0xFF00FF00, 0); draw(52, NULL); D.depth_func = 0x0202; D.layout = lay_c; draw(52, ONE); get(tgt); is("  and the same is equal to it", 32, 32, ~0u, 0);
    D.layout = lay_v; D.depth_func = 0x0204; clear_to(0, 0.5, 0); draw(56, NULL); get(tgt); is("beyond the far end: drawn, depth 1", 32, 32, ~0u, 0);
    D.depth_func = 0x0202; D.layout = lay_c; clear_to(0, 0.0, 0); draw(60, ONE); get(tgt); is("before the near end: depth 0", 32, 32, ~0u, 0);
    state0(); D.depth_test = 1; D.depth_func = 0x0204; clear_to(0, 0.5, 0); draw(52, NULL); D.prog = pz; draw(52, NULL); get(tgt); is("a depth not written stays", 32, 32, 0xFFBFBF00, 1);
    state0(); D.prog = pd; D.depth_test = D.depth_mask = 1; D.depth_func = 0x0204; clear_to(0, 0.2, 0); draw(52, NULL); D.prog = prog; D.depth_func = 0x0203; draw(48, NULL); get(tgt);
    is("depth from the shader: 0.25", 32, 32, ~0u, 0);
    state0(); D.depth_test = 1; D.depth_func = 0x0204; D.poly_offset = 1; Y.poly_units = 100000.0f; clear_to(0, 0.75, 0); draw(52, NULL); get(tgt); is("a depth bias lifts it", 32, 32, 0xFF00FF00, 0);
    Y.poly_units = -100000.0f; clear_to(0, 0.75, 0); draw(52, NULL); get(tgt); is("  or lowers it", 32, 32, 0, 0);
    /* stencil */
    state0(); D.stencil_test = 1; D.stencil_func = 0x0207; D.stencil_mask = 0xFF; D.stencil_fail = D.stencil_zfail = 0x1E00; D.stencil_zpass = 0x1E01; D.cmask = 0; Y.stencil_ref = 5;
    clear_to(0, 0.5, 1); rb_scissor(0, 0, 32, SZ); draw(0, NULL); D.stencil_zpass = 0x1E02; draw(0, NULL); D.stencil_zpass = 0x8508; D.cmask = 15; D.stencil_func = 0x0202; Y.stencil_ref = 6;
    rb_scissor(0, 0, SZ, SZ); draw(0, NULL); get(tgt); is("stencil: replaced, counted up, equal", 8, 8, 0xFFFF0000, 0); is("  elsewhere not", 50, 8, 0, 0);
    Y.stencil_ref = 5; D.layout = lay_c; draw(0, ONE); get(tgt); is("  counted down by that draw", 8, 8, ~0u, 0);
    D.stencil_func = 0x0202; Y.stencil_ref = 0xF1; D.stencil_mask = 0x0F; draw(0, ONE); get(tgt); is("  compared through a mask", 50, 8, ~0u, 0);
    /* values over a triangle */
    for (i = 0; i < 4; i++) { uint32_t c = 0xFF000000u | 0x30u << i; quad(64, -1, -1, 1, 1, 0, 1, 0); memcpy(((V *)vm)[64 + i].c, &c, 4); }
    { V *v = (V *)vm + 64; static const uint32_t c[4] = { 0xFF000010, 0xFF000020, 0xFF000030, 0xFF000040 }; for (i = 0; i < 4; i++) memcpy(v[i].c, &c[i], 4); rb_buf_written(vb, 64 * sizeof(V), 4 * sizeof(V)); }
    state0(); D.prog = pf; one(64, NULL); is("flat: a triangle's last vertex", 60, 4, 0xFF000030, 0); is("  the other's", 4, 60, 0xFF000040, 0);
    D.prog = pw; one(0, NULL); is("with perspective and without", 32, 4, 0xFF348200, 6);
    /* queries */
    rb_query_new(3, q); state0(); clear_to(0, 0.5, 0);
    rb_query_begin(q[0]); draw(40, NULL); rb_query_end(); rb_query_begin(q[1]); rb_query_end();
    D.depth_test = 1; D.depth_func = 0x0204; rb_query_begin(q[2]); draw(48, NULL); rb_query_end();
    r = 9; rb_query_result(q[0], &r); say(r == 1024u * samples, "a query counts a quarter's pixels"); rb_query_result(q[1], &r); say(r == 0, "  nothing drawn");
    rb_query_result(q[2], &r); say(r == 0, "  nothing past the depth test");
    for (i = 0; i < 50; i++) { rb_query_begin(q[1]); D.depth_test = 0; draw(i & 1 ? 40 : 0, NULL); rb_query_end(); }
    rb_query_result(q[1], &r); say(r == 1024u * samples, "  used again over and over");
}

/* pipelines asked for ahead; a program with one that stands in for it */
static void ahead(void)
{
    char f[4][400];
    uint32_t p[40], general = 0;
    unsigned made = 0, total = 0, was;
    int i, k, ok = 1;
    rb_pipes_ahead(&was, &total);
    state0();
    for (i = 0; i < 40; i++) {
        snprintf(f[0], sizeof f[0], "#version 330 core\nin vec4 vc; out vec4 o; void main() { o = vec4(vc.r, %d.0 / 255.0, 0.0, 1.0); }\n", i * 5);
        p[i] = D.prog = rb_program_build(VS, f[0], 0);
        rb_pipeline_ahead(&D, samples, 1, i >= 30);
    }
    for (k = 0; k < 2000; k++) { rb_pipes_ahead(&made, &total); if (made >= total) break; SDL_Delay(5); }
    say(made >= total, "pipelines asked for ahead are made");
    for (i = 0; i < 40; i++) { D.prog = p[i]; one(0, NULL); ok &= px[0] == (0xFFFF0000u | (uint32_t)(i * 5) << 8); }
    say(ok, "  each draws as it should");
    for (i = 0; i < 20; i++) { rb_pipeline_ahead(&D, samples, 1, 0); rb_program_delete(p[i]); }
    /* the same picture from both: whichever draws, it is right, at every draw */
    general = rb_program_build(VS, "#version 330 core\nin vec4 vc; out vec4 o; void main() { o = vc; }\n", 0);
    D.prog = general; one(0, NULL);
    for (i = 0, ok = 1; i < 30; i++) {
        snprintf(f[0], sizeof f[0], "#version 330 core\nin vec4 vc; out vec4 o; void main() { o = vc; } /* %d */\n", i);
        D.prog = rb_program_build(VS, f[0], general);
        for (k = 0; k < 4; k++) { one(0, NULL); ok &= px[0] == 0xFFFF0000u; }
        if (i % 3 == 0) rb_program_delete(D.prog);
    }
    say(ok, "another program draws until its own is ready");
}

/* the target written, and the boost effect, with draws before and after */
static void whole(void)
{
    static uint32_t big[SZ * SZ];
    int i;
    state0(); one(0, NULL);
    for (i = 0; i < SZ * SZ; i++) big[i] = i % SZ < 32 ? 0xFF112233 : 0xFF445566;
    rb_target_write(tgt, SZ, SZ, big); rb_scissor(0, 0, SZ, 8); draw(0, NULL); get(tgt);
    is("written, then drawn over: the draw", 8, 4, 0xFFFF0000, 0); is("  what was written", 8, 40, 0xFF112233, 0); is("  its other half", 40, 40, 0xFF445566, 0);
    clear_to(0xFF00FF00, 0, 0); rb_target_boost(tgt, 1.0f, 0.0f, 0.5f, 0.5f); rb_scissor(0, 0, 8, 8); draw(0, NULL); get(tgt);
    is("the boost effect: the middle as it was", 32, 32, 0xFF00FF00, 2); is("  drawn over after it", 2, 2, 0xFFFF0000, 0);
    /* a slanted edge: with samples, shades between the two colours along it */
    { V *v = (V *)vm + 80; quad(80, -1, -1, 1, 1, 0, 1, ~0u); v[2].x = -0.7f; rb_buf_written(vb, 80 * sizeof(V), 4 * sizeof(V)); }
    { int shades = 0; one(80, NULL); for (i = 0; i < SZ * SZ; i++) shades += (px[i] & 255) > 8 && (px[i] & 255) < 247; say(samples > 1 ? shades > 20 : !shades, "a slanted edge: smooth with samples, hard without"); }
}

int main(int argc, char **argv)
{
    const int ms = argc > 2 && atoi(argv[2]) > 1 ? atoi(argv[2]) : 1;
    RbTargetDesc td = { SZ, SZ, 1, ms };
    RbDepthDesc dd = { SZ, SZ, ms, 1, 0.0f };
    RbLayoutDesc L;
    uint32_t w = ~0u, k, *ix;
    rb_select(argc > 1 && !strcmp(argv[1], "vk") ? &rbvk_ops : &rbgl_ops);
    if (!rb_init()) { puts("FAIL no backend"); return 2; }
    samples = (uint32_t)ms;
    printf("%d of %d samples\n", ms, rb_caps()->max_samples);
    vm = rb_buf_make(RB_BUF_VERTEX, 1 << 20, &vb); im = rb_buf_make(RB_BUF_INDEX, 1 << 20, &ib); cm = rb_buf_make(RB_BUF_CONST, 1 << 16, &cb);
    rb_init_state(0); rb_thread_start();
    prog = program(VS, FS);
    white = tex(RB_TF_BGRA8, 0, 1, 1, 1); rb_tex_write(white, 0, 0, 4, &w);
    cube = tex(RB_TF_BGRA8, 1, 1, 1, 1); for (k = 0; k < 6; k++) rb_tex_write(cube, (int)k, 0, 4, &w);
    nearest = samp(0, 0, 0, RB_ADDR_CLAMP, 1);
    for (k = 0; k < 4; k++) { rb_tex_bind((int)k, white, nearest); rb_tex_bind(RB_TS_CUBE + (int)k, cube, nearest); }
    ix = (uint32_t *)im;
    for (k = 0; k < 6; k++) { static const uint32_t t[6] = { 0, 1, 2, 0, 2, 3 }; ix[k] = ix[600 + k] = t[k]; }
    rb_buf_written(ib, 0, 4096);
    memset(&L, 0, sizeof L); L.nattr = 3; L.nstream = 1; L.stride[0] = sizeof(V);
    L.a[0] = (RbVertexAttr){ 0, RB_VT_FLOAT, 3, 0, 0 }; L.a[1] = (RbVertexAttr){ 3, RB_VT_BGRA8, 4, 0, 12 }; L.a[2] = (RbVertexAttr){ 9, RB_VT_FLOAT, 2, 0, 16 };
    lay_v = rb_layout(&L); L.a[1] = (RbVertexAttr){ 3, RB_VT_CONST, 4, 0, 0 }; lay_c = rb_layout(&L);
    tgt = rb_target_make(&td); dep = rb_depth_make(&dd); td.alpha = 0; noalpha = rb_target_make(&td);
    quad(0, -1, -1, 1, 1, 0, 1, 0xFFFF0000); quad(4, -1, -1, 1, 1, 0, 4, ~0u); quad(8, -1, -1, 1, 1, 0, 2, ~0u);
    rb_pass(tgt, dep);
    state0(); layouts(); textures(); constants(); ahead(); states(); depth(); whole();
    rb_wait_idle();
    { char s[768]; if (rb_call_stats(s, sizeof s, 1)) printf("%s\n", s); }
    printf("%d checks, %d failed\n", s_n, s_bad);
    fflush(stdout);
    _Exit(s_bad != 0);
}
