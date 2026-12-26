/* vk_record.c: the Vulkan backend's commands on a thread of their own (vk_record.h).
 *
 * A draw is many small calls into the driver, dear where they pass through Wine, and all of it was the
 * main thread's work beside the game's. Here the main thread only writes them down, in a ring read by
 * the thread that makes them, in order: the batches begun and submitted and the frames shown too, so
 * the queue is that thread's alone. A record is a head of 8 bytes (what, how long, a number) and what
 * the call needs.
 *
 * The writer tells the reader of new records every PUBLISH bytes and at each submit; the reader sleeps
 * when there are none. Without the thread (RECOMP_VK_THREAD=0) the same records are read at the same
 * points by the main thread itself. */
#include "vk_record.h"
#include "spent.h"
#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RING    (4u << 20)           /* bytes, a power of two: several of the busiest frames */
#define PUBLISH (32u << 10)

enum {
    R_PAD,                           /* the ring's end: the next record is at its start */
    R_BEGIN, R_SUBMIT, R_PRESENT,
    R_PASS, R_PASS_END, R_DRAW, R_DRAW_INDEXED, R_CLEAR,
    R_PIPELINE, R_SETS, R_PUSH, R_VERTEX, R_INDEX, R_VIEWPORT, R_SCISSOR,
    R_Z_TEST, R_Z_WRITE, R_Z_OP, R_BIAS_ON, R_BIAS, R_S_TEST, R_S_OP, R_S_MASK, R_S_WMASK, R_S_REF,
    R_CULL, R_FRONT, R_BLEND, R_QUERY, R_QUERY_END,
    R_IMAGE, R_MEMORY, R_BLIT, R_RESOLVE, R_FILL, R_READ, R_CLEAR_COLOR, R_CLEAR_DEPTH
};

typedef struct { uint32_t what, n; } Head;                       /* what: the kind, and the bytes in all << 8 */
typedef struct { VkCommandPool pool; VkCommandBuffer cb; VkQueryPool times; } RBegin;
typedef struct { VkSemaphore time, wait, signal; uint64_t value; } RSubmit;
typedef struct { VkSwapchainKHR sc; VkSemaphore wait; } RPresent;
typedef struct { VkRect2D area; int depth, stencil; VkRenderingAttachmentInfo a[3]; } RPass;
typedef struct { uint32_t first; int32_t base; } RDraw;
typedef struct { VkClearRect r; VkClearAttachment a[2]; } RClear;
typedef struct { VkPipelineLayout l; uint32_t first, noff; VkDescriptorSet s[2]; uint32_t off[6]; } RSets;   /* (RB_CB_N offsets: 5) */
typedef struct { VkPipelineLayout l; uint8_t data[32]; } RPush;
typedef struct { VkBuffer b; VkDeviceSize off; } RVertex;
typedef struct { uint32_t h, pad; } RSize;
typedef struct { float constant, slope; } RBias;
typedef struct { uint32_t pass, zfail, op, pad; } RStencil;
typedef struct { VkQueryPool pool; uint32_t query, pad; } RQuery;
typedef struct { VkImage from, to; VkImageLayout fl, tl; VkImageBlit b; } RBlit;
typedef struct { VkImage from, to; VkImageResolve r; } RResolve;
typedef struct { VkImage i; VkBuffer b; VkBufferImageCopy c; } RCopy;
typedef struct { VkImage i; union { VkClearColorValue c; VkClearDepthStencilValue z; } v; } RClearImage;

/* The ring. Places count up for ever, taken modulo its size. */
static union { uint64_t align; uint8_t b[RING]; } s_ring;
static uint32_t s_wr, s_told;        /* the writer's: written up to here, and told the reader up to here */
static uint32_t s_rd;                /* the reader's */
static SDL_atomic_t s_a_wr, s_a_rd;  /* what the other side may know of them */
static SDL_atomic_t s_asleep, s_waiting;   /* the reader sleeps; the writer waits for the reader */
static SDL_sem *s_work, *s_moved;
static int s_on;                     /* there is a thread */

static uint32_t s_presents;          /* the writer's count of them... */
static SDL_atomic_t s_a_presents, s_a_result;   /* ...the reader's, and how the last went */
static uint32_t s_n_wait;            /* since the last report: waits for the reader, and their time */
static uint64_t s_t_wait;

/* ── the reader ────────────────────────────────────────────────────────── */
static VkCommandBuffer s_cb;         /* of the batch being recorded */
static VkQueryPool s_times;          /* its begin and end go in there, at s_time_at (null: not timed) */
static uint32_t s_time_at;

static void submit(const RSubmit *r)
{
    VkCommandBufferSubmitInfo c = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO };
    VkSemaphoreSubmitInfo w = { VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO }, s[2];
    VkSubmitInfo2 si = { VK_STRUCTURE_TYPE_SUBMIT_INFO_2 };
    if (s_times)
        vkCmdWriteTimestamp2(s_cb, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, s_times, s_time_at + 1);
    vkd_ok(vkEndCommandBuffer(s_cb), "vkEndCommandBuffer");
    c.commandBuffer = s_cb;
    memset(s, 0, sizeof s);
    s[0].sType = s[1].sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
    s[0].semaphore = r->time;
    s[0].value = r->value;
    s[0].stageMask = s[1].stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    s[1].semaphore = r->signal;
    w.semaphore = r->wait;
    w.stageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT | VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    si.waitSemaphoreInfoCount = r->wait ? 1 : 0;
    si.pWaitSemaphoreInfos = &w;
    si.commandBufferInfoCount = 1;
    si.pCommandBufferInfos = &c;
    si.signalSemaphoreInfoCount = r->signal ? 2 : 1;
    si.pSignalSemaphoreInfos = s;
    if (!g_vk.lost && !vkd_ok(vkQueueSubmit2(g_vk.q, 1, &si, VK_NULL_HANDLE), "vkQueueSubmit2"))
        g_vk.lost = 1;               /* its number would never be reached */
}

static void present(const RPresent *r, uint32_t image)
{
    VkPresentInfoKHR pi = { VK_STRUCTURE_TYPE_PRESENT_INFO_KHR };
    VkResult res = VK_ERROR_DEVICE_LOST;
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &r->wait;
    pi.swapchainCount = 1;
    pi.pSwapchains = &r->sc;
    pi.pImageIndices = &image;
    if (!g_vk.lost)
        res = vkQueuePresentKHR(g_vk.q, &pi);
    SDL_AtomicSet(&s_a_result, (int)res);
    SDL_AtomicAdd(&s_a_presents, 1);
}

static void barriers(const VkMemoryBarrier2 *m, const VkImageMemoryBarrier2 *i)
{
    VkDependencyInfo d = { VK_STRUCTURE_TYPE_DEPENDENCY_INFO };
    d.memoryBarrierCount = m ? 1 : 0; d.pMemoryBarriers = m;
    d.imageMemoryBarrierCount = i ? 1 : 0; d.pImageMemoryBarriers = i;
    vkCmdPipelineBarrier2(s_cb, &d);
}

static void one(uint32_t what, uint32_t n, const void *p)
{
    const VkPipelineBindPoint gfx = VK_PIPELINE_BIND_POINT_GRAPHICS;
    const VkStencilFaceFlags both = VK_STENCIL_FACE_FRONT_AND_BACK;
    const VkImageLayout src = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    const VkCommandBuffer cb = s_cb;
    switch (what) {
    case R_BEGIN: {
        const RBegin *r = (const RBegin *)p;
        VkCommandBufferBeginInfo bi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
        bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkd_ok(vkResetCommandPool(g_vk.dev, r->pool, 0), "vkResetCommandPool");
        vkd_ok(vkBeginCommandBuffer(r->cb, &bi), "vkBeginCommandBuffer");
        s_cb = r->cb;
        s_times = r->times;
        s_time_at = n;
        if (s_times) {
            vkCmdResetQueryPool(s_cb, s_times, n, 2);
            vkCmdWriteTimestamp2(s_cb, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, s_times, n);
        }
        break;
    }
    case R_SUBMIT:  submit((const RSubmit *)p); break;
    case R_PRESENT: present((const RPresent *)p, n); break;
    case R_PASS: {
        const RPass *r = (const RPass *)p;
        VkRenderingInfo ri = { VK_STRUCTURE_TYPE_RENDERING_INFO };
        ri.renderArea = r->area;
        ri.layerCount = ri.colorAttachmentCount = 1;
        ri.pColorAttachments = &r->a[0];
        ri.pDepthAttachment = r->depth ? &r->a[1] : NULL;
        ri.pStencilAttachment = r->stencil ? &r->a[2] : NULL;
        vkCmdBeginRendering(cb, &ri);
        break;
    }
    case R_PASS_END: vkCmdEndRendering(cb); break;
    case R_DRAW:     vkCmdDraw(cb, n, 1, ((const RDraw *)p)->first, 0); break;
    case R_DRAW_INDEXED: vkCmdDrawIndexed(cb, n, 1, ((const RDraw *)p)->first, ((const RDraw *)p)->base, 0); break;
    case R_CLEAR:    vkCmdClearAttachments(cb, n, ((const RClear *)p)->a, 1, &((const RClear *)p)->r); break;
    case R_PIPELINE: vkCmdBindPipeline(cb, gfx, *(const VkPipeline *)p); break;
    case R_SETS: {
        const RSets *r = (const RSets *)p;
        vkCmdBindDescriptorSets(cb, gfx, r->l, r->first, n, r->s, r->noff, r->off);
        break;
    }
    case R_PUSH:
        vkCmdPushConstants(cb, ((const RPush *)p)->l, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, n,
                           ((const RPush *)p)->data);
        break;
    case R_VERTEX: {
        const RVertex *r = (const RVertex *)p;
        VkBuffer b[17];
        VkDeviceSize off[17];
        uint32_t i;
        for (i = 0; i < n; i++) { b[i] = r[i].b; off[i] = r[i].off; }
        vkCmdBindVertexBuffers(cb, 0, n, b, off);
        break;
    }
    case R_INDEX:    vkCmdBindIndexBuffer(cb, *(const VkBuffer *)p, 0, VK_INDEX_TYPE_UINT32); break;
    case R_VIEWPORT: {
        const VkViewport v = { 0.0f, 0.0f, (float)n, (float)((const RSize *)p)->h, 0.0f, 1.0f };
        vkCmdSetViewport(cb, 0, 1, &v);
        break;
    }
    case R_SCISSOR:  vkCmdSetScissor(cb, 0, 1, (const VkRect2D *)p); break;
    case R_Z_TEST:   vkCmdSetDepthTestEnable(cb, n); break;
    case R_Z_WRITE:  vkCmdSetDepthWriteEnable(cb, n); break;
    case R_Z_OP:     vkCmdSetDepthCompareOp(cb, (VkCompareOp)n); break;
    case R_BIAS_ON:  vkCmdSetDepthBiasEnable(cb, n); break;
    case R_BIAS:     vkCmdSetDepthBias(cb, ((const RBias *)p)->constant, 0.0f, ((const RBias *)p)->slope); break;
    case R_S_TEST:   vkCmdSetStencilTestEnable(cb, n); break;
    case R_S_OP: {
        const RStencil *r = (const RStencil *)p;
        vkCmdSetStencilOp(cb, both, (VkStencilOp)n, (VkStencilOp)r->pass, (VkStencilOp)r->zfail, (VkCompareOp)r->op);
        break;
    }
    case R_S_MASK:   vkCmdSetStencilCompareMask(cb, both, n); break;
    case R_S_WMASK:  vkCmdSetStencilWriteMask(cb, both, n); break;
    case R_S_REF:    vkCmdSetStencilReference(cb, both, n); break;
    case R_CULL:     vkCmdSetCullMode(cb, n); break;
    case R_FRONT:    vkCmdSetFrontFace(cb, (VkFrontFace)n); break;
    case R_BLEND:    vkCmdSetBlendConstants(cb, (const float *)p); break;
    case R_QUERY:    vkCmdBeginQuery(cb, ((const RQuery *)p)->pool, ((const RQuery *)p)->query, n); break;
    case R_QUERY_END: vkCmdEndQuery(cb, ((const RQuery *)p)->pool, ((const RQuery *)p)->query); break;
    case R_IMAGE:    barriers(NULL, (const VkImageMemoryBarrier2 *)p); break;
    case R_MEMORY:   barriers((const VkMemoryBarrier2 *)p, NULL); break;
    case R_BLIT: {
        const RBlit *r = (const RBlit *)p;
        vkCmdBlitImage(cb, r->from, r->fl, r->to, r->tl, 1, &r->b, (VkFilter)n);
        break;
    }
    case R_RESOLVE:
        vkCmdResolveImage(cb, ((const RResolve *)p)->from, src, ((const RResolve *)p)->to, dst, 1, &((const RResolve *)p)->r);
        break;
    case R_FILL: vkCmdCopyBufferToImage(cb, ((const RCopy *)p)->b, ((const RCopy *)p)->i, dst, 1, &((const RCopy *)p)->c); break;
    case R_READ: vkCmdCopyImageToBuffer(cb, ((const RCopy *)p)->i, src, ((const RCopy *)p)->b, 1, &((const RCopy *)p)->c); break;
    case R_CLEAR_COLOR: {
        const VkImageSubresourceRange all = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        vkCmdClearColorImage(cb, ((const RClearImage *)p)->i, dst, &((const RClearImage *)p)->v.c, 1, &all);
        break;
    }
    case R_CLEAR_DEPTH: {
        const VkImageSubresourceRange all = { VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT, 0, 1, 0, 1 };
        vkCmdClearDepthStencilImage(cb, ((const RClearImage *)p)->i, dst, &((const RClearImage *)p)->v.z, 1, &all);
        break;
    }
    }
}

/* how far it got; the writer woken if it waits for that */
static void moved(void)
{
    SDL_AtomicSet(&s_a_rd, (int)s_rd);
    if (SDL_AtomicGet(&s_waiting) && SDL_AtomicCAS(&s_waiting, 1, 0))
        SDL_SemPost(s_moved);
}

static void read_up_to(uint32_t end)
{
    uint32_t last = s_rd;
    while (s_rd != end) {
        const uint8_t *at = &s_ring.b[s_rd & (RING - 1)];
        const Head *h = (const Head *)at;
        one(h->what & 0xFF, h->n, at + sizeof *h);
        s_rd += h->what >> 8;
        if (s_on && s_rd - last >= PUBLISH) { last = s_rd; moved(); }
    }
}

static int SDLCALL thread_main(void *u)
{
    (void)u;
    for (;;) {
        const uint32_t end = (uint32_t)SDL_AtomicGet(&s_a_wr);
        if (end != s_rd) {
            read_up_to(end);
            moved();
            continue;
        }
        SDL_AtomicSet(&s_asleep, 1);
        if ((uint32_t)SDL_AtomicGet(&s_a_wr) != s_rd && SDL_AtomicCAS(&s_asleep, 1, 0))
            continue;                /* some came just then */
        SDL_SemWait(s_work);         /* (whoever clears s_asleep posts it, but for the line above) */
    }
    return 0;
}

/* ── the writer ────────────────────────────────────────────────────────── */
void vkr_flush(void)
{
    if (s_told == s_wr)
        return;
    s_told = s_wr;
    if (!s_on) {
        read_up_to(s_wr);
        return;
    }
    SDL_AtomicSet(&s_a_wr, (int)s_wr);
    if (SDL_AtomicGet(&s_asleep) && SDL_AtomicCAS(&s_asleep, 1, 0))
        SDL_SemPost(s_work);
}

/* until enough(x), told of each step the reader takes */
static void wait_reader(int (*enough)(uint32_t x), uint32_t x)
{
    uint64_t t;
    vkr_flush();
    if (!s_on || enough(x))
        return;
    t = SDL_GetPerformanceCounter();
    while (!enough(x)) {
        SDL_AtomicSet(&s_waiting, 1);
        if (enough(x) && SDL_AtomicCAS(&s_waiting, 1, 0))
            break;
        SDL_SemWait(s_moved);
    }
    s_n_wait++;
    t = SDL_GetPerformanceCounter() - t;
    s_t_wait += t;
    g_render_spent.thread += (double)t * 1000.0 / (double)SDL_GetPerformanceFrequency();
}

static int all_read(uint32_t x) { return (uint32_t)SDL_AtomicGet(&s_a_rd) == x; }
static int has_room(uint32_t end) { return end - (uint32_t)SDL_AtomicGet(&s_a_rd) <= RING; }
static int all_presented(uint32_t n) { return (uint32_t)SDL_AtomicGet(&s_a_presents) == n; }

void vkr_drain(void) { wait_reader(all_read, s_wr); }

/* a record's place */
static void *put(uint32_t what, uint32_t n, uint32_t bytes)
{
    const uint32_t size = (uint32_t)sizeof(Head) + ((bytes + 7u) & ~7u);
    uint32_t left;
    Head *h;
    if (s_wr - s_told >= PUBLISH)    /* (what is before this one is whole) */
        vkr_flush();
    left = RING - (s_wr & (RING - 1));
    if (left < size) {
        if (s_on) wait_reader(has_room, s_wr + left);
        else vkr_flush();
        h = (Head *)&s_ring.b[s_wr & (RING - 1)];
        h->what = left << 8 | R_PAD;
        h->n = 0;
        s_wr += left;
    }
    if (s_on && !has_room(s_wr + size))
        wait_reader(has_room, s_wr + size);
    h = (Head *)&s_ring.b[s_wr & (RING - 1)];
    h->what = size << 8 | what;
    h->n = n;
    s_wr += size;
    return h + 1;
}
/* ...and one of a command, in a batch */
static void *cmd(uint32_t what, uint32_t n, uint32_t bytes) { vkd_open(); return put(what, n, bytes); }
#define PUT(type, what, n) ((type *)cmd(what, n, sizeof(type)))

int vkr_threaded(void) { return s_on; }

void vkr_thread_start(void)
{
    const char *e = getenv("RECOMP_VK_THREAD");
    SDL_Thread *t;
    if (s_on)
        return;
    if (e && e[0] == '0') {
        VK_LOG("commands recorded by the main thread (RECOMP_VK_THREAD=0)\n");
        return;
    }
    vkr_flush();
    s_work = SDL_CreateSemaphore(0);
    s_moved = SDL_CreateSemaphore(0);
    SDL_AtomicSet(&s_a_wr, (int)s_wr);
    SDL_AtomicSet(&s_a_rd, (int)s_rd);
    s_on = 1;
    if (!s_work || !s_moved || !(t = SDL_CreateThreadWithStackSize(thread_main, "vulkan", 1u << 20, NULL))) {
        s_on = 0;
        VK_LOG("no thread for the commands: the main one records them\n");
        return;
    }
    SDL_DetachThread(t);
    VK_LOG("commands recorded by a thread of their own\n");
}

void vkr_stats(char *b, size_t n)
{
    if (s_on)
        snprintf(b, n, "%u waits for the thread that records, %.1f ms", s_n_wait,
                 (double)s_t_wait * 1000.0 / (double)SDL_GetPerformanceFrequency());
    else if (n)
        snprintf(b, n, "recorded by the main thread");
    s_n_wait = 0;
    s_t_wait = 0;
}

void vkr_begin(VkCommandPool pool, VkCommandBuffer cb, VkQueryPool times, uint32_t at)
{
    RBegin *r = (RBegin *)put(R_BEGIN, at, sizeof *r);
    r->pool = pool; r->cb = cb; r->times = times;
}

void vkr_submit(VkSemaphore time, uint64_t value, VkSemaphore wait, VkSemaphore signal)
{
    RSubmit *r = (RSubmit *)put(R_SUBMIT, 0, sizeof *r);
    r->time = time; r->value = value; r->wait = wait; r->signal = signal;
    vkr_flush();
}

void vkr_present(VkSwapchainKHR sc, uint32_t image, VkSemaphore wait)
{
    RPresent *r = (RPresent *)put(R_PRESENT, image, sizeof *r);
    r->sc = sc; r->wait = wait;
    s_presents++;
    vkr_flush();
}

VkResult vkr_presented(void)
{
    wait_reader(all_presented, s_presents);
    return (VkResult)SDL_AtomicGet(&s_a_result);
}

/* ── commands ──────────────────────────────────────────────────────────── */
void vkrCmdBeginRendering(const VkRenderingInfo *i)
{
    RPass *r = PUT(RPass, R_PASS, 0);
    r->area = i->renderArea;
    r->a[0] = i->pColorAttachments[0];
    if ((r->depth = i->pDepthAttachment != NULL)) r->a[1] = *i->pDepthAttachment;
    if ((r->stencil = i->pStencilAttachment != NULL)) r->a[2] = *i->pStencilAttachment;
}
void vkrCmdEndRendering(void) { cmd(R_PASS_END, 0, 0); }
void vkrCmdDraw(uint32_t count, uint32_t first) { PUT(RDraw, R_DRAW, count)->first = first; }
void vkrCmdDrawIndexed(uint32_t count, uint32_t first, int32_t base)
{
    RDraw *r = PUT(RDraw, R_DRAW_INDEXED, count);
    r->first = first; r->base = base;
}
void vkrCmdClearAttachments(uint32_t n, const VkClearAttachment *a, const VkClearRect *rect)
{
    RClear *r = PUT(RClear, R_CLEAR, n);
    r->r = *rect;
    memcpy(r->a, a, n * sizeof *a);
}

void vkrCmdBindPipeline(VkPipeline p) { *PUT(VkPipeline, R_PIPELINE, 0) = p; }
void vkrCmdBindDescriptorSets(VkPipelineLayout l, uint32_t first, uint32_t n, const VkDescriptorSet *s,
                              uint32_t noff, const uint32_t *off)
{
    RSets *r = PUT(RSets, R_SETS, n);
    uint32_t i;
    r->l = l; r->first = first; r->noff = noff;
    for (i = 0; i < n; i++) r->s[i] = s[i];
    for (i = 0; i < noff; i++) r->off[i] = off[i];
}
void vkrCmdPushConstants(VkPipelineLayout l, uint32_t bytes, const void *data)
{
    RPush *r = PUT(RPush, R_PUSH, bytes);
    r->l = l;
    memcpy(r->data, data, bytes);
}
void vkrCmdBindVertexBuffers(uint32_t n, const VkBuffer *b, const VkDeviceSize *off)
{
    RVertex *r = (RVertex *)cmd(R_VERTEX, n, n * (uint32_t)sizeof *r);
    uint32_t i;
    for (i = 0; i < n; i++) { r[i].b = b[i]; r[i].off = off[i]; }
}
void vkrCmdBindIndexBuffer(VkBuffer b) { *PUT(VkBuffer, R_INDEX, 0) = b; }
void vkrCmdSetViewport(uint32_t w, uint32_t h) { PUT(RSize, R_VIEWPORT, w)->h = h; }
void vkrCmdSetScissor(const VkRect2D *r) { *PUT(VkRect2D, R_SCISSOR, 0) = *r; }
void vkrCmdSetDepthTestEnable(VkBool32 on) { cmd(R_Z_TEST, on, 0); }
void vkrCmdSetDepthWriteEnable(VkBool32 on) { cmd(R_Z_WRITE, on, 0); }
void vkrCmdSetDepthCompareOp(VkCompareOp op) { cmd(R_Z_OP, (uint32_t)op, 0); }
void vkrCmdSetDepthBiasEnable(VkBool32 on) { cmd(R_BIAS_ON, on, 0); }
void vkrCmdSetDepthBias(float constant, float slope)
{
    RBias *r = PUT(RBias, R_BIAS, 0);
    r->constant = constant; r->slope = slope;
}
void vkrCmdSetStencilTestEnable(VkBool32 on) { cmd(R_S_TEST, on, 0); }
void vkrCmdSetStencilOp(VkStencilOp fail, VkStencilOp pass, VkStencilOp zfail, VkCompareOp op)
{
    RStencil *r = PUT(RStencil, R_S_OP, (uint32_t)fail);
    r->pass = (uint32_t)pass; r->zfail = (uint32_t)zfail; r->op = (uint32_t)op;
}
void vkrCmdSetStencilCompareMask(uint32_t mask) { cmd(R_S_MASK, mask, 0); }
void vkrCmdSetStencilWriteMask(uint32_t mask) { cmd(R_S_WMASK, mask, 0); }
void vkrCmdSetStencilReference(uint32_t ref) { cmd(R_S_REF, ref, 0); }
void vkrCmdSetCullMode(VkCullModeFlags mode) { cmd(R_CULL, mode, 0); }
void vkrCmdSetFrontFace(VkFrontFace f) { cmd(R_FRONT, (uint32_t)f, 0); }
void vkrCmdSetBlendConstants(const float c[4]) { memcpy(cmd(R_BLEND, 0, 16), c, 16); }
void vkrCmdBeginQuery(VkQueryPool pool, uint32_t query, VkQueryControlFlags flags)
{
    RQuery *r = PUT(RQuery, R_QUERY, flags);
    r->pool = pool; r->query = query;
}
void vkrCmdEndQuery(VkQueryPool pool, uint32_t query)
{
    RQuery *r = PUT(RQuery, R_QUERY_END, 0);
    r->pool = pool; r->query = query;
}

void vkrCmdImageBarrier(const VkImageMemoryBarrier2 *b) { *PUT(VkImageMemoryBarrier2, R_IMAGE, 0) = *b; }
void vkrCmdMemoryBarrier(const VkMemoryBarrier2 *b) { *PUT(VkMemoryBarrier2, R_MEMORY, 0) = *b; }
void vkrCmdBlitImage(VkImage from, VkImageLayout fl, VkImage to, VkImageLayout tl, const VkImageBlit *b, VkFilter f)
{
    RBlit *r = PUT(RBlit, R_BLIT, (uint32_t)f);
    r->from = from; r->to = to; r->fl = fl; r->tl = tl; r->b = *b;
}
void vkrCmdResolveImage(VkImage from, VkImage to, const VkImageResolve *c)
{
    RResolve *r = PUT(RResolve, R_RESOLVE, 0);
    r->from = from; r->to = to; r->r = *c;
}
void vkrCmdCopyBufferToImage(VkBuffer from, VkImage to, const VkBufferImageCopy *c)
{
    RCopy *r = PUT(RCopy, R_FILL, 0);
    r->b = from; r->i = to; r->c = *c;
}
void vkrCmdCopyImageToBuffer(VkImage from, VkBuffer to, const VkBufferImageCopy *c)
{
    RCopy *r = PUT(RCopy, R_READ, 0);
    r->i = from; r->b = to; r->c = *c;
}
void vkrCmdClearColorImage(VkImage i, const VkClearColorValue *c)
{
    RClearImage *r = PUT(RClearImage, R_CLEAR_COLOR, 0);
    r->i = i; r->v.c = *c;
}
void vkrCmdClearDepthStencilImage(VkImage i, const VkClearDepthStencilValue *v)
{
    RClearImage *r = PUT(RClearImage, R_CLEAR_DEPTH, 0);
    r->i = i; r->v.z = *v;
}
