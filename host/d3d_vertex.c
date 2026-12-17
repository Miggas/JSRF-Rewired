/* port/host/d3d_vertex.c -- a draw's vertex shader from Direct3D (Xbox): which program runs (packed
   as the renderer takes it), the inputs it reads, the vertex arrays as the library's SetStateVB /
   SetStateUP lay them out, the fog mode and parameters as LazySetSpecFogCombiner derives them, and
   for fixed function the matrices, texture coordinates and lights (port_ff_build, src/D3D/d3d_ff.cpp).
   Checked against the decoded GPU commands at 200,000 draws (p50-p59) before it was used. */
#include <stdlib.h>
#include <math.h>
#include "d3d_native.h"

void *__cdecl port_d3d_streams(void);              /* D3D::g_Stream[16] (draw.cpp) */
uint8_t *__cdecl port_d3d_slot_mapping(void);      /* g_SlotMapping[32] */

enum { RS_FOGTABLEMODE = 83, RS_FOGSTART, RS_FOGEND, RS_FOGDENSITY };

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

/* the port's own passthrough programs (src/D3D/d3d_pixel.cpp) since p201; the swap's copy keeps
   the library's */
void d3dn_passthrough(NativeDraw *d)
{
    uint32_t n = 0;
    const uint32_t (*own)[4];
    if (d->mode != 3)
        return;
    if (d->kind != 6 && (own = port_d3d_passthrough(&n)) != NULL && n) {
        static uint32_t prog[VSH_SLOTS][4];
        memcpy(prog, own, n * 16);
        memset(prog[n], 0, 16);
        d->prog = program_entry((const uint32_t (*)[4])prog, 0, d);
    } else if (g_pass_n)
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

/* ---- step 5.4's check: what the port's Direct3D gives for a draw's vertices (src/D3D/d3d_shader.cpp,
   port_d3d_vertex_view) against the library's, after its state flush; the library's is still the one
   drawn. Only what the draw reads: not the swap's copy (the library's own, with its own shader), a
   slot's place only when it is used, the passthrough program's c[0]/c[1] only for it, c[58] only
   for programs and passthrough, the rest of the 192 only for programs (fixed function reads c[59]
   to c[62] of them); the library refreshes those as the state they depend on changes, the port
   works them out at the draw that reads them, so in between they differ unread ---- */
static uint32_t g_vxc_draws, g_vxc_differ, g_vxc_next = 1000;

static int vxc_first(const char *what, uint32_t n)
{
    static const char *seen[48];
    static uint32_t seen_n[48];
    static int count;
    int i;
    for (i = 0; i < count; i++)
        if (seen[i] == what && seen_n[i] == n) return 0;
    if (count >= 40) return 0;
    seen[count] = what;
    seen_n[count++] = n;
    return 1;
}

static int vxc(const char *what, uint32_t n, uint32_t lib, uint32_t own, uint32_t kind)
{
    if (lib == own) return 1;
    if (vxc_first(what, n))
        port_log("d3d check: vertices: %s[%u]: library 0x%x, port 0x%x (draw %u, kind %u)\n", what, n, lib, own,
                 g_vxc_draws + 1, kind);
    return 0;
}

/* The library's, as a view: for the swap's copy (its own shader) and for the check */
static int vertex_view_library(void *dev, PortD3DVertexView *v)
{
    const void *vsh = DEV_PTR(dev, DEV_VSHADER);
    uint32_t i, j;
    if (!vsh)
        return 0;
    v->ready = 1;
    v->flags = VSH_FLAGS(vsh);
    v->dimensionality = *(const uint32_t *)((const uint8_t *)vsh + 16);
    for (i = 0; i < 16; i++)
        for (j = 0; j < 3; j++)
            v->slot[i][j] = VSH_SLOT(vsh, i)[j];
    memcpy(v->mapping, port_d3d_slot_mapping(), 32);
    memcpy(v->stream, port_d3d_streams(), sizeof v->stream);
    v->index_base = DEV_U32(dev, DEV_INDEXBASE);
    v->program = (const uint32_t (*)[4])((uint8_t *)dev + DEV_VSSLOTS);
    v->program_start = DEV_U32(dev, DEV_VSSTART);
    v->constants = (const float (*)[4])d3dn_constants(NULL);
    return 1;
}

/* What a draw reads for its vertices: the port's (src/D3D/d3d_shader.cpp) since p200, but for the
   swap's copy; the constants still the library's (with the swap, 5.5) */
static int vertex_view(void *dev, const NativeDraw *d, PortD3DVertexView *v)
{
    if (d->kind != 6) {
        port_d3d_vertex_view(v);
        if (v->ready)
            return 1;
    }
    return vertex_view_library(dev, v);
}

void d3dn_vertex_check(void *dev, const NativeDraw *d)
{
    PortD3DVertexView v, lib;
    const uint32_t *lc, *pc;
    uint32_t i, j, flags, ok = 1;
    port_d3d_vertex_view(&v);
    if (!v.ready || d->kind == 6 || !vertex_view_library(dev, &lib))
        return;
    lc = (const uint32_t *)lib.constants;
    flags = lib.flags;
    ok &= vxc("shader flags", 0, flags, v.flags, d->kind);
    ok &= vxc("texture coordinate sizes", 0, lib.dimensionality, v.dimensionality, d->kind);
    for (i = 0; i < 16; i++) {
        ok &= vxc("slot size and type", i, lib.slot[i][2], v.slot[i][2], d->kind);
        if (lib.slot[i][2] != SIZEANDTYPE_DISABLED)
            for (j = 0; j < 2; j++)
                ok &= vxc(j == 0 ? "slot stream" : "slot offset", i, lib.slot[i][j], v.slot[i][j], d->kind);
    }
    for (i = 0; i < 32; i++)
        ok &= vxc("slot mapping", i, lib.mapping[i], v.mapping[i], d->kind);
    for (i = 0; i < 16; i++) {
        ok &= vxc("stream stride", i, lib.stream[i].stride, v.stream[i].stride, d->kind);
        ok &= vxc("stream buffer", i, (uint32_t)(uintptr_t)lib.stream[i].vb, (uint32_t)(uintptr_t)v.stream[i].vb, d->kind);
    }
    ok &= vxc("index base", 0, lib.index_base, v.index_base, d->kind);
    if (flags & VSHF_PROGRAM) {
        ok &= vxc("program start", 0, lib.program_start, v.program_start, d->kind);
        for (i = 0; i < VSH_SLOTS * 4; i++)
            ok &= vxc("program word", i, lib.program[i / 4][i % 4], v.program[i / 4][i % 4], d->kind);
    }
    pc = (const uint32_t *)v.constants;
    for (i = 0; i < 208 * 4; i++) {
        uint32_t row = i / 4;
        if (row < 2 && !(flags & VSHF_PASSTHROUGH))
            continue;
        if (row == 58 && !(flags & (VSHF_PASSTHROUGH | VSHF_PROGRAM)))
            continue;
        if (row >= 2 && row < 192 && row != 58 && !(flags & VSHF_PROGRAM) && (row < 59 || row > 62))
            continue;
        ok &= vxc(i < 192 * 4 ? "constant word" : "attribute word", i < 192 * 4 ? i : i - 192 * 4, lc[i], pc[i], d->kind);
    }
    g_vxc_draws++;
    if (!ok) g_vxc_differ++;
    if (g_vxc_draws == g_vxc_next) {
        port_log("d3d check: vertices: %u draws compared, %u differ\n", g_vxc_draws, g_vxc_differ);
        g_vxc_next = g_vxc_next < 1000000 ? g_vxc_next * 10 : g_vxc_next + 1000000;
    }
}

void d3dn_vertex(void *dev, NativeDraw *d)
{
    const uint32_t *rs = D3D__RenderState;
    PortD3DVertexView view, *v = &view;
    int have = vertex_view(dev, d, v);
    uint32_t flags = have ? v->flags : 0, i, kind = d->kind;

    d->mode = (flags & VSHF_PROGRAM) ? RD_VS_PROGRAM : (flags & VSHF_PASSTHROUGH) ? 3 : RD_VS_FF;
    d->prog = 0xFFFF;
    d->nins = d->need = 0;
    d->cxt_write = (flags & VSHF_WRITE) != 0;
    if (d->mode == RD_VS_PROGRAM)
        d->prog = program_entry(v->program, v->program_start, d);
    else if (d->mode == RD_VS_FF)
        port_ff_build(&d->ff, flags, have ? v->dimensionality : 0);   /* src/D3D/d3d_ff.cpp */

    /* the vertex arrays: attribute i is the shader's slot g_SlotMapping[i] */
    d->layout = 0;
    d->has_off = 0;
    if (have && kind >= 1 && kind <= 4) {   /* the game sets no direct input (SetVertexShaderInput) */
        const uint8_t *map = v->mapping + (flags & VSHF_PROGRAM);
        uint32_t ib = kind == 4 ? v->index_base : 0;
        d->layout = kind >= 3 ? 2 : 1;
        for (i = 0; i < 16; i++) {
            const uint32_t *sl = v->slot[map[i] & 15];
            const PortD3DStream *st = &v->stream[sl[0] & 15];
            uint32_t sat = sl[2];
            d->fmt[i] = kind >= 3 ? sat + (st->stride << 8) : sat;
            if (kind >= 3 && sat != SIZEANDTYPE_DISABLED && st->vb) {
                d->off[i] = d3dn_gpu_va(((const uint32_t *)st->vb)[1] + sl[1] + st->offset + ib * st->stride);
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
