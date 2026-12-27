/* render/kept.h -- vertices and triangle lists that stay the same, kept on the GPU: a draw of them
 * copies nothing (render.h: render_map_kept). Whoever keeps them knows when they change
 * (host/d3d_kept.c). */
#ifndef RENDER_KEPT_H
#define RENDER_KEPT_H
#include <stddef.h>
#include <stdint.h>
typedef struct {
    uint32_t vbuf, ibuf;                    /* the backend's buffers */
    int32_t  base;                          /* where in them: the vertex index 0 names... */
    uint32_t first, n;                      /* ...and the first of the n indices */
} RenderKept;
int  render_keep_on(void);                  /* 0: turned off, or not with these settings */
/* Room taken and filled: one stream of vertices, stride apart, and a triangle list over them.
 * 0: no room left */
int  render_keep(const uint8_t *vertices, uint32_t bytes, uint32_t stride, const uint32_t *idx, uint32_t n, RenderKept *k);
void render_keep_none(void);                /* all given up at once, when the GPU is done with them */
size_t render_kept_bytes(void);
#endif
