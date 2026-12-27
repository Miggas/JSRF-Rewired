/* tools/backend_test/renderer.c: the whole renderer (render/render.c, its generated shaders and
 * states) on either backend: renderer <gl|vk> <file>. Setups made up from a fixed seed (combiners,
 * texture stages, vertex programs, fixed function, depth, stencil, blending, fog), each drawn into a
 * 64x64 target and its picture written to the file; renderer cmp <a> <b> compares two files. */
#define LONG int
#define DWORD unsigned
#include "render/render.c"


#define SZ 64
static uint8_t *s_mem;                       /* the Xbox's memory, 32 MB */
ptrdiff_t xbox_GetMemoryOffset(void) { return (ptrdiff_t)s_mem; }

static uint32_t s_r = 12345;
static uint32_t rnd(void) { s_r ^= s_r << 13; s_r ^= s_r >> 17; s_r ^= s_r << 5; return s_r; }
static uint32_t pick(uint32_t n) { return (rnd() >> 4) % n; }
static float f01(void) { return (float)(rnd() >> 8) / 16777216.0f; }

int host_texture_decode(const RdTexture *t, uint32_t face, uint32_t *out)
{
    uint32_t n = t->width * t->height, i;
    const uint32_t *in = (const uint32_t *)(s_mem + t->offset) + face * n;
    for (i = 0; i < n; i++) out[i] = in[i];
    return 1;
}

static int compare(const char *a, const char *b)
{
    FILE *f = fopen(a, "rb"), *g = fopen(b, "rb");
    static uint32_t p[SZ * SZ + 1], q[SZ * SZ + 1];
    int n = 0, off = 0, k, i, drawn = 0, wild = 0;                      /* wild: the odd programs' */
    if (!f || !g) { puts("FAIL no pictures"); return 1; }
    while (fread(p, 4, SZ * SZ + 1, f) == SZ * SZ + 1 && fread(q, 4, SZ * SZ + 1, g) == SZ * SZ + 1) {
        int bad = 0, most = 0, any = 0;
        for (i = 0; i < SZ * SZ; i++) {
            int d = 0;
            for (k = 0; k < 32; k += 8) { int e = abs((int)(p[i] >> k & 255) - (int)(q[i] >> k & 255)); if (e > d) d = e; }
            if (d > 3) bad++;
            if (d > most) most = d;
            any |= p[i] != p[0];
        }
        drawn += any;
        if (bad > SZ * SZ / 100 && (p[SZ * SZ] & 16)) wild++;
        else if (bad > SZ * SZ / 50) { off++; if (off <= 25) printf("FAIL setup %d (kind %u): %d pixels differ, by up to %d\n", n, p[SZ * SZ], bad, most); }
        n++;
    }
    printf("%d setups compared (%d with a picture), %d differ, and %d with such programs\n%d checks, %d failed\n", n, drawn, off, wild, n, off);
    return off != 0 || n < 100;
}

typedef struct { float p[4]; uint8_t d[4], s[4]; float t[4][4]; float n[3]; } Vtx;

int main(int argc, char **argv)
{
    static const RdNatAttr at[8] = { { 0, 2, 4, 0, 0 }, { 3, 0, 4, 0, 16 }, { 4, 0, 4, 0, 20 }, { 9, 2, 4, 0, 24 }, { 10, 2, 4, 0, 40 },
                                     { 11, 2, 4, 0, 56 }, { 12, 2, 4, 0, 72 }, { 2, 2, 3, 0, 88 } };
    static float consts[192][4];
    static uint32_t prog[64][12][4], out[SZ * SZ + 1];
    static int handle[64];
    uint32_t i, j, n, setups = argc > 3 ? (uint32_t)atoi(argv[3]) : 600;
    FILE *f;
    if (argc > 3 && !strcmp(argv[1], "cmp")) return compare(argv[2], argv[3]);
    s_mem = (uint8_t *)calloc(32, 1 << 20);
    for (i = 0; i < 2u << 20; i++) s_mem[0x400000 + i] = (uint8_t)rnd();
    /* smooth pictures too: a pixel's worth of difference in a coordinate shouldn't show */
    for (i = 0; i < 0x80000; i++) { uint32_t x = i & 31, y = i >> 5 & 31; ((uint32_t *)(s_mem + 0x400000))[i] = 0x01000000u * (128 + x * 4) | (x * 8) << 16 | (y * 8) << 8 | (128 + (x + y) * 2); }
    setenv("RECOMP_RENDERER", !strcmp(argv[1], "vk") ? "vulkan" : "opengl", 1);
    if (!render_active()) { puts("FAIL no renderer"); return 2; }
    if (strcmp(g_rb->name, !strcmp(argv[1], "vk") ? "VK" : "GL") && !strcmp(argv[1], "vk")) { puts("FAIL not Vulkan"); return 2; }
    f = fopen(argv[2], "wb");
    for (i = 0; i < 64; i++)                  /* vertex programs: results in colours and coordinates, then the position */
        for (j = 0; j < 12; j++) {
            uint32_t *I = prog[i][j], k, oa;
            static const uint32_t outs[7] = { 3, 4, 5, 9, 10, 11, 12 };
            for (k = 0; k < 3; k++) {
                const uint32_t mux = 1 + pick(3), in[5] = { 3, 9, 10, 11, 12 };
                I[k] = (mux == 3 ? 0 : mux) | pick(2) << 2 | (i & 1 ? pick(256) : 0x1Bu) << 3
                     | (mux == 1 ? pick(6) : mux == 2 ? in[pick(5)] : pick(192)) << 12;
            }
            oa = outs[pick(7)];
            I[0] |= oa << 20 | 1u << 28 | pick(2) << 29;
            /* the even ones without reciprocals, exponents and the like (no infinities) and without
             * equal components (a cube's direction on the line between two faces): what comes of
             * those is each driver's own */
            I[3] = (1 + pick(i & 1 ? 12 : 4)) | (i & 1 ? pick(8) : pick(2)) << 4 | pick(16) << 7 | pick(16) << 11 | pick(6) << 15 | pick(16) << 19;
            if (!(i & 1) && j >= 4) I[0] = (I[0] & ~(255u << 20)) | (3 + pick(3)) << 20;     /* ...or none written at all */
            if (!(i & 1) && j < 4) { I[0] = 2 | 0x1Bu << 3 | (9 + j) << 12 | (9 + j) << 20 | 1u << 28; I[3] = 1 | 15u << 19; }
            if (j == 11) { I[0] = 2 | 0x1Bu << 3 | 0u << 12 | 0u << 20 | 1u << 28; I[3] = 1 | 15u << 19; }
        }
    for (i = 0; i < 64; i++) handle[i] = render_vsh_new((const uint32_t (*)[4])prog[i], 12);
    if (getenv("AHEAD")) {                    /* what an earlier run wrote down, made first: no draw should wait then */
        unsigned made = 0, total = 0;
        s_setups = setups_count();
        s_setup_done = (uint8_t *)calloc(s_setups + 1, 1);
        setups_ahead(0, ~0ull);
        do { SDL_Delay(5); rb_pipes_ahead(&made, &total); } while (made < total);
        printf("%u setups known, %u pipelines made ahead, %u setups without their program\n", s_setups, made, s_setups_waiting);
    }
    for (n = 0; n < setups; n++) {
        RdState st;
        RdVsState vs;
        Vtx v[8];
        uint32_t idx[36], len = sizeof v, stride = sizeof v[0], kind = n & 3, pn = 0, stages = 1 + pick(4);
        const uint8_t *src = (const uint8_t *)v;
        memset(&st, 0, sizeof st); memset(&vs, 0, sizeof vs);
        for (i = 0; i < 192; i++) for (j = 0; j < 4; j++) consts[i][j] = f01() * 2.0f - 0.5f;
        st.surf_va = 0x100000; st.pitch = SZ * 4; st.bpp = 4; st.width = st.height = SZ; st.surf_has_alpha = (int)(n >> 2 & 1);
        st.clip_w = st.clip_h = SZ; st.zeta_key = 0x200000; st.zmax = 16777215.0f;
        render_clear(&st, 0xF3, 0xFF203040u, 8388607.0f, 1);
        st.color_mask = 0x01010101; st.hud[2] = 1.0f;
        st.depth_test = pick(4) != 0; st.depth_mask = pick(2); st.depth_func = 0x0203;
        if (!pick(4)) { st.stencil_test = 1; st.stencil_func = 0x0202; st.stencil_ref = 1; st.stencil_mask = st.stencil_wmask = 255; st.stencil_fail = st.stencil_zfail = 0x1E00; st.stencil_zpass = 0x1E02; }
        if (pick(2)) { static const uint32_t s[4] = { 0x0302, 1, 0x0306, 0x8003 }, d[4] = { 0x0303, 1, 0, 0x8004 }; i = pick(4); st.blend_enable = 1; st.blend_sfactor = s[i]; st.blend_dfactor = d[i]; st.blend_equation = 0x8006; st.blend_color = rnd(); }
        if (!pick(6)) { st.cull_enable = 1; st.cull_face = 0x0405; st.front_face = 0x0900 + pick(2); }
        if (!pick(4)) { st.poly_offset = 1; st.poly_factor = -1.0f; st.poly_units = -4.0f; }
        if (!pick(6)) { st.alpha_test = 1; st.alpha_func = 0x0204; st.alpha_ref = 64; }
        st.zdirect_off = !pick(4);
        st.rc_seen = pick(5) != 0;
        st.rc.control = stages | pick(2) << 12 | pick(2) << 16;
        for (i = 0; i < 8; i++) {
            /* inputs: registers 1..0xF, mapping 0..7, alpha bit; outputs into r0/r1/t0.. */
            uint32_t w[4] = { 0, 0, 0, 0 };
            static const uint8_t regs[10] = { 1, 2, 4, 5, 8, 9, 10, 11, 12, 13 };
            for (j = 0; j < 4; j++) { w[0] |= (regs[pick(10)] | pick(2) << 4 | pick(8) << 5) << (j * 8); w[1] |= (regs[pick(10)] | pick(2) << 4 | pick(8) << 5) << (j * 8); }
            st.rc.color_icw[i] = w[0]; st.rc.alpha_icw[i] = w[1];
            st.rc.color_ocw[i] = (i == stages - 1 ? 12u << 8 : (12u + pick(2)) << 4) | pick(3) << 15; st.rc.alpha_ocw[i] = i == stages - 1 ? 12u << 8 : (12u + pick(2)) << 4;
            st.rc.factor0[i] = rnd(); st.rc.factor1[i] = rnd();
        }
        st.rc.final0 = pick(2) ? 0x130C0300u : 0x000C0000u; st.rc.final1 = 0x00001C80u; st.rc.final_c0 = rnd(); st.rc.final_c1 = rnd();
        for (i = 0; i < 4; i++) {
            RdTexture *t = &st.tex[i];
            t->cube = !pick(5);
            t->valid = pick(5) != 0; t->offset = 0x400000 + 0x20000 * i; t->width = t->height = 32; t->pitch = 128; t->color = 6; t->levels = 6;
            t->filter = (1 + pick(6)) << 16 | (1 + pick(2)) << 24; t->addr_u = 1 + pick(3); t->addr_v = 1 + pick(3); t->normalised = 1;
            t->bytes = 32 * 32 * 4 * (t->cube ? 6 : 1); t->face_stride = 4096;
            st.rc.stage_program |= (t->valid ? t->cube ? 3u : (i && !pick(4)) ? 6u : 1u : 0u) << (i * 5);
            for (j = 0; j < 4; j++) st.rc.bump_mat[i][j] = f01() * 0.2f;
            st.rc.bump_ls[i][0] = 0.5f; st.rc.bump_ls[i][1] = 0.1f;
        }
        for (i = 0; i < 4; i++) st.fog_color[i] = f01();
        vs.fog_enable = (int32_t)pick(2); vs.fog_mode = 0x2601; vs.fog_param[0] = 1.5f; vs.fog_param[1] = -1.0f;
        vs.consts = &consts[0][0]; vs.const_gen = n + 1; vs.present = 0xFFFF;
        if (kind == 0) {
            vs.mode = RD_VS_FF;
            for (i = 0; i < 16; i++) vs.ff.composite[i] = vs.ff.mv[0][i] = vs.ff.inv_mv0[i] = i % 5 == 0 ? 1.0f : 0.0f;
            for (j = 0; j < 4; j++) for (i = 0; i < 16; i++) vs.ff.texmat[j][i] = i % 5 == 0 ? 0.9f : 0.05f;
            for (j = 0; j < 4; j++) vs.ff.texmat_on[j] = (int32_t)pick(2);
            consts[59][0] = consts[59][1] = consts[59][2] = consts[59][3] = 0.0f;
            vs.ff.lighting = (int32_t)pick(2); vs.ff.light_enable = 0x5; vs.ff.mat_alpha = 0.8f; vs.ff.specular_on = pick(2);
            for (j = 0; j < 8; j++) for (i = 0; i < 3; i++) { vs.ff.l_amb[j][i] = 0.1f; vs.ff.l_dif[j][i] = f01(); vs.ff.l_spc[j][i] = f01(); vs.ff.l_half[j][i] = 0.577f; vs.ff.l_dir[j][i] = 0.577f; vs.ff.l_att[j][i] = i ? 0.0f : 1.0f; vs.ff.l_range[j] = 1000.0f; }
        } else {
            vs.mode = RD_VS_PROGRAM; vs.prog = (const uint32_t (*)[4])prog[pn = n / 4 % 4 ? pick(32) * 2 : pick(64)]; vs.vsh = handle[pn]; vs.nins = 12; vs.prog_gen = n; vs.exact = kind == 3;
        }
        for (i = 0; i < 8; i++) {             /* two quads, the second smaller, tilted, in perspective */
            const int q = i >= 4, r = (i & 3) == 1 || (i & 3) == 2, t = (i & 3) >= 2;
            v[i].p[0] = q ? (r ? 60.3f : 10.2f) : (r ? 64.0f : 0.0f); v[i].p[1] = q ? (t ? 55.7f : 7.4f) : (t ? 64.0f : 0.0f);
            v[i].p[2] = q ? 4000000.0f + (float)r * 6000000.0f : 7000000.0f; v[i].p[3] = q ? 1.0f + (float)t * 2.0f : 1.0f;
            for (j = 0; j < 4; j++) { v[i].d[j] = (uint8_t)rnd(); v[i].s[j] = (uint8_t)rnd(); }
            for (j = 0; j < 4; j++) { v[i].t[j][0] = (float)r * 1.7f + 0.1f; v[i].t[j][1] = (float)t * 1.3f - 0.2f; v[i].t[j][2] = 0.4f; v[i].t[j][3] = 1.0f; }
            v[i].n[0] = 0.0f; v[i].n[1] = 0.6f; v[i].n[2] = 0.8f;
        }
        for (i = 0; i < 2; i++) { static const uint32_t q[6] = { 0, 1, 2, 0, 2, 3 }; for (j = 0; j < 6; j++) idx[i * 6 + j] = i * 4 + q[j]; }
        if (getenv("KEPT") && n % 3) {        /* its vertices kept on the GPU, among others that aren't */
            RenderKept kept;
            if (n % 100 == 50)
                render_keep_none();
            if (!render_keep(src, len, stride, idx, 12, &kept) || !render_map_kept(8, at, NULL, stride, &kept))
                printf("FAIL: not kept\n");
            render_draw_raw(&st, &vs, NULL, kept.n);
        } else if (render_map_native(8, at, NULL, 1, &src, &len, &stride))
            render_draw_raw(&st, &vs, idx, 12);
        memset(out, 0, sizeof out);
        if (s_cur) rb_target_read(s_cur->target, SZ, SZ, out);
        out[SZ * SZ] = kind | (pn & 1) << 4;
        fwrite(out, 4, SZ * SZ + 1, f);
        if (getenv("SETUPS"))
            printf("setup %u: kind %u prog %u stages %u rc %d | tex %05X cube %d%d%d%d filter %X %X %X %X | blend %d %X stencil %u zdirect_off %u fog %d\n", n, kind, pn, stages, st.rc_seen,
                   st.rc.stage_program, st.tex[0].cube, st.tex[1].cube, st.tex[2].cube, st.tex[3].cube, st.tex[0].filter >> 16, st.tex[1].filter >> 16,
                   st.tex[2].filter >> 16, st.tex[3].filter >> 16, st.blend_enable, st.blend_sfactor, st.stencil_test, st.zdirect_off, vs.fog_enable);
        if (n % 20 == 19) render_end_frame();
    }
    fclose(f);
    { char b[1024]; if (rb_call_stats(b, sizeof b, setups)) printf("%s\n", b); }
    printf("%u setups drawn\n", setups);
    fflush(stdout);
    _Exit(0);
}
