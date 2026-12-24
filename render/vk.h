/* vk.h: what the Vulkan backend's files share (backend_vk.c: the interface's calls; vk_device.c:
 * the device, memory, commands; vk_window.c: showing frames).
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
    int lost;                        /* the device is gone: nothing more is done */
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
    uint32_t w, h, levels, layers;
    VkImageLayout layout;            /* as the commands recorded so far leave it... */
    VkPipelineStageFlags2 stage;     /* ...and what they did with it last */
    VkAccessFlags2 access;
} VkImg;
int  vkd_img(VkImg *i, VkFormat fmt, uint32_t w, uint32_t h, uint32_t levels, int cube, VkImageUsageFlags use);
void vkd_img_free(VkImg *i);                             /* once the GPU is done with it */
/* the image for what comes next: a barrier when its layout changes or a write is involved
 * (outside a pass) */
void vkd_use(VkImg *i, VkImageLayout layout, VkPipelineStageFlags2 stage, VkAccessFlags2 access);

/* ── commands ── */
VkCommandBuffer vkd_cmd(void);       /* the batch being recorded (a new one when there is none) */
uint64_t vkd_mark(void);             /* the number that covers everything recorded so far; 0: nothing yet */
int  vkd_wait(uint64_t mark, uint64_t ns);   /* 1 once the GPU reached it; a batch not submitted yet
                                                is, when ns is not 0 */
void vkd_submit(VkSemaphore wait, VkSemaphore signal);   /* the batch, if there is one */
/* bytes of memory for the GPU to copy from, in the batch being recorded */
uint8_t *vkd_staging(VkDeviceSize bytes, VkBuffer *buf, VkDeviceSize *off);
void vkd_stats(char *b, size_t n);   /* since the last call */

/* backend_vk.c: the pass, if one is open, closed (before copies, barriers and submitting) */
void vk_pass_end(void);

/* ── the window ── */
/* img shown in the game window, fitted; 0: not possible (yet) */
int  vkw_present(VkImg *img);
void *vkw_instance_window(void);     /* not Windows: the SDL window the surface is made with */

#endif
