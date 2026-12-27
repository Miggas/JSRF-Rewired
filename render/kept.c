/* render/kept.c -- the GPU's memory for what kept.h keeps: two buffers filled from the front. Nothing
 * in them is written twice until all is given up, so no draw still to run can be reading what is
 * being written. */
#include "backend.h"
#include "kept.h"
#include <stdlib.h>
#include <string.h>

#define KV_BYTES (32u << 20)
#define KI_BYTES (16u << 20)
static uint32_t s_vbuf, s_ibuf;
static uint8_t *s_v, *s_i;
static size_t s_vat, s_iat;

/* The see-through fix draws a held draw again later from the ring's vertices (render.c, see_hold):
 * with it nothing is kept */
int render_keep_on(void)
{
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("RECOMP_KEEP_VERTICES"), *see = getenv("RECOMP_SEETHRU");
        on = !(e && e[0] == '0') && !(see && see[0] == '1');
    }
    return on;
}

int render_keep(const uint8_t *vertices, uint32_t bytes, uint32_t stride, const uint32_t *idx, uint32_t n, RenderKept *k)
{
    size_t at;
    if (!s_v) {
        if (s_vbuf || !(s_v = (uint8_t *)rb_buf_make(RB_BUF_VERTEX, KV_BYTES, &s_vbuf)))
            return 0;
        s_i = (uint8_t *)rb_buf_make(RB_BUF_INDEX, KI_BYTES, &s_ibuf);
    }
    at = (s_vat + stride - 1) / stride * stride;      /* the base vertex reaches it */
    if (!s_i || at + bytes > KV_BYTES || s_iat + (size_t)n * 4 > KI_BYTES)
        return 0;
    memcpy(s_v + at, vertices, bytes);
    memcpy(s_i + s_iat, idx, (size_t)n * 4);
    rb_buf_written(s_vbuf, (intptr_t)at, (intptr_t)bytes);
    rb_buf_written(s_ibuf, (intptr_t)s_iat, (intptr_t)n * 4);
    k->vbuf = s_vbuf;
    k->ibuf = s_ibuf;
    k->base = (int32_t)(at / stride);
    k->first = (uint32_t)(s_iat / 4);
    k->n = n;
    s_vat = at + bytes;
    s_iat += (size_t)n * 4;
    return 1;
}

void render_keep_none(void)
{
    if (s_vat)
        rb_wait_idle();
    s_vat = s_iat = 0;
}

size_t render_kept_bytes(void) { return s_vat + s_iat; }
