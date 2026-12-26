/* spent.h: where a frame's time goes besides the processor's own work, in ms, counted up from the
 * start by the Vulkan backend (OpenGL's adds nothing). The host's log and profile
 * read what they grew by (host/thread_load.cpp, host/profile.cpp). */
#ifndef RENDER_SPENT_H
#define RENDER_SPENT_H
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
    volatile double gpu;        /* the GPU's, from each batch's begin to its end; known a few frames later */
    volatile double picture;    /* the main thread's, waiting for one of the window's pictures to draw into */
    volatile double thread;     /* the main thread's, waiting for the one that records the commands */
} RenderSpent;
extern RenderSpent g_render_spent;
#ifdef __cplusplus
}
#endif
#endif
