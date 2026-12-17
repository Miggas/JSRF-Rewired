/* port/include/port_ff.h -- the fixed-function vertex state as Direct3D derives it at a draw, for the
   native drawing path. Filled by the port's Direct3D (port_ff_build, src/D3D/d3d_ff.cpp) and read by
   host/d3d_vertex.c. Matrices are as the GPU takes them (transposed from D3D's). Plain C types:
   both C and C++ include it. */
#ifndef PORT_FF_H
#define PORT_FF_H
typedef struct PortFF {
    unsigned int matrices;          /* 1: the model-view matrices were derived (not SetModelView) */
    unsigned int skin;              /* D3DRS_VERTEXBLEND: the skin mode */
    unsigned int inverse;           /* 1: inv_mv0 was derived (lighting or a texgen needs it), 2: singular */
    float mv[4][16], inv_mv0[12], composite[16];
    unsigned int texmat_on[4];
    float texmat[4][16];
    unsigned int texgen[4][3];      /* S, T, R (Q is left disabled) */
    unsigned int lighting, specular_on, color_material, enable_mask, nlights;
    float scene_ambient[3], emission[3], mat_alpha;
    float l_amb[8][3], l_dif[8][3], l_spc[8][3], l_range[8];
    float l_half[8][3], l_dir[8][3], l_pos[8][3], l_att[8][3];
} PortFF;
#ifdef __cplusplus
extern "C"
#endif
void __cdecl port_ff_build(PortFF *o, unsigned int vs_flags, unsigned int vs_dimensions);
#endif
