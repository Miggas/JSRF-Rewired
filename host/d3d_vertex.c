/* port/host/d3d_vertex.c -- a draw's vertex shader from Direct3D (Xbox): which program runs (packed
   as the renderer takes it), the inputs it reads, the vertex arrays as the library's SetStateVB /
   SetStateUP lay them out, the fog mode and parameters as LazySetSpecFogCombiner derives them, and
   for fixed function the matrices, texture coordinates and lights (port_d3d_ff, XDK/D3D/lazy.cpp).
   Checked against the decoded GPU commands at 200,000 draws (p50-p59) before it was used. */
#include <stdlib.h>
#include <math.h>
#include "d3d_native.h"

void *__cdecl port_d3d_streams(void);              /* D3D::g_Stream[16] (draw.cpp) */
uint8_t *__cdecl port_d3d_slot_mapping(void);      /* g_SlotMapping[32] */

enum { RS_FOGTABLEMODE = 83, RS_FOGSTART, RS_FOGEND, RS_FOGDENSITY };

/* ---- step 5's check: the port's own fixed-function state (src/D3D/d3d_ff.cpp) against the
   library's, at every fixed-function draw; the library's is still the one drawn ---- */
void __cdecl port_ff_build(PortFF *o, uint32_t vs_flags, uint32_t vs_dimensions);

static uint32_t g_ffc_draws, g_ffc_differ, g_ffc_logged, g_ffc_next = 1000;

/* the values of one array agree within a part in 500 of the array's largest (the library's square
   roots and reciprocals are approximations) */
static int ffc_same(const char *what, int n, const float *lib, const float *own, int count)
{
    float big = 1e-6f, tol;
    int i;
    for (i = 0; i < count; i++) {
        if (fabsf(lib[i]) > big) big = fabsf(lib[i]);
        if (fabsf(own[i]) > big) big = fabsf(own[i]);
    }
    tol = big * 2e-3f;
    for (i = 0; i < count; i++)
        if (!(fabsf(lib[i] - own[i]) <= tol)) {
            if (g_ffc_logged < 12) {
                g_ffc_logged++;
                port_log("d3d check: fixed function: %s[%d] element %d: library %g, port %g\n", what, n, i,
                         (double)lib[i], (double)own[i]);
            }
            return 0;
        }
    return 1;
}

static int ffc_word(const char *what, int n, uint32_t lib, uint32_t own)
{
    if (lib == own) return 1;
    if (g_ffc_logged < 12) {
        g_ffc_logged++;
        port_log("d3d check: fixed function: %s[%d]: library 0x%x, port 0x%x\n", what, n, lib, own);
    }
    return 0;
}

static void ff_check(const PortFF *lib, uint32_t vs_flags, uint32_t vs_dim)
{
    static PortFF own;
    int ok = 1, i, n;
    memset(&own, 0, sizeof own);
    port_ff_build(&own, vs_flags, vs_dim);
    ok &= ffc_word("skin", 0, lib->skin, own.skin);
    ok &= ffc_word("matrices", 0, lib->matrices, own.matrices);
    ok &= ffc_word("inverse", 0, lib->inverse, own.inverse);
    if (lib->matrices && lib->skin == own.skin) {
        for (i = 0; i < (lib->skin ? 4 : 1); i++) ok &= ffc_same("model-view", i, lib->mv[i], own.mv[i], 16);
        ok &= ffc_same("composite", 0, lib->composite, own.composite, 16);
        if (lib->inverse == 1 && own.inverse == 1) ok &= ffc_same("inverse model-view", 0, lib->inv_mv0, own.inv_mv0, 12);
    }
    for (i = 0; i < 4; i++) {
        ok &= ffc_word("texgen", i, lib->texgen[i][0], own.texgen[i][0]);
        ok &= ffc_word("texture matrix on", i, lib->texmat_on[i], own.texmat_on[i]);
        if (lib->texmat_on[i] == 1 && own.texmat_on[i] == 1) ok &= ffc_same("texture matrix", i, lib->texmat[i], own.texmat[i], 16);
    }
    ok &= ffc_word("lighting", 0, lib->lighting, own.lighting);
    if (lib->lighting && own.lighting) {
        ok &= ffc_word("colour material", 0, lib->color_material, own.color_material);
        ok &= ffc_word("lights", 0, lib->nlights, own.nlights);
        ok &= ffc_word("light kinds", 0, lib->enable_mask, own.enable_mask);
        ok &= ffc_same("scene ambient", 0, lib->scene_ambient, own.scene_ambient, 3);
        ok &= ffc_same("emission", 0, lib->emission, own.emission, 3);
        ok &= ffc_same("material alpha", 0, &lib->mat_alpha, &own.mat_alpha, 1);
        for (n = 0; n < (int)lib->nlights && n < (int)own.nlights; n++) {
            ok &= ffc_same("light ambient", n, lib->l_amb[n], own.l_amb[n], 3);
            ok &= ffc_same("light diffuse", n, lib->l_dif[n], own.l_dif[n], 3);
            ok &= ffc_same("light specular", n, lib->l_spc[n], own.l_spc[n], 3);
            if (((lib->enable_mask >> (n * 2)) & 3) == 1) {
                ok &= ffc_same("light direction", n, lib->l_dir[n], own.l_dir[n], 3);
                ok &= ffc_same("light half vector", n, lib->l_half[n], own.l_half[n], 3);
            } else {
                ok &= ffc_same("light position", n, lib->l_pos[n], own.l_pos[n], 3);
                ok &= ffc_same("light range", n, &lib->l_range[n], &own.l_range[n], 1);
                ok &= ffc_same("light attenuation", n, lib->l_att[n], own.l_att[n], 3);
            }
        }
    }
    g_ffc_draws++;
    if (!ok) g_ffc_differ++;
    if (g_ffc_draws == g_ffc_next) {
        port_log("d3d check: fixed function: %u draws compared, %u differ\n", g_ffc_draws, g_ffc_differ);
        g_ffc_next = g_ffc_next < 1000000 ? g_ffc_next * 10 : g_ffc_next + 1000000;
    }
}

/* The programs, packed as the renderer takes them, by content: a draw names its entry. The game
   uses a few dozen; an entry is only ever replaced by a program not seen before. */
#define PROGS 256
typedef struct { uint32_t hash, n, gen; uint32_t w[VSH_SLOTS][4]; } Prog;
static Prog *g_progs;
static uint32_t g_prog_next, g_prog_gen;

int d3dn_vertex_init(void)
{
    g_progs = (Prog *)calloc(PROGS, sizeof(Prog));
    return g_progs != NULL;
}

static uint32_t hash_words(const uint32_t *w, size_t n)
{
    uint32_t h = 2166136261u;
    while (n--) h = (h ^ *w++) * 16777619u;
    return h;
}

/* The program at slot `start` of a program image, packed, into the cache; its entry */
static uint16_t program_entry(const uint32_t (*slots)[4], uint32_t start, NativeDraw *d)
{
    static uint32_t pk[VSH_SLOTS][4];
    uint32_t i;
    int n = vsh_pack_program(slots, start, pk);
    d->nins = (uint32_t)(n > 0 ? n : 0);
    d->prog_hash = hash_words(&pk[0][0], d->nins * 4);
    d->need = vsh_program_inputs(slots, start);
    if (n <= 0)
        return 0xFFFF;
    for (i = 0; i < PROGS; i++)
        if (g_progs[i].n == (uint32_t)n && g_progs[i].hash == d->prog_hash
                && !memcmp(g_progs[i].w, pk, (size_t)n * 16))
            return (uint16_t)i;
    i = g_prog_next++ % PROGS;
    g_progs[i].n = 0;                        /* not a match while it is being filled */
    memcpy(g_progs[i].w, pk, (size_t)n * 16);
    g_progs[i].hash = d->prog_hash;
    g_progs[i].gen = 0x40000000u + ++g_prog_gen;
    g_progs[i].n = (uint32_t)n;
    return (uint16_t)i;
}

/* The passthrough program (XYZRHW vertices: positions already on the screen), as
   CommonSetPassthroughProgram loads it for the fog in use; it may be chosen while the library
   flushes its state, so a draw takes it after (d3dn_passthrough, from port_native_draw_vertices) */
static uint32_t g_pass[VSH_SLOTS][4];
static uint32_t g_pass_n;

void __cdecl port_native_passthrough(const uint32_t *slots, uint32_t count)
{
    if (count > VSH_SLOTS)
        count = VSH_SLOTS;
    memcpy(g_pass, slots, count * 16);
    if (count < VSH_SLOTS)
        memset(g_pass[count], 0, 16);        /* no instruction past the last: the end */
    g_pass_n = count;
}

void d3dn_passthrough(NativeDraw *d)
{
    if (d->mode == 3 && g_pass_n)
        d->prog = program_entry((const uint32_t (*)[4])g_pass, 0, d);
}

/* The draw's program as the renderer takes it, and its generation; NULL when the entry has been
   taken by another program since */
const uint32_t (*d3dn_program(const NativeDraw *d, uint32_t *gen))[4]
{
    const Prog *p;
    if (d->prog == 0xFFFF)
        return NULL;
    p = &g_progs[d->prog];
    if (p->hash != d->prog_hash || p->n != d->nins || !p->n)
        return NULL;
    if (gen) *gen = p->gen;
    return (const uint32_t (*)[4])p->w;
}

/* The inputs fixed function reads: position, the colours, fog and texture coordinates, the
   weights when skinning, the normal when lighting or generating from it */
uint32_t d3dn_ff_need(const PortFF *ff)
{
    uint32_t need = (1u << 0) | (1u << 3) | (1u << 4) | (0xFu << 9), a;
    if (ff->skin) need |= 1u << 1;
    if (ff->lighting) need |= 1u << 2;
    for (a = 0; a < 4; a++)
        if (ff->texgen[a][0] == 0x2402 || ff->texgen[a][0] == 0x8511 || ff->texgen[a][0] == 0x8512)
            need |= 1u << 2;
    return need;
}

void d3dn_vertex(void *dev, NativeDraw *d)
{
    const uint32_t *rs = D3D__RenderState;
    const void *vsh = DEV_PTR(dev, DEV_VSHADER);
    uint32_t flags = vsh ? VSH_FLAGS(vsh) : 0, i, kind = d->kind;

    d->mode = (flags & VSHF_PROGRAM) ? RD_VS_PROGRAM : (flags & VSHF_PASSTHROUGH) ? 3 : RD_VS_FF;
    d->prog = 0xFFFF;
    d->nins = d->need = 0;
    d->cxt_write = (flags & VSHF_WRITE) != 0;
    if (d->mode == RD_VS_PROGRAM)
        d->prog = program_entry((const uint32_t (*)[4])((uint8_t *)dev + DEV_VSSLOTS),
                                DEV_U32(dev, DEV_VSSTART), d);
    else if (d->mode == RD_VS_FF) {
        port_d3d_ff(&d->ff);
        ff_check(&d->ff, flags, vsh ? *(const uint32_t *)((const uint8_t *)vsh + 16) : 0);
    }

    /* the vertex arrays: attribute i is the shader's slot g_SlotMapping[i] */
    d->layout = 0;
    d->has_off = 0;
    if (vsh && kind >= 1 && kind <= 4 && !(D3D__DirtyFlags & DIRTY_DIRECT_INPUT)) {
        const uint8_t *map = port_d3d_slot_mapping() + (flags & VSHF_PROGRAM);
        const Stream *strm = (const Stream *)port_d3d_streams();
        uint32_t ib = kind == 4 ? DEV_U32(dev, DEV_INDEXBASE) : 0;
        d->layout = kind >= 3 ? 2 : 1;
        for (i = 0; i < 16; i++) {
            const uint32_t *sl = VSH_SLOT(vsh, map[i] & 15);
            const Stream *st = &strm[sl[0] & 15];
            uint32_t sat = sl[2];
            d->fmt[i] = kind >= 3 ? sat + (st->stride << 8) : sat;
            if (kind >= 3 && sat != SIZEANDTYPE_DISABLED && st->vb) {
                d->off[i] = d3dn_gpu_va(st->vb[1] + sl[1] + st->offset + ib * st->stride);
                d->has_off |= 1u << i;
            } else if (kind <= 2 && sat != SIZEANDTYPE_DISABLED) {
                /* an UP draw's vertices are the call's own, stream 0: the offset in a vertex;
                   the stride and the data come with them (port_native_draw_up) */
                if (sl[0] & 15)
                    d->layout = 0;
                d->off[i] = sl[1];
                d->has_off |= 1u << i;
            }
        }
    }

    /* fog */
    d->fog_enable = rs[RS_FOGENABLE] != 0;
    d->fog_mode = 0;
    d->fog_param[0] = d->fog_param[1] = 0.0f;
    if (d->fog_enable) {
        uint32_t tm = rs[RS_FOGTABLEMODE];
        float start = F(rs[RS_FOGSTART]), end = F(rs[RS_FOGEND]), density = F(rs[RS_FOGDENSITY]);
        float bias, scale;
        if (tm == 0) {                       /* D3DFOG_NONE: the vertex's own fog */
            bias = 1.0f;
            scale = 1.0f;
            d->fog_mode = 0x2601;
        } else if (tm == 3) {                /* D3DFOG_LINEAR */
            float ls = end != start ? 1.0f / (end - start) : 8192.0f;
            bias = 1.0f + end * ls;
            scale = -ls;
            d->fog_mode = 0x2601;
        } else if (tm == 1) {                /* D3DFOG_EXP */
            bias = 1.5f;
            scale = -density * (1.0f / (2.0f * 5.5452f));
            d->fog_mode = 0x0800;
        } else {                             /* D3DFOG_EXP2 */
            bias = 1.5f;
            scale = -density * (1.0f / (2.0f * 2.354824834249885f));
            d->fog_mode = 0x0801;
        }
        d->fog_param[0] = bias;
        d->fog_param[1] = scale;
    }
}
