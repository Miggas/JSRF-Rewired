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
    const void *pixel_shader;          /* set or not (its combiners are in render states 0-56) */
    uint32_t shader_spec_fog;          /* the pixel shader uses the specular/fog stage */
    uint32_t stage_program;            /* the texture stages' modes, 5 bits each */
    uint32_t bump[4][6];               /* per texture unit: bump matrix, luminance scale, offset */
} PortD3DView;

/* A stream (SetStreamSource) */
typedef struct PortD3DStream { uint32_t stride, offset; const void *vb; } PortD3DStream;

/* What the drawing path reads for a draw's vertices (src/D3D/d3d_shader.cpp) */
typedef struct PortD3DVertexView {
    uint32_t ready;
    uint32_t flags;                    /* the vertex shader's: program, passthrough, colours */
    uint32_t dimensionality;           /* fixed function: texture coordinates' sizes, a byte each */
    uint32_t slot[16][3];              /* stream, offset in a vertex, the GPU's size-and-type */
    uint8_t  mapping[32];              /* input i reads slot mapping[i] (fixed function, programs) */
    PortD3DStream stream[16];
    uint32_t index_base;
    int      vsh;                      /* the program's renderer handle (render_vsh_new), 0 none */
    uint32_t vsh_length, vsh_inputs;   /* its packed length, the inputs (v0..v15) it reads */
    const float (*constants)[4];       /* 192 constants, then the 16 attributes' values */
} PortD3DVertexView;

#ifdef __cplusplus
extern "C" {
#endif
void __cdecl port_d3d_view(PortD3DView *v);               /* src/D3D/d3d_texture.cpp */
void __cdecl port_d3d_vertex_view(PortD3DVertexView *v);  /* src/D3D/d3d_shader.cpp */
void __cdecl port_d3d_pixel_view(PortD3DView *v);         /* src/D3D/d3d_pixel.cpp (in port_d3d_view) */
/* the passthrough program for the next draw, by the fog in use: its renderer handle, packed length
   and inputs */
int __cdecl port_d3d_passthrough(uint32_t *length, uint32_t *inputs);
#ifdef __cplusplus
}
#endif

#endif
