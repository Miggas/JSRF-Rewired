/* port/host/d3d_constants.c -- the vertex constants and the attributes' current values, as the game
   has set them.

   The port's Direct3D hands each write here (port_d3d_constants_write, src/D3D/d3d_shader.cpp):
   the game's constants and attribute values, and Direct3D's own, worked out at the draw that reads
   them. Dwords
   0-767 are the 192 constants, 768-831 the 16 attributes.

   A draw is made within its call (d3d_native.c), so each write goes straight into the image the
   draws read; a write to the constants starts a new generation, and the renderer copies the 192
   into its constant buffer once per generation (render.c, upload_vs). */
#include <stdlib.h>
#include "d3d_native.h"

#define WORDS (208 * 4)
static float g_img[208][4];
static uint32_t g_now = 1;                  /* the constants' generation (never 0: "none") */
static uint32_t g_aever;                    /* the attributes given a value so far */

int d3dn_constants_init(void)
{
    int a;
    for (a = 0; a < 16; a++)
        g_img[192 + a][3] = 1.0f;           /* as the GPU resets them */
    return 1;
}

void __cdecl port_d3d_constants_write(uint32_t first, const void *data, uint32_t n)
{
    const uint32_t *w = (const uint32_t *)data;
    uint32_t i;
    if (!d3dn_on() || !n || first >= WORDS)  /* set up first: the attributes' reset values */
        return;
    if (first + n > WORDS)
        n = WORDS - first;
    if (first < 192 * 4 && ++g_now == 0)
        g_now = 1;
    for (i = 0; i < n; i++) {
        uint32_t d = first + i;
        ((uint32_t *)g_img)[d] = w[i];
        if (d >= 192 * 4)
            g_aever |= 1u << ((d - 192 * 4) >> 2);
    }
}

const float *d3dn_constants(uint32_t *gen)
{
    if (gen) *gen = g_now;
    return &g_img[0][0];
}

/* The attributes' current values, and which were ever set (an input with neither an array nor a
   value is left to the shader's default) */
const float (*d3dn_attributes(uint32_t *ever))[4]
{
    *ever = g_aever;
    return (const float (*)[4])&g_img[192][0];
}
