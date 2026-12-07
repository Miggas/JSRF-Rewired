/* port/host/d3d_constants.c -- the vertex constants and the attributes' current values, as the game
   has set them.

   The library hands each write here as it sends it (port_native_constants): SetVertexShaderConstant
   and ShadowVertexShaderState, the fixed-function table SetShaderConstantMode loads, the
   passthrough program's c[0] and c[1] and the viewport's c[58] and c[59] (vshader.cpp, state.cpp),
   and SetVertexData2f/4f and the texture coordinate stomp of SetTextureState_TexCoordIndex for the
   attributes (draw.cpp, state.cpp, and SetVertexShader's defaults for the colours a fixed-function
   shader's vertices lack, vshader.cpp). Dwords 0-767 are the 192 constants, 768-831 the 16
   attributes.

   A draw is made within its call (d3d_native.c), so each write goes straight into the image the
   draws read, with a generation per constant: the renderer sends a program only the constants
   changed since it last ran (NvGlVsState.const_changed). */
#include <stdlib.h>
#include "d3d_native.h"

#define WORDS (208 * 4)
static float g_img[208][4];
static uint32_t g_gen[192];
static uint32_t g_now = 0x80000000u;        /* far from the renderer's other generations: a program
                                               moving between the two is sent all of them */
static uint32_t g_aever;                    /* the attributes given a value so far */

int d3dn_constants_init(void)
{
    int a;
    for (a = 0; a < 16; a++)
        g_img[192 + a][3] = 1.0f;           /* as the GPU resets them */
    return 1;
}

void __cdecl port_native_constants(uint32_t first, const void *data, uint32_t n)
{
    const uint32_t *w = (const uint32_t *)data;
    uint32_t i;
    if (!d3dn_on() || !n || first >= WORDS)  /* set up first: the attributes' reset values */
        return;
    if (first + n > WORDS)
        n = WORDS - first;
    g_now++;
    for (i = 0; i < n; i++) {
        uint32_t d = first + i;
        ((uint32_t *)g_img)[d] = w[i];
        if (d < 192 * 4)
            g_gen[d >> 2] = g_now;
        else
            g_aever |= 1u << ((d - 192 * 4) >> 2);
    }
}

const float *d3dn_constants(uint32_t *gen)
{
    if (gen) *gen = g_now;
    return &g_img[0][0];
}

int d3dn_constants_changed(uint32_t since, uint32_t *lo, uint32_t *hi)
{
    uint32_t i, l = 192, h = 0;
    for (i = 0; i < 192; i++)
        if ((int32_t)(g_gen[i] - since) > 0) {
            if (i < l) l = i;
            h = i + 1;
        }
    *lo = l;
    *hi = h;
    return h > l;
}

/* The attributes' current values, and which were ever set (an input with neither an array nor a
   value is left to the shader's default) */
const float (*d3dn_attributes(uint32_t *ever))[4]
{
    *ever = g_aever;
    return (const float (*)[4])&g_img[192][0];
}
