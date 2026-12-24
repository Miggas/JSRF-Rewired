/* setups.h: what the game is known to draw with: each a shader setup (which vertex shader, which
 * combiners), the vertices' layout and the blending. Known from the list that comes with the program
 * (setup_list.h) and from earlier runs (shader_cache/setups.bin), so that the renderer can have the
 * shaders and pipelines made before they are wanted. A vertex program is named by a hash of it: the
 * program itself is the game's, and comes from it when it creates its shaders. */
#ifndef RENDER_SETUPS_H
#define RENDER_SETUPS_H
#include "backend.h"
#include <stdint.h>

#define SETUP_KEY 37
typedef struct {
    uint32_t program;                /* 1: a vertex program, vprog; 0: fixed function, variant ff */
    uint32_t vprog[2], exact, ff;
    uint32_t nz;                     /* the fragment shader leaves depth to the GPU */
    uint32_t spec, key[SETUP_KEY];   /* made for that combiner setup (render.c, spec_key) */
    uint32_t blend, blend_src, blend_dst, blend_eq, cmask;
    RbLayoutDesc layout;
} Setup;                             /* 32-bit words throughout: compared and stored whole */

unsigned setups_count(void);         /* read at the first call */
const Setup *setups_at(unsigned i);
int  setups_note(const Setup *s);    /* one drawn with: 1 and written down when it is a new one */
void setups_program(const uint32_t (*words)[4], int n, uint32_t name[2]);   /* a vertex program's name */
#endif
