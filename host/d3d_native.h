/* port/host/d3d_native.h -- the native drawing path's own header (d3d_*.c only).

   The game's Direct3D (Xbox) state is turned straight into the renderer's description of a draw
   (RdState, RdVsState: nv2a_gl.h). The files:
     d3d_state.c      the render target, raster state, textures and combiners (RdState)
     d3d_vertex.c     the vertex shader: program, vertex arrays, fog, fixed function
     d3d_constants.c  the vertex constants and the attributes' current values, in call order
     d3d_native.c     the draws, clears and swaps Direct3D hands over, to the renderer at once
     d3d_draw.c       a draw, to the renderer
     d3d_present.c    a finished frame, shown
     d3d_texels.c     texels the GPU cannot read as stored, decoded for the renderer
   The port's Direct3D (src/D3D) calls in through port_native_*, and the files read it through
   port_d3d_view and port_d3d_vertex_view (include/port_d3d.h). */
#ifndef PORT_D3D_NATIVE_H
#define PORT_D3D_NATIVE_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "../render/render.h"
#include "../render/vertex_program.h"
#include "../include/port_ff.h"
#include "../include/port_d3d.h"

ptrdiff_t xbox_GetMemoryOffset(void);       /* the Xbox memory's host base */

void port_log(const char *fmt, ...);

extern uint32_t D3D__RenderState[];                 /* the library's render state array */
extern uint32_t D3D__TextureState[4][32];           /* ...and its texture stage states */
extern uint32_t D3D__DirtyFlags;

/* Render states (Xbox numbering: 0-81 are pushed as they are, to the method in
   D3DSIMPLERENDERSTATEENCODE) */
enum {
    RS_ZFUNC = 57, RS_ALPHAFUNC, RS_ALPHABLENDENABLE, RS_ALPHATESTENABLE, RS_ALPHAREF,
    RS_SRCBLEND, RS_DESTBLEND, RS_ZWRITEENABLE, RS_DITHERENABLE, RS_SHADEMODE,
    RS_COLORWRITEENABLE, RS_STENCILZFAIL, RS_STENCILPASS, RS_STENCILFUNC, RS_STENCILREF,
    RS_STENCILMASK, RS_STENCILWRITEMASK, RS_BLENDOP, RS_BLENDCOLOR, RS_SWATHWIDTH,
    RS_POLYGONOFFSETZSLOPESCALE, RS_POLYGONOFFSETZOFFSET, RS_POINTOFFSETENABLE,
    RS_WIREFRAMEOFFSETENABLE, RS_SOLIDOFFSETENABLE,
    RS_FOGCOLOR = 119, RS_ZENABLE = 124, RS_STENCILENABLE = 125, RS_STENCILFAIL = 126,
    RS_FRONTFACE = 127, RS_CULLMODE = 128
};

enum { RS_FOGENABLE = 82, RS_SPECULARENABLE = 93, RS_MULTISAMPLEMODE = 135, RS_MULTISAMPLERENDERTARGETMODE = 136 };

/* A vertex shader's flags and slot sizes (port_d3d_vertex_view) */
#define VSHF_PASSTHROUGH  0x2
#define VSHF_PROGRAM      0x10
#define VSHF_WRITE        0x1
#define SIZEANDTYPE_DISABLED 2
/* A stream (SetStreamSource): Stride, Offset, the vertex buffer (a resource: Common, Data, ...) */
typedef struct { uint32_t stride, offset; const uint32_t *vb; } Stream;
#define DIRTY_DIRECT_INPUT 0x40000000u

/* A surface (D3DPixelContainer): Common, Data, Lock, Format, Size */
typedef struct { uint32_t common, data, lock, format, size; } Surface;

static inline float F(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }

/* One draw as Direct3D describes it, taken at the game's call */
typedef struct {
    uint32_t kind;                   /* 1 DrawVerticesUP ... 5 Begin (draw.cpp), 6 the swap's copy */
    int      ok, has_ps;
    RdState st;                    /* d3d_state.c */
    /* the vertex side (d3d_vertex.c) */
    uint8_t  mode;                   /* RD_VS_FF, RD_VS_PROGRAM, or 3: the passthrough program */
    uint8_t  layout;                 /* 0 none, 1 type, size and offset (UP), 2 also stride and address */
    int      vsh;                    /* the program's renderer handle (render_vsh_new), 0 none */
    uint32_t nins, need;             /* its packed length, the inputs the draw reads */
    uint32_t fmt[16], off[16], has_off;
    int32_t  fog_enable;
    uint32_t fog_mode;
    float    fog_param[2];
    PortFF   ff;                     /* fixed function only */
    /* the call (d3d_native.c) */
    uint32_t prim, count, first;
    const uint16_t *index;           /* the call's indices, or NULL: a run from first */
    const uint8_t *data;             /* vertices not in the game's buffers (UP, Begin/End, the
                                        swap's copy): off[] is within one; NULL: off[] is an address */
    uint8_t  cxt_write;              /* the program may write constants (VERTEXSHADER_WRITE) */
} NativeDraw;

/* d3d_state.c */
int  d3dn_state(RdState *st, int *has_ps);
int  d3dn_menu_screen(void);                        /* a menu screen is shown (d3d_native.c) */
int  d3dn_title_z(void);                            /* draws keep the title's z (d3d_native.c) */
int  d3dn_backdrop_far(void);                       /* the map's backdrop at the far plane (d3d_native.c) */
uint32_t d3dn_gpu_va(uint32_t data);

/* d3d_vertex.c */
int  d3dn_vertex_init(void);
void d3dn_vertex(NativeDraw *d);
const uint32_t (*d3dn_program(const NativeDraw *d, uint32_t *gen))[4];
uint32_t d3dn_ff_need(const PortFF *ff);
void d3dn_passthrough(NativeDraw *d);              /* the game's thread, after SetStateVB */

/* d3d_constants.c: as the game has set them so far */
int  d3dn_constants_init(void);
const float *d3dn_constants(uint32_t *gen);         /* the 192 constants */
const float (*d3dn_attributes(uint32_t *ever))[4];  /* the 16 attributes' values */

/* d3d_draw.c: D3DN_DRAWN or D3DN_EMPTY (no triangle: nothing to draw), or why it is not drawn */
enum { D3DN_DRAWN, D3DN_NO_GPU, D3DN_CXT_WRITE, D3DN_PROGRAM, D3DN_FF_DIRECT,
       D3DN_SPREAD, D3DN_FORMAT, D3DN_RING, D3DN_EMPTY, D3DN_LARGE, D3DN_WHY };
int  d3dn_draw(const NativeDraw *d, uint32_t *tris);

/* d3d_kept.c: the draws made from vertices kept on the GPU */
const RenderKept *d3dn_kept(const NativeDraw *d, uint32_t off, uint32_t stride, uint32_t ext);   /* this one's, or NULL */
void d3dn_keep(const NativeDraw *d, uint32_t lo, uint32_t hi, const uint8_t *vertices, uint32_t bytes,
               const uint32_t *tri, uint32_t m);    /* the draw just asked about, as made from the game's memory */
void d3dn_kept_frame(void);                         /* before a frame's first draw */
void d3dn_kept_report(void);

/* d3d_native.c */
int  d3dn_on(void);                                 /* set up on first use; 0: out of memory */
void d3dn_present(uint32_t surf_va, uint32_t pitch, uint32_t draws);   /* d3d_present.c */

/* Where a draw's time goes on the game's thread, in performance-counter ticks (the minute report):
   building its state, its vertex layout, gathering its data and constants, the renderer's call. Only the draws of one frame in D3DN_TIMED are
   timed: five looks at the clock a draw, 0.14 us each under Proton, were 2 ms a frame on the Deck */
#define D3DN_TIMED 61
enum { D3DN_T_STATE, D3DN_T_LAYOUT, D3DN_T_DATA, D3DN_T_RENDER, D3DN_T_N };
extern uint64_t d3dn_time[D3DN_T_N];
extern int d3dn_timed;                              /* this frame is one of them */
uint64_t d3dn_ticks(void);
static inline uint64_t d3dn_draw_ticks(void) { return d3dn_timed ? d3dn_ticks() : 0; }

#endif
