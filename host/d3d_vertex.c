/* port/host/d3d_vertex.c -- a draw's vertex shader from Direct3D (Xbox): which program runs (packed
   as the renderer takes it), the inputs it reads, the vertex arrays as the console's Direct3D lays
   them out (the port's: port_d3d_vertex_view, src/D3D/d3d_shader.cpp), the fog mode and parameters as LazySetSpecFogCombiner derives them, and
   for fixed function the matrices, texture coordinates and lights (port_ff_build, src/D3D/d3d_ff.cpp).
   Checked against the decoded GPU commands at 200,000 draws (p50-p59) before it was used. */
#include <stdlib.h>
#include <math.h>
#include "d3d_native.h"

enum { RS_FOGTABLEMODE = 83, RS_FOGSTART, RS_FOGEND, RS_FOGDENSITY };

int d3dn_vertex_init(void)
{
    return 1;
}

/* The passthrough program (XYZRHW vertices: positions already on the screen), the port's own for
   the fog in use (src/D3D/d3d_pixel.cpp); taken by a draw after its state */
void d3dn_passthrough(NativeDraw *d)
{
    uint32_t n = 0, need = 0;
    int h;
    if (d->mode != 3 || !(h = port_d3d_passthrough(&n, &need)))
        return;
    d->vsh = h;
    d->nins = n;
    d->need = need;
}

/* The draw's program as the renderer takes it (packed when Direct3D created it, step 6.3); its
   handle is the generation, as a handle names one program until the shader is deleted */
const uint32_t (*d3dn_program(const NativeDraw *d, uint32_t *gen))[4]
{
    int n = 0;
    if (gen) *gen = (uint32_t)d->vsh;
    return d->vsh ? render_vsh_words(d->vsh, &n) : NULL;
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

void d3dn_vertex(NativeDraw *d)
{
    const uint32_t *rs = D3D__RenderState;
    PortD3DVertexView view, *v = &view;
    int have;
    port_d3d_vertex_view(v);
    have = v->ready;
    uint32_t flags = have ? v->flags : 0, i, kind = d->kind;

    d->mode = (flags & VSHF_PROGRAM) ? RD_VS_PROGRAM : (flags & VSHF_PASSTHROUGH) ? 3 : RD_VS_FF;
    d->vsh = 0;
    d->nins = d->need = 0;
    d->cxt_write = (flags & VSHF_WRITE) != 0;
    if (d->mode == RD_VS_PROGRAM) {
        d->vsh = v->vsh;
        d->nins = v->vsh_length;
        d->need = v->vsh_inputs;
    }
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
