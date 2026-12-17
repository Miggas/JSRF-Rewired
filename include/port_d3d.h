/* port/include/port_d3d.h -- what the drawing path (host/d3d_*.c) reads of the Direct3D device's state
   at a draw, besides the render and texture state arrays. Plain C: both the port's Direct3D
   (src/D3D, C++) and the drawing path (C) include it. */
#ifndef PORT_D3D_H
#define PORT_D3D_H
#include <stdint.h>

typedef struct PortD3DView {
    uint32_t ready;                    /* the device is made */
    const void *texture[4];            /* SetTexture's, per stage (D3DPixelContainer) */
    const void *palette[4];            /* SetPalette's (the game sets none) */
    const void *target, *depth;        /* the render target and depth buffer */
    const void *back;                  /* the back buffer (frame buffer 0) */
    uint32_t front_width, front_height;/* the shown buffer's size (after any anti-aliasing filter) */
    float    antialias_x, antialias_y; /* the back buffer's size over the shown one's */
    float    supersample_x, supersample_y;  /* the render target's scale as drawn */
    float    lod_bias;                 /* the mip level bias that scale adds */
    uint32_t scissor_count, scissor_exclusive;
    int32_t  scissor[8][4];            /* x1, y1, x2, y2 */
    /* still the library's (step 5.4) */
    const void *pixel_shader;
    uint32_t shader_spec_fog;          /* the pixel shader uses the specular/fog stage */
} PortD3DView;

#ifdef __cplusplus
extern "C"
#endif
void __cdecl port_d3d_view(PortD3DView *v);   /* src/D3D/d3d_texture.cpp */

#endif
