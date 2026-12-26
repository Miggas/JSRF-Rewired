/* vk.h: what the Vulkan backend's files share (backend_vk.c: targets, passes, copies, buffers;
 * vk_draw.c: textures, draws; vk_pipeline.c: pipelines; vk_post.c: whole pictures; vk_shader.c and vk_glsl.cpp: programs; vk_device.c: the
 * device, memory, batches; vk_record.c: commands, given to Vulkan by a thread of their own; vk_window.c: showing frames).
 *
 * Time is one counter the GPU moves on (a timeline semaphore): each batch of commands submitted
 * has a number, and "the GPU is done with it" is "the counter reached it". Fences, buffers used
 * again, objects given back: all are such a number.
 *
 * Images keep the rows OpenGL's order (row 0 the bottom of the picture): positions, scissors and
 * copies mean the same in both backends. Only showing a frame turns it over. */
#ifndef RENDER_VK_H
#define RENDER_VK_H

#include <volk.h>
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define VK_LOG(...) fprintf(stderr, "[VK] " __VA_ARGS__)

/* ── the device ── */
typedef struct {
    VkInstance inst;
    VkPhysicalDevice pd;
    VkDevice dev;
    VkQueue q;
    uint32_t qfam;
    VkPhysicalDeviceProperties props;
    VkPhysicalDeviceFeatures has;
    VkFormat d24s8;                  /* the depth formats: D24S8, or D32F S8 where there is none */
    int last_vertex;                 /* flat values can be the last vertex's (VK_EXT_provoking_vertex) */
    int cube_edges;                  /* a cube's faces can be filtered each on its own (VK_EXT_non_seamless_cube_map) */
    volatile int lost;               /* the device is gone: nothing more is done */
} VkCore;
extern VkCore g_vk;

int  vkd_init(void);                 /* 0: no Vulkan 1.3 here, or not all the renderer needs */
int  vkd_ok(VkResult r, const char *what);   /* 1 unless r is an error (said in the log) */

/* ── memory ── */
typedef struct {
    VkDeviceMemory mem;
    VkDeviceSize   off, size;
    int            block;            /* the shared block it is in, or -1: its own */
    uint8_t       *map;
} VkMem;
typedef struct { VkBuffer buf; VkMem m; VkDeviceSize size; } VkBuf;
enum { VKD_UPLOAD, VKD_DEVICE_UPLOAD, VKD_READBACK };    /* written by the CPU; the same, on the GPU's
                                                            side where there is such; read by the CPU */
int  vkd_buf(VkBuf *b, VkDeviceSize size, VkBufferUsageFlags use, int kind);
void vkd_buf_free(VkBuf *b);                             /* once the GPU is done with it */
uint64_t vkd_mem_used(void);

/* ── images ── */
typedef struct {
    VkImage img;
    VkImageView view;                /* all of it */
    VkMem m;
    VkFormat fmt;
    VkImageAspectFlags aspect;
    uint32_t w, h, levels, layers, samples;
    uint32_t serial;                 /* no other image ever has it */
    VkImageLayout layout;            /* as the commands recorded so far leave it... */
    VkPipelineStageFlags2 stage;     /* ...and what they did with it last */
    VkAccessFlags2 access;
} VkImg;
enum { VKI_CUBE = 1, VKI_OPAQUE = 2 };                   /* kind: a cube; alpha read as 1 */
int  vkd_img(VkImg *i, VkFormat fmt, uint32_t w, uint32_t h, uint32_t levels, uint32_t samples, int kind,
             VkImageUsageFlags use);
int  vkd_img_fill(VkImg *i, uint32_t face, uint32_t level, const void *data, VkDeviceSize bytes);   /* a level written */
void vkd_img_mips(VkImg *i);                             /* the other levels made from level 0 */
void vkd_blit(VkImg *from, VkImg *to, int over);         /* all of one into all of the other; over: turned over */
VkShaderModule vkd_module(const uint32_t *code, uint32_t words);
void vkd_img_free(VkImg *i);                             /* once the GPU is done with it */
/* the image for what comes next: a barrier when its layout changes or a write is involved
 * (outside a pass) */
void vkd_use(VkImg *i, VkImageLayout layout, VkPipelineStageFlags2 stage, VkAccessFlags2 access);

/* ── commands ── */
void vkd_open(void);                 /* a batch is being recorded: a new one when there is none (vk_record.h: its commands) */
uint64_t vkd_mark(void);             /* the number that covers everything recorded so far; 0: nothing yet */
int  vkd_wait(uint64_t mark, uint64_t ns);   /* 1 once the GPU reached it; a batch not submitted yet
                                                is, when ns is not 0 */
void vkd_submit(VkSemaphore wait, VkSemaphore signal);   /* the batch, if there is one */
/* bytes of memory for the GPU to copy from or read vertices in, for the batch being recorded */
uint8_t *vkd_staging(VkDeviceSize bytes, VkBuffer *buf, VkDeviceSize *off);
void vkd_stats(char *b, size_t n);   /* since the last call */

void vkd_gone_pipeline(VkPipeline p);                    /* destroyed once the GPU is done with it */
void vkd_gone_pool(VkDescriptorPool p);

/* ── passes, targets, buffers (backend_vk.c) ── */
typedef struct { uint32_t w, h, aw, ah, samples; VkFormat depth; } VkPassArea;   /* the target's size; the part
                                                            that can be drawn in; the depth buffer's format */
int  vk_pass_open(VkPassArea *a);    /* the pass begun, if it isn't; 0: there is nothing to draw into */
void vk_pass_end(void);              /* closed, its waiting clears done: before its images are read */
void vk_pass_pause(void);            /* closed if it is open: before other copies and barriers */
VkImg *vk_target_at(uint32_t target, uint32_t w, uint32_t h);   /* its picture at that size (outside a pass) */
const VkBuf *vk_buffer(uint32_t buf);

/* ── drawing (vk_draw.c) ── */
int  vk_draw_init(void);
void vk_draw_lost(void);             /* others' commands went in between: everything is set again */
void vk_query_break(void);           /* the pass ends: so does the query in it */
void vk_draw_stats(char *b, size_t n);   /* since the last call */

/* ── pipelines (vk_pipeline.c) ── */
void vk_pipelines_init(VkPipelineLayout pl);
VkPipeline vk_pipeline_for(uint32_t pipe, VkFormat depth, uint32_t samples);   /* to draw that with, now */
void vk_pipelines_forget(uint32_t prog);
#ifdef RENDER_BACKEND_H
const RbPipeDesc *vk_pipe_desc(uint32_t h);              /* the renderer's, by handle; NULL: none */
const RbLayoutDesc *vk_layout(uint32_t h);
#endif
void vk_pipeline_stats(char *b, size_t n);
uint32_t vk_hash(const void *p, size_t n);
uint32_t vk_samples(uint32_t n);     /* backend_vk.c: the samples a target asked to have n gets */

/* ── programs (vk_shader.c, vk_glsl.cpp) ── */
/* A program is only its sources until a pipeline is made with it: then it is made (from any thread). */
typedef struct { VkShaderModule vs, fs; } VkdProgram;
const VkdProgram *vk_program_ready(uint32_t id);         /* made if it isn't, waited for; NULL: it can't be */
uint32_t vk_program_like(uint32_t id);                   /* the one that stands in for it, or 0 */
int vk_shader_cache_on(void);
/* the two GLSL sources as SPIR-V (code[0] vertex, code[1] fragment; to be freed), defs after their
 * #version; post: one of post_glsl.h's, its uniforms push constants; 0: they don't compile, the log
 * says why */
int  vkg_spirv(const char *vsrc, const char *fsrc, const char *defs, int post, uint32_t *code[2], uint32_t words[2]);

/* ── over a whole picture (vk_post.c); 0: it couldn't be done ── */
int  vk_post_copy(VkImg *from, VkImg *to);               /* a draw: to may have samples */
int  vk_post_boost(VkImg *from, VkImg *to, float strength, float t, float cx, float cy);
VkImg *vk_post_aa(VkImg *in);                            /* anti-aliased as the settings say, or in itself */
void vk_post_menus(VkImageView view, VkFormat fmt, int w, int h);   /* our menus, into the window's image */
int  vk_scratch(VkImg *i, VkFormat fmt, uint32_t w, uint32_t h);    /* an image to work in, made again at another size */

/* ── the window ── */
/* img shown in the game window, fitted, the sides of a wide menu filled (rb_window_present); 0: not possible (yet) */
int  vkw_present(VkImg *img, double rowk);
void *vkw_instance_window(void);     /* not Windows: the SDL window the surface is made with */

#ifdef __cplusplus
}
#endif
#endif
