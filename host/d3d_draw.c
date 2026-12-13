/* port/host/d3d_draw.c -- a draw straight to the renderer, from Direct3D's description of it.

   A draw (DrawVertices, DrawIndexedVertices, the UP draws, Begin/End and the swap's copy:
   d3d_native.c) whose vertex shader the renderer runs:
   the state (d3d_state.c), the program or fixed-function pipeline, the constants and the attributes'
   values (d3d_vertex.c, d3d_constants.c), and the vertex arrays copied as the game stored them
   into the renderer's vertex ring (render_map_native), then render_draw_raw. An indexed draw
   that uses a scattered few of a large buffer's vertices has just those gathered, in the order
   first used, and its indices renumbered.

   Widescreen: host/screen.cpp. Not yet here: the recomp's HUD scale; the see-through fix is the
   renderer's own and applies. A draw this cannot take returns why, and is
   not drawn. Points and lines are not drawn (nor were they by the recomp's executor). */
#include <stdlib.h>
#include "d3d_native.h"

#define MAX_IDX 131072u
static uint32_t g_tri[MAX_IDX * 3];

/* Gathering a scattered draw's vertices: g_used, the vertices in the order first used; g_new,
   each one's new number, valid where g_seen holds this draw's mark (indices are 16-bit) */
static uint32_t g_used[MAX_IDX], g_cidx[MAX_IDX], g_new[65536], g_seen[65536], g_mark;
static uint8_t *g_gather;
static size_t g_gather_size;

/* The draw's vertices numbered from 0: the stored run from lo (1), or for a draw that uses a
   scattered few of them, those gathered (2, *used of them, g_used); 0 if it cannot be done */
static int renumber(const uint32_t *idx, uint32_t n, uint32_t lo, uint32_t hi, uint32_t *used)
{
    uint32_t i, u = 0;
    if (hi - lo + 1 <= 2 * n + 64) {
        for (i = 0; i < n; i++)
            g_cidx[i] = idx[i] - lo;
        *used = hi - lo + 1;
        return 1;
    }
    if (hi > 0xFFFFu)
        return 0;
    if (!++g_mark) {                         /* the marks wrapped: start them over */
        memset(g_seen, 0, sizeof g_seen);
        g_mark = 1;
    }
    for (i = 0; i < n; i++) {
        uint32_t v = idx[i];
        if (g_seen[v] != g_mark) {
            g_seen[v] = g_mark;
            g_new[v] = u;
            g_used[u++] = v;
        }
        g_cidx[i] = g_new[v];
    }
    *used = u;
    return 2;
}

/* Room for a draw's gathered streams, before any is gathered (growing moves the buffer) */
static int gather_room(size_t bytes)
{
    uint8_t *b;
    if (bytes <= g_gather_size)
        return 1;
    if (!(b = (uint8_t *)realloc(g_gather, bytes)))
        return 0;
    g_gather = b;
    g_gather_size = bytes;
    return 1;
}

/* One stream's used vertices copied together, a stride apart, into the gather buffer at *at */
static const uint8_t *gather(const uint8_t *src, uint32_t stride, uint32_t bytes, uint32_t u, size_t *at)
{
    uint8_t *dst = g_gather + *at;
    uint32_t i;
    for (i = 0; i < u; i++)
        memcpy(dst + (size_t)i * stride, src + (size_t)g_used[i] * stride, bytes);
    *at += (size_t)u * stride;
    return dst;
}

/* bytes one element of an array input takes (NV097 types: 0 D3DCOLOR, 2 float, 4 unsigned byte,
   5 short) */
static uint32_t elem_bytes(uint32_t type, uint32_t size)
{
    switch (type) {
    case 0:  return 4;
    case 2:  return 4 * size;
    case 4:  return size;
    default: return 2 * size;
    }
}

/* The primitive as a triangle list over the renumbered vertices, wound as the GPU winds it */
static uint32_t triangles(uint32_t prim, const uint32_t *idx, uint32_t n)
{
    uint32_t i, m = 0;
#define TRI(a, b, c) do { g_tri[m++] = idx[a]; g_tri[m++] = idx[b]; g_tri[m++] = idx[c]; } while (0)
    switch (prim) {
    case 5:                                  /* triangles */
        for (i = 0; i + 2 < n; i += 3) TRI(i, i + 1, i + 2);
        break;
    case 6:                                  /* triangle strip */
        for (i = 0; i + 2 < n; i++) {
            if (i & 1) TRI(i + 1, i, i + 2);
            else       TRI(i, i + 1, i + 2);
        }
        break;
    case 7: case 10:                         /* triangle fan, polygon */
        for (i = 1; i + 1 < n; i++) TRI(0, i, i + 1);
        break;
    case 8:                                  /* quads */
        for (i = 0; i + 3 < n; i += 4) {
            TRI(i, i + 1, i + 2);
            TRI(i, i + 2, i + 3);
        }
        break;
    case 9:                                  /* quad strip */
        for (i = 0; i + 3 < n; i += 2) {
            TRI(i, i + 1, i + 3);
            TRI(i, i + 3, i + 2);
        }
        break;
    default:                                 /* points and lines: not drawn */
        break;
    }
#undef TRI
    return m;
}

static void vs_ff(const PortFF *ff, RdVsState *vs)
{
    static const float ident[16] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
    unsigned i;
    vs->ff.skin_mode = (int32_t)ff->skin;
    memcpy(vs->ff.mv[0], ff->mv[0], sizeof vs->ff.mv[0]);
    if (ff->skin) memcpy(vs->ff.mv[1], ff->mv[1], 3 * sizeof vs->ff.mv[0]);
    memcpy(vs->ff.composite, ff->composite, sizeof vs->ff.composite);
    if (ff->inverse == 1) memcpy(vs->ff.inv_mv0, ff->inv_mv0, sizeof ff->inv_mv0);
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

/* p147, diagnostic: a vertex program draw's triangles worked out on the CPU, as Jet2's plain vertex
   program 0 does (position v0 through c[11..14] and c[7..10], then the viewport's c[-38], c[-37]):
   how many face each way on the screen and the range of their screen z, to see which of the race
   banner's parts lies in front. Logged while the draw log runs and the banner draws. */
static void probe_banner(const NativeDraw *d, const uint32_t *idx, uint32_t n)
{
    const float *c = d3dn_constants(NULL);
    const uint8_t *gm = (const uint8_t *)xbox_GetMemoryOffset();
    uint32_t f = d->fmt[0], stride = (f >> 8) & 0xFF, t, side;
    unsigned cnt[2] = { 0, 0 };
    float zlo[2] = { 1e30f, 1e30f }, zhi[2] = { -1e30f, -1e30f };
    double zsum[2] = { 0, 0 };
    if (!c || d->data || d->prim != 5 || (f & 15) != 2 || ((f >> 4) & 15) < 3 || !stride)
        return;
    for (t = 0; t + 2 < n; t += 3) {
        float sx[3], sy[3], sz[3], area;
        int v;
        for (v = 0; v < 3; v++) {
            const float *p = (const float *)(gm + d->off[0] + (size_t)idx[t + v] * stride);
            float r[4], o[4], rw;
            int i;
            for (i = 0; i < 4; i++) {
                const float *k = c + (107 + i) * 4;   /* c[11..14] */
                r[i] = p[0] * k[0] + p[1] * k[1] + p[2] * k[2] + k[3];
            }
            for (i = 0; i < 4; i++) {
                const float *k = c + (103 + i) * 4;   /* c[7..10] */
                o[i] = r[0] * k[0] + r[1] * k[1] + r[2] * k[2] + r[3] * k[3];
            }
            rw = o[3] != 0.0f ? 1.0f / o[3] : 0.0f;
            sx[v] = o[0] * c[58 * 4 + 0] * rw + c[59 * 4 + 0];
            sy[v] = o[1] * c[58 * 4 + 1] * rw + c[59 * 4 + 1];
            sz[v] = o[2] * c[58 * 4 + 2] * rw + c[59 * 4 + 2];
        }
        area = (sx[1] - sx[0]) * (sy[2] - sy[0]) - (sx[2] - sx[0]) * (sy[1] - sy[0]);
        if (area == 0.0f)
            continue;
        side = area > 0.0f;
        cnt[side]++;
        for (v = 0; v < 3; v++) {
            if (sz[v] < zlo[side]) zlo[side] = sz[v];
            if (sz[v] > zhi[side]) zhi[side] = sz[v];
            zsum[side] += sz[v];
        }
    }
    port_log("[DRAWLOG]        probe: %u triangles clockwise on screen (z %.1f..%.1f, mean %.1f), %u"
             " anticlockwise (z %.1f..%.1f, mean %.1f); cull %u face %X front %X\n",
             cnt[1], zlo[1], zhi[1], cnt[1] ? zsum[1] / (3.0 * cnt[1]) : 0.0, cnt[0], zlo[0], zhi[0],
             cnt[0] ? zsum[0] / (3.0 * cnt[0]) : 0.0, d->st.cull_enable, d->st.cull_face, d->st.front_face);
}

int d3dn_draw(const NativeDraw *d, const uint32_t *idx, uint32_t n, uint32_t *tris)
{
    if (d->mode == RD_VS_PROGRAM && d->nins == 12 && d3dn_title_z() && d3dn_logging())
        probe_banner(d, idx, n);
    {
    static RdState st;
    static RdVsState vs;
    const uint32_t (*prog)[4] = NULL;
    const float (*aval)[4];
    const uint8_t *gm = (const uint8_t *)xbox_GetMemoryOffset(), *base = d->data ? d->data : gm;
    uint32_t need, present = 0, aever, a, i, k = 0, lo = 0xFFFFFFFFu, hi = 0, used, m, ns = 0, nk = 0;
    int run;
    size_t gat = 0;
    uint8_t slots[16];
    uint32_t ord[16], boff[16], ext[16], len[16], str[16];
    const uint8_t *src[16];
    RdNatAttr at[16];
    float cval[16][4];

    if (!d->ok || d->layout != 2 || !render_active() || !render_gpu_vs_ok())
        return D3DN_NO_GPU;
    for (i = 0; i < n; i++) {
        if (idx[i] < lo) lo = idx[i];
        if (idx[i] > hi) hi = idx[i];
    }
    if (!(run = renumber(idx, n, lo, hi, &used)))
        return D3DN_SPREAD;
    m = triangles(d->prim, g_cidx, n);
    if (m < 3) {                             /* points, lines, too few vertices: no triangle */
        *tris = 0;
        return D3DN_EMPTY;
    }
    if (d->mode == RD_VS_PROGRAM || d->mode == 3) {
        if (d->cxt_write)
            return D3DN_CXT_WRITE;           /* runs on the CPU */
        if (!(prog = d3dn_program(d, NULL)) || !render_prepare_vsh(prog, (int)d->nins, d->st.bg_far == 2))
            return D3DN_PROGRAM;
        need = d->need;
    } else if (d->mode == RD_VS_FF) {
        if (!d->ff.matrices)
            return D3DN_FF_DIRECT;           /* SetModelView: matrices not taken here yet */
        need = d3dn_ff_need(&d->ff);
    } else
        return D3DN_PROGRAM;

    /* the inputs: an array, or one value for the whole draw */
    aval = d3dn_attributes(&aever);
    for (a = 0; a < 16; a++) {
        if (d->has_off & (1u << a))
            present |= 1u << a;
        else if ((aever >> a) & 1)
            present |= 1u << a;
    }
    for (a = 0; a < 16; a++)
        if (need & present & (1u << a))
            slots[k++] = (uint8_t)a;
    if (!k)
        slots[k++] = 0;

    /* array inputs by address, one stream per run of inputs a stride apart (the executor's
       nat_try) */
    for (i = 0; i < k; i++) {
        uint32_t f = d->fmt[slots[i]], type = f & 15, size = (f >> 4) & 15, j = nk;
        at[i].loc = slots[i];
        if (!(d->has_off & (1u << slots[i]))) {
            if (!((aever >> slots[i]) & 1))
                return D3DN_FORMAT;          /* slot 0 with nothing: no position */
            memcpy(cval[i], aval[slots[i]], sizeof cval[i]);
            at[i].type = RD_NAT_CONST;
            at[i].size = 4;
            at[i].stream = 0;
            at[i].rel = 0;
            continue;
        }
        if (size > 4 || (type != 0 && type != 2 && type != 4 && type != 5))
            return D3DN_FORMAT;
        while (j > 0 && d->off[slots[ord[j - 1]]] > d->off[slots[i]]) {
            ord[j] = ord[j - 1];
            j--;
        }
        ord[j] = i;
        nk++;
    }
    if (!nk)
        return D3DN_FORMAT;
    for (i = 0; i < nk; i++) {
        uint32_t q = ord[i], f = d->fmt[slots[q]], off = d->off[slots[q]];
        uint32_t type = f & 15, size = (f >> 4) & 15, stride = (f >> 8) & 0xFF, b = elem_bytes(type, size);
        at[q].type = (uint8_t)type;
        at[q].size = (uint8_t)size;
        if (ns && str[ns - 1] == stride && off - boff[ns - 1] < stride) {
            at[q].stream = (uint8_t)(ns - 1);
            at[q].rel = off - boff[ns - 1];
            if (at[q].rel + b > ext[ns - 1])
                ext[ns - 1] = at[q].rel + b;
        } else {
            at[q].stream = (uint8_t)ns;
            at[q].rel = 0;
            boff[ns] = off;
            str[ns] = stride;
            ext[ns] = b;
            ns++;
        }
    }
    if (run == 2) {
        size_t bytes = 0;
        for (i = 0; i < ns; i++)
            bytes += (size_t)used * str[i];
        if (!gather_room(bytes))
            return D3DN_RING;
    }
    for (i = 0; i < ns; i++) {
        if (!str[i])
            return D3DN_FORMAT;
        len[i] = (used - 1) * str[i] + ext[i];
        if (run == 1)
            src[i] = base + boff[i] + (size_t)lo * str[i];
        else
            src[i] = gather(base + boff[i], str[i], ext[i], used, &gat);
    }
    if (!render_map_native(k, at, (const float (*)[4])cval, ns, src, len, str))
        return D3DN_RING;

    /* the state */
    st = d->st;
    st.surf_host = (uint8_t *)gm + st.surf_va;
    st.zdirect_off = 0;
    st.screen_space = d->mode == 3;          /* positions already on the screen: drawn flat */
    memset(&vs, 0, sizeof vs);
    vs.mode = d->mode == 3 ? RD_VS_PROGRAM : d->mode;
    vs.present = present;
    vs.consts = d3dn_constants(&vs.const_gen);
    vs.const_changed = d3dn_constants_changed;
    vs.fog_enable = d->fog_enable;
    vs.fog_mode = d->fog_mode;
    vs.fog_param[0] = d->fog_param[0];
    vs.fog_param[1] = d->fog_param[1];
    if (d->mode != RD_VS_FF) {
        vs.prog = d3dn_program(d, &vs.prog_gen);
        vs.nins = (int)d->nins;
        vs.exact = d->st.bg_far == 2;        /* a menu screen: rounded as the console does (render.c) */
    } else
        vs_ff(&d->ff, &vs);
    render_draw_raw(&st, &vs, slots, k, g_tri, m);
    *tris = m / 3;
    return D3DN_DRAWN;
    }
}
