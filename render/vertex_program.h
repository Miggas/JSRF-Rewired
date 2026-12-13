/* render/vertex_program.h -- the Xbox's vertex programs (vertex_program.c): decoded and packed
 * into the form the renderer's GLSL translation reads (render.c, gen_vsh). Pure C, no graphics
 * API. Instruction encoding: the field table at the top of vertex_program.c. */
#ifndef RENDER_VERTEX_PROGRAM_H
#define RENDER_VERTEX_PROGRAM_H

#include <stdint.h>

#define VSH_SLOTS      136     /* program memory, 128-bit instructions */
#define VSH_CONSTANTS  192     /* c[0..191]; D3D's c0 is c[96]          */
#define VSH_INPUTS     16      /* v0..v15                                */

/* The program at slot `start` of prog[VSH_SLOTS][4], to its FINAL instruction, packed into out;
 * returns the count (0: none marked final). */
int vsh_pack_program(const uint32_t (*prog)[4], uint32_t start, uint32_t out[VSH_SLOTS][4]);
/* The inputs (bit n: v_n) that program reads */
uint32_t vsh_program_inputs(const uint32_t (*prog)[4], uint32_t start);

#endif
