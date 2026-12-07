/* port/host/d3d_texels.c -- a texture's texels as 32-bit ARGB, for the renderer to upload what the
   GPU cannot take as it is stored (nv2a_render.c calls nv2a_exec_decode_gl_texture: the formats
   without a GL equivalent, the palette, YUV).

   Swizzled textures are read through their linear twin (the same texels, a different address
   calculation), DXT ones block by block. A format with no decoder here is drawn white, and named
   in the log once. Taken from the recomp's executor (nv2a_pb_exec.c), which the port does not
   build. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../../xboxrecomp/src/kernel/nv2a_gl.h"
#include "../../xboxrecomp/src/d3d/d3d8_swizzle.h"

/* The linear format that decodes the same texels as a swizzled one */
static uint32_t linear_twin(uint32_t fmt)
{
    switch (fmt) {
    case 0x00: return 0x13;                /* L8        -> LIN_L8        */
    case 0x02: return 0x10;                /* A1R5G5B5  -> LIN_A1R5G5B5  */
    case 0x03: return 0x1C;                /* X1R5G5B5  -> LIN_X1R5G5B5  */
    case 0x04: return 0x1D;                /* A4R4G4B4  -> LIN_A4R4G4B4  */
    case 0x05: return 0x11;                /* R5G6B5    -> LIN_R5G6B5    */
    case 0x06: return 0x12;                /* A8R8G8B8  -> LIN_A8R8G8B8  */
    case 0x07: return 0x1E;                /* X8R8G8B8  -> LIN_X8R8G8B8  */
    case 0x19: return 0x1F;                /* A8        -> LIN_A8        */
    default:   return fmt;                 /* already linear, or the palette's (0x0B) */
    }
}

static uint32_t x(uint32_t v, uint32_t bits) { return d3d8_expand_channel(v, bits); }

/* Texel u of a row (or of a swizzled image, u its swizzled index), in linear format fmt; 0 for a
   format not decoded here */
static int texel(const NvGlTexture *t, uint32_t fmt, const uint8_t *p, uint32_t u, uint32_t *argb)
{
    uint32_t c;
    switch (fmt) {
    case 0x12:                                      /* LIN_A8R8G8B8 */
        *argb = ((const uint32_t *)p)[u];
        return 1;
    case 0x1E:                                      /* LIN_X8R8G8B8 */
        *argb = ((const uint32_t *)p)[u] | 0xFF000000u;
        return 1;
    case 0x0B:                                      /* SZ_I8_A8R8G8B8: an index into the palette */
        if (!t->palette)
            return 0;
        *argb = ((const uint32_t *)(uintptr_t)t->palette)[p[u]];
        return 1;
    case 0x3F:                                      /* LIN_A8B8G8R8 */
        c = ((const uint32_t *)p)[u];
        *argb = (c & 0xFF00FF00u) | ((c & 0xFF) << 16) | ((c >> 16) & 0xFF);
        return 1;
    case 0x40:                                      /* LIN_B8G8R8A8 */
        c = ((const uint32_t *)p)[u];
        *argb = ((c & 0xFFu) << 24) | (((c >> 8) & 0xFFu) << 16) | (((c >> 16) & 0xFFu) << 8) | (c >> 24);
        return 1;
    case 0x41:                                      /* LIN_R8G8B8A8 */
        c = ((const uint32_t *)p)[u];
        *argb = ((c & 0xFFu) << 24) | (c >> 8);
        return 1;
    case 0x10:                                      /* LIN_A1R5G5B5 */
        c = ((const uint16_t *)p)[u];
        *argb = ((c & 0x8000u) ? 0xFF000000u : 0u) | (x((c >> 10) & 0x1F, 5) << 16)
              | (x((c >> 5) & 0x1F, 5) << 8) | x(c & 0x1F, 5);
        return 1;
    case 0x1C:                                      /* LIN_X1R5G5B5 */
        c = ((const uint16_t *)p)[u];
        *argb = 0xFF000000u | (x((c >> 10) & 0x1F, 5) << 16) | (x((c >> 5) & 0x1F, 5) << 8) | x(c & 0x1F, 5);
        return 1;
    case 0x11:                                      /* LIN_R5G6B5 */
        c = ((const uint16_t *)p)[u];
        *argb = 0xFF000000u | (x((c >> 11) & 0x1F, 5) << 16) | (x((c >> 5) & 0x3F, 6) << 8) | x(c & 0x1F, 5);
        return 1;
    case 0x1D:                                      /* LIN_A4R4G4B4 */
        c = ((const uint16_t *)p)[u];
        *argb = (x((c >> 12) & 0x0F, 4) << 24) | (x((c >> 8) & 0x0F, 4) << 16)
              | (x((c >> 4) & 0x0F, 4) << 8) | x(c & 0x0F, 4);
        return 1;
    case 0x13:                                      /* LIN_L8 */
        c = p[u];
        *argb = 0xFF000000u | (c << 16) | (c << 8) | c;
        return 1;
    case 0x1F:                                      /* LIN_A8 */
        *argb = ((uint32_t)p[u] << 24) | 0x00FFFFFFu;
        return 1;
    case 0x24:                                      /* LC_CR8YB8CB8YA8 (YUY2) */
    case 0x25: {                                    /* LC_YB8CR8YA8CB8 (UYVY): two texels per four
                                                       bytes, the chroma pair shared; BT.601 */
        uint32_t yoff = fmt == 0x24 ? 0u : 1u;
        const uint8_t *g = p + (size_t)(u & ~1u) * 2;
        int y = (int)g[(u & 1u) ? 2 + yoff : yoff] - 16, cu = (int)g[1 - yoff] - 128, cv = (int)g[3 - yoff] - 128;
        int r = (298 * y + 409 * cv + 128) >> 8, gr = (298 * y - 100 * cu - 208 * cv + 128) >> 8,
            b = (298 * y + 516 * cu + 128) >> 8;
        r = r < 0 ? 0 : r > 255 ? 255 : r;
        gr = gr < 0 ? 0 : gr > 255 ? 255 : gr;
        b = b < 0 ? 0 : b > 255 ? 255 : b;
        *argb = 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)gr << 8) | (uint32_t)b;
        return 1;
    }
    default:
        return 0;
    }
}

static uint32_t texel_bytes(uint32_t fmt)
{
    switch (fmt) {
    case 0x00: case 0x01: case 0x0B: case 0x13: case 0x19: case 0x1F:
        return 1;
    case 0x02: case 0x03: case 0x04: case 0x05: case 0x10: case 0x11: case 0x1C: case 0x1D:
        return 2;
    default:
        return 4;
    }
}

/* Bytes between a cube map's faces: one face with all its mip levels, aligned to 128 bytes */
static uint32_t face_stride(const NvGlTexture *t)
{
    uint32_t block = d3d8_format_dxt_block_bytes(t->color), levels = t->levels ? t->levels : 1;
    uint32_t lv, total = 0;
    if (!block && !d3d8_format_is_swizzled(t->color))
        return (t->pitch * t->height + 127u) & ~127u;
    for (lv = 0; lv < levels; lv++) {
        uint32_t w = t->width >> lv ? t->width >> lv : 1, h = t->height >> lv ? t->height >> lv : 1;
        total += block ? ((w + 3) / 4) * ((h + 3) / 4) * block : w * h * texel_bytes(t->color);
    }
    return (total + 127u) & ~127u;
}

/* Face `face` of the texture, its top level, into out (width x height ARGB); 0 when it has none */
int nv2a_exec_decode_gl_texture(const NvGlTexture *t, uint32_t face, uint32_t *out)
{
    const uint8_t *base;
    uint32_t W = t->width, H = t->height, u, v;
    int ok = 1;
    if (!t->valid)
        return 0;
    base = (const uint8_t *)(uintptr_t)(t->offset + (face ? face * face_stride(t) : 0));
    if (d3d8_format_dxt_block_bytes(t->color)) {
        for (v = 0; v < H; v++)
            for (u = 0; u < W; u++)
                d3d8_dxt_decode_texel(base, t->color, u, v, W, &out[(size_t)v * W + u]);
        return 1;
    }
    if (d3d8_format_is_swizzled(t->color)) {
        uint32_t fmt = linear_twin(t->color), mx, my, sv;
        xbox_swizzle_masks(W, H, &mx, &my);
        for (v = 0; v < H && ok; v++) {
            sv = swizzle_deposit(v, my);
            for (u = 0; u < W && ok; u++)
                ok = texel(t, fmt, base, swizzle_deposit(u, mx) | sv, &out[(size_t)v * W + u]);
        }
    } else
        for (v = 0; v < H && ok; v++)
            for (u = 0; u < W && ok; u++)
                ok = texel(t, t->color, base + (size_t)v * t->pitch, u, &out[(size_t)v * W + u]);
    if (!ok) {
        static uint32_t said[32];
        static int nsaid;
        int k;
        for (k = 0; k < nsaid && said[k] != t->color; k++)
            ;
        if (k == nsaid && nsaid < 32) {
            said[nsaid++] = t->color;
            fprintf(stderr, "[GPU] texture format 0x%02X (%ux%u at 0x%08X) is not decoded: drawn white\n",
                    t->color, W, H, t->offset);
        }
        memset(out, 0xFF, (size_t)W * H * 4);
    }
    return 1;
}
