/* render/vertex_program.c -- the Xbox's vertex programs, decoded and packed for the GPU's
 * vertex shader (render.c, gen_vsh, which translates the packed form to GLSL).
 *
 * Encoding. An instruction is four dwords; dword 0 is unused. Fields, as
 * (dword, lowest bit, width):
 *
 *   ILU op        1 25 3      MAC op        1 21 4
 *   const index   1 13 8      input index   1  9 4   (shared by A, B, C)
 *   A negate      1  8 1      A swizzle     1  0 8   (x y z w, 2 bits each,
 *   A temp        2 28 4      A mux         2 26 2    x highest)
 *   B negate      2 25 1      B swizzle     2 17 8
 *   B temp        2 13 4      B mux         2 11 2
 *   C negate      2 10 1      C swizzle     2  2 8
 *   C temp        2 0 2 (high) : 3 30 2 (low)          C mux 3 28 2
 *   MAC temp mask 3 24 4      temp dest     3 20 4
 *   ILU temp mask 3 16 4      out mask      3 12 4
 *   out to o[]    3 11 1      out address   3  3 8   (0: to c[])
 *   out from ILU  3  2 1      a0.x relative 3  1 1   final 3 0 1
 *
 * Masks are x=8 y=4 z=2 w=1. A source mux of 1 reads a temp, 2 an input,
 * 3 a constant. Temp 12 is oPos. When an instruction carries both a MAC and
 * an ILU op, the ILU's temp write goes to R1 whatever the temp field says,
 * and both units read their sources before either writes.
 *
 */
#include "vertex_program.h"

static uint32_t field(const uint32_t *ins, int dw, int lo, int width)
{
    return (ins[dw] >> lo) & ((1u << width) - 1u);
}

typedef struct {
    uint8_t  mux;          /* 1 temp, 2 input, else constant */
    uint8_t  neg;
    uint8_t  sw[4];
    uint8_t  rel;          /* constant index + a0.x */
    uint16_t reg;          /* temp (12 = oPos), input, or constant index */
} VshSrc;

typedef struct {
    VshSrc   src[3];
    uint8_t  mac, ilu, mac_mask, ilu_mask, tdst, omask, oaddr;
    uint8_t  out_ilu, out_reg, final;
} VshIns;

static void dec_src(VshSrc *d, const uint32_t *ins, int which)
{
    uint32_t neg, swz, mux, reg;
    if (which == 0) {
        neg = field(ins, 1, 8, 1); swz = field(ins, 1, 0, 8);
        mux = field(ins, 2, 26, 2); reg = field(ins, 2, 28, 4);
    } else if (which == 1) {
        neg = field(ins, 2, 25, 1); swz = field(ins, 2, 17, 8);
        mux = field(ins, 2, 11, 2); reg = field(ins, 2, 13, 4);
    } else {
        neg = field(ins, 2, 10, 1); swz = field(ins, 2, 2, 8);
        mux = field(ins, 3, 28, 2);
        reg = (field(ins, 2, 0, 2) << 2) | field(ins, 3, 30, 2);
    }
    d->neg = (uint8_t)neg;
    d->sw[0] = (swz >> 6) & 3; d->sw[1] = (swz >> 4) & 3;
    d->sw[2] = (swz >> 2) & 3; d->sw[3] = swz & 3;
    d->rel = 0;
    if (mux == 1) {
        d->mux = 1;
        d->reg = (uint16_t)(reg <= 12 ? reg : 0);   /* 13-15 read R0, as before */
    } else if (mux == 2) {
        d->mux = 2;
        d->reg = (uint16_t)field(ins, 1, 9, 4);
    } else {
        d->mux = 3;
        d->reg = (uint16_t)field(ins, 1, 13, 8);
        d->rel = (uint8_t)field(ins, 3, 1, 1);
    }
}

/* Decode the program that starts at slot `start` up to its FINAL instruction;
 * returns the count, 0 when no instruction is marked final. */
static int decode_from(const uint32_t (*prog)[4], uint32_t start, VshIns *dec)
{
    uint32_t s;
    int n = 0;
    for (s = start; s < VSH_SLOTS; s++) {
        const uint32_t *ins = prog[s];
        VshIns *d = &dec[n++];
        int k;
        for (k = 0; k < 3; k++)
            dec_src(&d->src[k], ins, k);
        d->mac = (uint8_t)field(ins, 1, 21, 4);
        d->ilu = (uint8_t)field(ins, 1, 25, 3);
        d->mac_mask = (uint8_t)field(ins, 3, 24, 4);
        d->ilu_mask = (uint8_t)field(ins, 3, 16, 4);
        d->tdst = (uint8_t)field(ins, 3, 20, 4);
        d->omask = (uint8_t)field(ins, 3, 12, 4);
        d->oaddr = (uint8_t)field(ins, 3, 3, 8);
        d->out_ilu = (uint8_t)field(ins, 3, 2, 1);
        d->out_reg = (uint8_t)field(ins, 3, 11, 1);
        d->final = (uint8_t)field(ins, 3, 0, 1);
        if (d->final)
            return n;
    }
    return 0;
}

static uint32_t pack_src(const VshSrc *s)
{
    uint32_t sw = ((uint32_t)s->sw[0] << 6) | ((uint32_t)s->sw[1] << 4)
                | ((uint32_t)s->sw[2] << 2) | s->sw[3];
    return (s->mux & 3u) | ((uint32_t)(s->neg & 1) << 2) | (sw << 3)
         | ((uint32_t)(s->rel & 1) << 11) | ((uint32_t)(s->reg & 0xFF) << 12);
}

static void pack_decoded(const VshIns *dec, int n, uint32_t out[VSH_SLOTS][4])
{
    int k;
    for (k = 0; k < n; k++) {
        const VshIns *d = &dec[k];
        out[k][0] = pack_src(&d->src[0]) | ((uint32_t)d->oaddr << 20)
                  | ((uint32_t)(d->out_reg & 1) << 28) | ((uint32_t)(d->out_ilu & 1) << 29);
        out[k][1] = pack_src(&d->src[1]);
        out[k][2] = pack_src(&d->src[2]);
        out[k][3] = (d->mac & 15u) | ((uint32_t)(d->ilu & 7u) << 4)
                  | ((uint32_t)(d->mac_mask & 15u) << 7) | ((uint32_t)(d->ilu_mask & 15u) << 11)
                  | ((uint32_t)(d->tdst & 15u) << 15) | ((uint32_t)(d->omask & 15u) << 19);
    }
}

int vsh_pack_program(const uint32_t (*prog)[4], uint32_t start,
                          uint32_t out[VSH_SLOTS][4])
{
    VshIns dec[VSH_SLOTS];
    int n = decode_from(prog, start, dec);
    pack_decoded(dec, n, out);
    return n;
}

/* The inputs (v0..v15) read by the program at slot `start` of any program image: pure. */
uint32_t vsh_program_inputs(const uint32_t (*prog)[4], uint32_t start)
{
    VshIns dec[VSH_SLOTS];
    uint32_t m = 0;
    int n = decode_from(prog, start, dec), k, j;
    for (k = 0; k < n; k++)
        for (j = 0; j < 3; j++)
            if (dec[k].src[j].mux == 2)
                m |= 1u << (dec[k].src[j].reg & 15);
    return m;
}
