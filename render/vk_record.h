/* vk_record.h: the commands of a batch, written down by the thread that draws (the main one) and
 * given to Vulkan by another (vk_record.c). vkrCmd<name> is vkCmd<name> for the batch being recorded,
 * with everything it points to copied; it begins a batch when there is none (vkd_open). Only what the
 * renderer uses is there, and only as it uses it.
 *
 * What may be touched where: the queue, the command buffers and their pools only by vk_record.c's
 * thread; everything else (images, buffers, descriptor sets, pipelines, the swapchain but for its
 * presents) only by the drawing one, which gives nothing back before the GPU is past the batch that
 * used it, and so past its recording. */
#ifndef RENDER_VK_RECORD_H
#define RENDER_VK_RECORD_H
#include "vk.h"

#ifdef __cplusplus
extern "C" {
#endif

void vkr_thread_start(void);         /* from here on by a thread of its own, unless RECOMP_VK_THREAD=0 */
int  vkr_threaded(void);
void vkr_flush(void);                /* what is written so far may be read */
void vkr_drain(void);                /* ...and has been given to Vulkan */

/* ── batches (vk_device.c) and frames shown (vk_window.c) ── */
void vkr_begin(VkCommandPool pool, VkCommandBuffer cb, VkQueryPool times, uint32_t at);   /* its begin and end
                                        on the GPU are times' queries at and at + 1 (null: not timed) */
/* the batch submitted: `time` reaches `value` once the GPU is done with it */
void vkr_submit(VkSemaphore time, uint64_t value, VkSemaphore wait, VkSemaphore signal);
void vkr_present(VkSwapchainKHR sc, uint32_t image, VkSemaphore wait);
VkResult vkr_presented(void);        /* once every frame given to vkr_present is: the last one's result */
void vkr_stats(char *b, size_t n);   /* since the last call */

/* ── commands ── */
void vkrCmdBeginRendering(const VkRenderingInfo *i);     /* one colour attachment, no pNext */
void vkrCmdEndRendering(void);
void vkrCmdDraw(uint32_t count, uint32_t first);
void vkrCmdDrawIndexed(uint32_t count, uint32_t first, int32_t base);
void vkrCmdClearAttachments(uint32_t n, const VkClearAttachment *a, const VkClearRect *r);

void vkrCmdBindPipeline(VkPipeline p);                   /* (graphics, as the sets) */
void vkrCmdBindDescriptorSets(VkPipelineLayout l, uint32_t first, uint32_t n, const VkDescriptorSet *s,
                              uint32_t noff, const uint32_t *off);
void vkrCmdPushConstants(VkPipelineLayout l, uint32_t bytes, const void *data);   /* vertex and fragment, from 0 */
void vkrCmdBindVertexBuffers(uint32_t n, const VkBuffer *b, const VkDeviceSize *off);
void vkrCmdBindIndexBuffer(VkBuffer b);                  /* 32-bit indices, from 0 */
void vkrCmdSetViewport(uint32_t w, uint32_t h);
void vkrCmdSetScissor(const VkRect2D *r);
void vkrCmdSetDepthTestEnable(VkBool32 on);
void vkrCmdSetDepthWriteEnable(VkBool32 on);
void vkrCmdSetDepthCompareOp(VkCompareOp op);
void vkrCmdSetDepthBiasEnable(VkBool32 on);
void vkrCmdSetDepthBias(float constant, float slope);
void vkrCmdSetStencilTestEnable(VkBool32 on);            /* (both faces alike) */
void vkrCmdSetStencilOp(VkStencilOp fail, VkStencilOp pass, VkStencilOp zfail, VkCompareOp op);
void vkrCmdSetStencilCompareMask(uint32_t mask);
void vkrCmdSetStencilWriteMask(uint32_t mask);
void vkrCmdSetStencilReference(uint32_t ref);
void vkrCmdSetCullMode(VkCullModeFlags mode);
void vkrCmdSetFrontFace(VkFrontFace f);
void vkrCmdSetBlendConstants(const float c[4]);
void vkrCmdBeginQuery(VkQueryPool pool, uint32_t query, VkQueryControlFlags flags);
void vkrCmdEndQuery(VkQueryPool pool, uint32_t query);

void vkrCmdImageBarrier(const VkImageMemoryBarrier2 *b);
void vkrCmdMemoryBarrier(const VkMemoryBarrier2 *b);
void vkrCmdBlitImage(VkImage from, VkImageLayout fl, VkImage to, VkImageLayout tl, const VkImageBlit *b, VkFilter f);
void vkrCmdResolveImage(VkImage from, VkImage to, const VkImageResolve *r);           /* TRANSFER_SRC, _DST */
void vkrCmdCopyBufferToImage(VkBuffer from, VkImage to, const VkBufferImageCopy *c);  /* TRANSFER_DST */
void vkrCmdCopyImageToBuffer(VkImage from, VkBuffer to, const VkBufferImageCopy *c);  /* TRANSFER_SRC */
void vkrCmdClearColorImage(VkImage i, const VkClearColorValue *c);                    /* level 0, TRANSFER_DST */
void vkrCmdClearDepthStencilImage(VkImage i, const VkClearDepthStencilValue *v);

#ifdef __cplusplus
}
#endif
#endif
