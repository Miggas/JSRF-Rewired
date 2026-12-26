/* the check of render/vk_record.c (run.sh): random commands written as fast as they can be, against a
 * Vulkan that only checks that each comes whole, in order, once. */
#include "../../render/vk_record.h"
#include "../../render/spent.h"
#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef OWN_ATOMICS
/* SDL's own, for the thread sanitizer: it doesn't see into the library, and would take all that these
 * put in order for races */
int SDL_AtomicGet(SDL_atomic_t *a) { return __atomic_load_n(&a->value, __ATOMIC_SEQ_CST); }
int SDL_AtomicSet(SDL_atomic_t *a, int v) { return __atomic_exchange_n(&a->value, v, __ATOMIC_SEQ_CST); }
int SDL_AtomicAdd(SDL_atomic_t *a, int v) { return __atomic_fetch_add(&a->value, v, __ATOMIC_SEQ_CST); }
SDL_bool SDL_AtomicCAS(SDL_atomic_t *a, int was, int v)
{ return __atomic_compare_exchange_n(&a->value, &was, v, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST) ? SDL_TRUE : SDL_FALSE; }
#endif

VkCore g_vk;
RenderSpent g_render_spent;
int vkd_ok(VkResult r, const char *what) { (void)what; return r >= 0; }
static uint64_t s_next = 1;
static int s_open;
void vkd_open(void) { if (!s_open) { s_open = 1; vkr_begin((VkCommandPool)(uintptr_t)s_next, (VkCommandBuffer)(uintptr_t)s_next, VK_NULL_HANDLE, 0); } }

/* both sides make the same numbers */
static uint32_t rnd(uint64_t *s) { *s = *s * 6364136223846793005ull + 1442695040888963407ull; return (uint32_t)(*s >> 33); }
static uint64_t s_w = 1, s_r = 1;
static unsigned long s_bad, s_seen, s_batches, s_presents;
static int s_slow;
#define WANT(x) do { if (!(x)) { if (s_bad++ < 10) printf("wrong at record %lu: %s\n", s_seen, #x); } } while (0)
static void seen(void) { s_seen++; if (s_slow && !(s_seen & 0x3FFF)) SDL_Delay(1); }

static VKAPI_ATTR void VKAPI_CALL draw(VkCommandBuffer cb, uint32_t n, uint32_t inst, uint32_t first, int32_t base, uint32_t fi)
{ WANT(n == rnd(&s_r)); WANT(first == rnd(&s_r)); WANT((uint32_t)base == rnd(&s_r)); WANT(inst == 1 && !fi && cb); seen(); }
static VKAPI_ATTR void VKAPI_CALL sets(VkCommandBuffer cb, VkPipelineBindPoint bp, VkPipelineLayout l, uint32_t first, uint32_t n,
                                       const VkDescriptorSet *s, uint32_t no, const uint32_t *o)
{
    uint32_t i;
    (void)cb; (void)bp;
    WANT((uint64_t)l == rnd(&s_r)); WANT(first == rnd(&s_r) % 2); WANT(n == 1 + rnd(&s_r) % 2);
    for (i = 0; i < n; i++) WANT((uint64_t)s[i] == rnd(&s_r));
    WANT(no == rnd(&s_r) % 6);
    for (i = 0; i < no; i++) WANT(o[i] == rnd(&s_r));
    seen();
}
static VKAPI_ATTR void VKAPI_CALL verts(VkCommandBuffer cb, uint32_t f, uint32_t n, const VkBuffer *b, const VkDeviceSize *o)
{
    uint32_t i;
    (void)cb;
    WANT(!f && n == 1 + rnd(&s_r) % 17);
    for (i = 0; i < n; i++) { WANT((uint64_t)b[i] == rnd(&s_r)); WANT(o[i] == rnd(&s_r)); }
    seen();
}
static VKAPI_ATTR void VKAPI_CALL ztest(VkCommandBuffer cb, VkBool32 on) { (void)cb; WANT(on == rnd(&s_r)); seen(); }
static VKAPI_ATTR void VKAPI_CALL barrier(VkCommandBuffer cb, const VkDependencyInfo *d)
{
    (void)cb;
    WANT(d->imageMemoryBarrierCount == 1 && !d->memoryBarrierCount);
    WANT((uint64_t)d->pImageMemoryBarriers->image == rnd(&s_r)); WANT(d->pImageMemoryBarriers->subresourceRange.layerCount == rnd(&s_r));
    seen();
}
static VKAPI_ATTR void VKAPI_CALL pass(VkCommandBuffer cb, const VkRenderingInfo *i)
{
    (void)cb;
    WANT((uint64_t)i->pColorAttachments->imageView == rnd(&s_r));
    if (rnd(&s_r) & 1) { WANT(i->pDepthAttachment && (uint64_t)i->pDepthAttachment->imageView == rnd(&s_r)); WANT(i->pStencilAttachment != NULL); }
    else WANT(!i->pDepthAttachment && !i->pStencilAttachment);
    seen();
}
static VKAPI_ATTR VkResult VKAPI_CALL reset(VkDevice d, VkCommandPool p, VkCommandPoolResetFlags f) { (void)d; (void)p; (void)f; return VK_SUCCESS; }
static uint64_t s_cb_no;
static VKAPI_ATTR VkResult VKAPI_CALL begin(VkCommandBuffer cb, const VkCommandBufferBeginInfo *i) { (void)i; WANT((uintptr_t)cb == ++s_cb_no); return VK_SUCCESS; }
static VKAPI_ATTR VkResult VKAPI_CALL end(VkCommandBuffer cb) { (void)cb; return VK_SUCCESS; }
static VKAPI_ATTR VkResult VKAPI_CALL submit(VkQueue q, uint32_t n, const VkSubmitInfo2 *s, VkFence f)
{ (void)q; (void)f; WANT(n == 1 && s->pSignalSemaphoreInfos[0].value == s_cb_no); s_batches++; return VK_SUCCESS; }
static VKAPI_ATTR VkResult VKAPI_CALL shown(VkQueue q, const VkPresentInfoKHR *p) { (void)q; s_presents++; return p->pImageIndices[0] & 1 ? VK_SUBOPTIMAL_KHR : VK_SUCCESS; }

/* one random command (its kind from a series of its own: the reader sees that by which is called) */
static uint64_t s_kind = 7;
static void command(void)
{
    uint32_t i, a, b, c;
    switch (rnd(&s_kind) % 12) {
    case 0: { VkDescriptorSet s[2]; uint32_t o[5], f, n, no; VkPipelineLayout l = (VkPipelineLayout)(uint64_t)rnd(&s_w);
        f = rnd(&s_w) % 2; n = 1 + rnd(&s_w) % 2; for (i = 0; i < n; i++) s[i] = (VkDescriptorSet)(uint64_t)rnd(&s_w);
        no = rnd(&s_w) % 6; for (i = 0; i < no; i++) o[i] = rnd(&s_w);
        vkrCmdBindDescriptorSets(l, f, n, s, no, o); break; }
    case 1: { VkBuffer bf[17]; VkDeviceSize o[17]; const uint32_t n = 1 + rnd(&s_w) % 17;
        for (i = 0; i < n; i++) { bf[i] = (VkBuffer)(uint64_t)rnd(&s_w); o[i] = rnd(&s_w); }
        vkrCmdBindVertexBuffers(n, bf, o); break; }
    case 2: { VkImageMemoryBarrier2 m; memset(&m, 0, sizeof m); m.image = (VkImage)(uint64_t)rnd(&s_w); m.subresourceRange.layerCount = rnd(&s_w);
        vkrCmdImageBarrier(&m); break; }
    case 3: { VkRenderingInfo r; VkRenderingAttachmentInfo x, z; memset(&r, 0, sizeof r); memset(&x, 0, sizeof x); z = x;
        x.imageView = (VkImageView)(uint64_t)rnd(&s_w); r.pColorAttachments = &x;
        if (rnd(&s_w) & 1) { z.imageView = (VkImageView)(uint64_t)rnd(&s_w); r.pDepthAttachment = r.pStencilAttachment = &z; }
        vkrCmdBeginRendering(&r); break; }
    case 4: case 5: case 6: case 7: vkrCmdSetDepthTestEnable(rnd(&s_w)); break;
    default: a = rnd(&s_w); b = rnd(&s_w); c = rnd(&s_w); vkrCmdDrawIndexed(a, b, (int32_t)c);
    }
}

int main(int argc, char **argv)
{
    const unsigned long total = argc > 1 ? strtoul(argv[1], NULL, 0) : 3000000;
    uint64_t pick = 99;
    unsigned long i, told = 0, drains = 0;
    uint64_t t;
    char st[128];
    s_slow = argc > 2;                /* a reader slower than the writer: the ring fills */
    vkCmdDrawIndexed = draw; vkCmdBindDescriptorSets = sets; vkCmdBindVertexBuffers = verts; vkCmdSetDepthTestEnable = ztest;
    vkCmdPipelineBarrier2 = barrier; vkCmdBeginRendering = pass; vkResetCommandPool = reset; vkBeginCommandBuffer = begin;
    vkEndCommandBuffer = end; vkQueueSubmit2 = submit; vkQueuePresentKHR = shown;
    for (i = 0; i < 1000; i++) command();      /* some before the thread is there */
    vkr_thread_start();
    t = SDL_GetPerformanceCounter();
    for (; i < total; i++) {
        const uint32_t k = rnd(&pick);
        command();
        if (!(k % 5000)) {
            vkd_open();
            vkr_submit((VkSemaphore)1, s_next++, 0, 0);
            s_open = 0;
            if (!(k % 3)) {
                const uint32_t im = rnd(&pick) & 3;
                vkr_present((VkSwapchainKHR)1, im, 0);
                told++;
                if (vkr_presented() != (im & 1 ? VK_SUBOPTIMAL_KHR : VK_SUCCESS)) { s_bad++; printf("another frame's result\n"); }
            }
        }
        if (!(k % 70001)) { vkr_drain(); drains++; if (s_seen != i + 1) { s_bad++; printf("drained at %lu, %lu written\n", s_seen, i + 1); } }
        if (!(k % 40009)) SDL_Delay(1);        /* the reader runs dry and sleeps */
    }
    t = SDL_GetPerformanceCounter() - t;
    vkr_drain();
    if (s_seen != total || s_presents != told) s_bad++;
    vkr_stats(st, sizeof st);
    printf("%lu commands, %lu batches, %lu frames, %lu drains: %lu wrong; %.0f ns each; %s\n", s_seen, s_batches, s_presents, drains, s_bad,
           (double)t * 1e9 / (double)SDL_GetPerformanceFrequency() / (double)total, st);
    return s_bad != 0;
}
