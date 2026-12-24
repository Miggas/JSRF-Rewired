/* backend_vk.c: the Vulkan backend (backend.h, rbvk_ops), written for that interface: targets and
 * passes, copies and readbacks, buffers and fences. The device, memory and commands are
 * vk_device.c's, the window vk_window.c's.
 *
 * So far (step 6.6, 1 and 2): what the game clears and what the CPU writes into its targets is
 * shown. Shaders, drawing, textures, MSAA, anti-aliasing and our menus come in the next steps: their
 * calls are at the end, answered so that the renderer goes on. */
#define RB_BACKEND_PREFIX(n) rbvk_##n
#include "backend_names.h"
#include "backend.h"
#include "backend_ops.h"
#include "vk.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ── targets and depth buffers ─────────────────────────────────────────── */
/* Handles carry a count, so one given back is never taken for what is made in its place. A target
 * without alpha has it all the same, kept at 1. */
#define TARGETS 64
#define DEPTHS 32
typedef struct { RbTargetDesc d; uint32_t handle; VkImg i; } Target;
typedef struct { RbDepthDesc d; uint32_t handle; VkImg i; } Depth;
static Target s_tg[TARGETS];
static Depth s_dp[DEPTHS];
static uint32_t s_made;

static Target *target_of(uint32_t h) { Target *x = &s_tg[(h & 0xFF) % TARGETS]; return h && x->handle == h ? x : NULL; }
static Depth *depth_of(uint32_t h) { Depth *x = &s_dp[(h & 0xFF) % DEPTHS]; return h && x->handle == h ? x : NULL; }
static uint32_t new_handle(uint32_t i) { return (++s_made & 0xFFFFFFu) << 8 | i; }

static void use_copy_src(VkImg *i)
{
    vkd_use(i, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
}
static void use_copy_dst(VkImg *i)
{
    vkd_use(i, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
}

uint32_t rb_target_make(const RbTargetDesc *d)
{
    const VkClearColorValue black = { { 0.0f, 0.0f, 0.0f, 1.0f } };
    const VkImageSubresourceRange all = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    Target *x;
    uint32_t i;
    for (i = 0; i < TARGETS && s_tg[i].handle; i++) {}
    if (i == TARGETS)
        return 0;
    x = &s_tg[i];
    if (!vkd_img(&x->i, VK_FORMAT_B8G8R8A8_UNORM, d->w, d->h, 1, 0,
                 VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT
                 | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT))
        return 0;
    x->d = *d;
    vk_pass_end();
    use_copy_dst(&x->i);
    vkCmdClearColorImage(vkd_cmd(), x->i.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &all);
    return x->handle = new_handle(i);
}

void rb_target_free(uint32_t target)
{
    Target *x = target_of(target);
    if (!x)
        return;
    vk_pass_end();
    vkd_img_free(&x->i);
    x->handle = 0;
}

uint32_t rb_depth_make(const RbDepthDesc *d)
{
    const VkImageSubresourceRange all = { VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT, 0, 1, 0, 1 };
    VkClearDepthStencilValue v;
    Depth *z;
    uint32_t i;
    for (i = 0; i < DEPTHS && s_dp[i].handle; i++) {}
    if (i == DEPTHS)
        return 0;
    z = &s_dp[i];
    if (!vkd_img(&z->i, d->float32 ? VK_FORMAT_D32_SFLOAT_S8_UINT : g_vk.d24s8, d->w, d->h, 1, 0,
                 VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT))
        return 0;
    z->d = *d;
    v.depth = d->clear;
    v.stencil = 0;
    vk_pass_end();
    use_copy_dst(&z->i);
    vkCmdClearDepthStencilImage(vkd_cmd(), z->i.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &v, 1, &all);
    return z->handle = new_handle(i);
}

void rb_depth_free(uint32_t depth)
{
    Depth *z = depth_of(depth);
    if (!z)
        return;
    vk_pass_end();
    vkd_img_free(&z->i);
    z->handle = 0;
}

/* ── passes ────────────────────────────────────────────────────────────────
 * rb_pass only names the images: rendering begins with the first draw or clear that needs it, and
 * ends when something else is to be recorded (vk_pass_end); it begins again, keeping what is there,
 * with the next one. A clear of everything before rendering began waits to be its start. */
static struct {
    uint32_t target, depth;
    int      open;
    int      color, z, stencil;            /* waiting clears */
    float    rgba[4], zval;
    uint32_t sval;
} s_pass;

static int pass_open(void)
{
    Target *x = target_of(s_pass.target);
    Depth *z = depth_of(s_pass.depth);
    VkRenderingAttachmentInfo c = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO }, d = c, st = c;
    VkRenderingInfo ri = { VK_STRUCTURE_TYPE_RENDERING_INFO };
    if (s_pass.open)
        return 1;
    if (!x)
        return 0;
    vkd_use(&x->i, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    ri.renderArea.extent.width = x->d.w;
    ri.renderArea.extent.height = x->d.h;
    c.imageView = x->i.view;
    c.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    c.loadOp = s_pass.color ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
    c.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    memcpy(c.clearValue.color.float32, s_pass.rgba, sizeof s_pass.rgba);
    if (z) {
        vkd_use(&z->i, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
        if (z->d.w < ri.renderArea.extent.width) ri.renderArea.extent.width = z->d.w;
        if (z->d.h < ri.renderArea.extent.height) ri.renderArea.extent.height = z->d.h;
        d.imageView = st.imageView = z->i.view;
        d.imageLayout = st.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        d.storeOp = st.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        d.loadOp = s_pass.z ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
        st.loadOp = s_pass.stencil ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
        d.clearValue.depthStencil.depth = s_pass.zval;
        st.clearValue.depthStencil.stencil = s_pass.sval;
        ri.pDepthAttachment = &d;
        ri.pStencilAttachment = &st;
    }
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &c;
    vkCmdBeginRendering(vkd_cmd(), &ri);
    s_pass.open = 1;
    s_pass.color = s_pass.z = s_pass.stencil = 0;
    return 1;
}

void vk_pass_end(void)
{
    if (!s_pass.open && (s_pass.color || s_pass.z || s_pass.stencil))
        pass_open();                       /* for its clears alone */
    if (s_pass.open)
        vkCmdEndRendering(vkd_cmd());
    s_pass.open = s_pass.color = s_pass.z = s_pass.stencil = 0;
}

void rb_pass(uint32_t target, uint32_t depth)
{
    if (s_pass.target == target && s_pass.depth == depth)
        return;
    vk_pass_end();
    s_pass.target = target;
    s_pass.depth = depth;
}

void rb_clear(const int r[4], const RbClear *c)
{
    const Target *x = target_of(s_pass.target);
    const Depth *z = depth_of(s_pass.depth);
    const int zs = z && (c->depth || c->stencil);
    int x0 = r[0], y0 = r[1], x1 = r[0] + r[2], y1 = r[1] + r[3], w, h;
    float rgba[4];
    if (!x || !(c->color || zs))
        return;
    w = (int)x->d.w; h = (int)x->d.h;
    if (z && (int)z->d.w < w) w = (int)z->d.w;
    if (z && (int)z->d.h < h) h = (int)z->d.h;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > w) x1 = w;
    if (y1 > h) y1 = h;
    if (x1 <= x0 || y1 <= y0)
        return;
    memcpy(rgba, c->rgba, sizeof rgba);
    if (!x->d.alpha)
        rgba[3] = 1.0f;                    /* (the renderer clears alpha wherever there is one) */
    if (!s_pass.open && !x0 && !y0 && x1 == (int)x->d.w && y1 == (int)x->d.h) {
        if (c->color) { s_pass.color = 1; memcpy(s_pass.rgba, rgba, sizeof rgba); }
        if (zs && c->depth) { s_pass.z = 1; s_pass.zval = (float)c->z; }
        if (zs && c->stencil) { s_pass.stencil = 1; s_pass.sval = c->sval; }
        return;
    }
    if (pass_open()) {
        VkClearAttachment a[2];
        VkClearRect cr;
        uint32_t n = 0;
        memset(a, 0, sizeof a);
        if (c->color) {
            a[n].aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            memcpy(a[n++].clearValue.color.float32, rgba, sizeof rgba);
        }
        if (zs) {
            a[n].aspectMask = (c->depth ? VK_IMAGE_ASPECT_DEPTH_BIT : 0) | (c->stencil ? VK_IMAGE_ASPECT_STENCIL_BIT : 0);
            a[n].clearValue.depthStencil.depth = (float)c->z;
            a[n++].clearValue.depthStencil.stencil = c->sval;
        }
        cr.rect.offset.x = x0; cr.rect.offset.y = y0;
        cr.rect.extent.width = (uint32_t)(x1 - x0); cr.rect.extent.height = (uint32_t)(y1 - y0);
        cr.baseArrayLayer = 0; cr.layerCount = 1;
        vkCmdClearAttachments(vkd_cmd(), n, a, 1, &cr);
    }
}

void rb_scissor(int x, int y, int w, int h) { (void)x; (void)y; (void)w; (void)h; }       /* step 4: the draws' */

/* ── targets written and read ──────────────────────────────────────────── */

static VkImg s_up, s_down;                 /* pictures on their way in and out at another size */

static int scratch(VkImg *i, uint32_t w, uint32_t h)
{
    if (i->img && i->w == w && i->h == h)
        return 1;
    vkd_img_free(i);
    return vkd_img(i, VK_FORMAT_B8G8R8A8_UNORM, w, h, 1, 0, VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
}

static void scale(VkImg *from, VkImg *to)
{
    VkImageBlit b;
    memset(&b, 0, sizeof b);
    use_copy_src(from);
    use_copy_dst(to);
    b.srcSubresource.aspectMask = b.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    b.srcSubresource.layerCount = b.dstSubresource.layerCount = 1;
    b.srcOffsets[1].x = (int32_t)from->w; b.srcOffsets[1].y = (int32_t)from->h; b.srcOffsets[1].z = 1;
    b.dstOffsets[1].x = (int32_t)to->w; b.dstOffsets[1].y = (int32_t)to->h; b.dstOffsets[1].z = 1;
    vkCmdBlitImage(vkd_cmd(), from->img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, to->img,
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &b, VK_FILTER_LINEAR);
}

static void copy_region(VkBufferImageCopy *c, VkDeviceSize off, uint32_t w, uint32_t h)
{
    memset(c, 0, sizeof *c);
    c->bufferOffset = off;
    c->imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    c->imageSubresource.layerCount = 1;
    c->imageExtent.width = w; c->imageExtent.height = h; c->imageExtent.depth = 1;
}

void rb_target_write(uint32_t target, int w, int h, const uint32_t *px)
{
    Target *x = target_of(target);
    const size_t n = (size_t)w * (size_t)h;
    VkBufferImageCopy c;
    VkBuffer buf;
    VkDeviceSize off;
    uint32_t *at;
    VkImg *to;
    if (!x || w <= 0 || h <= 0)
        return;
    vk_pass_end();
    if (!(at = (uint32_t *)vkd_staging(n * 4, &buf, &off)))
        return;
    memcpy(at, px, n * 4);
    if (!x->d.alpha) {
        size_t i;
        for (i = 0; i < n; i++) at[i] = px[i] | 0xFF000000u;
    }
    to = &x->i;
    if ((uint32_t)w != x->d.w || (uint32_t)h != x->d.h) {
        if (!scratch(&s_up, (uint32_t)w, (uint32_t)h))
            return;
        to = &s_up;
    }
    use_copy_dst(to);
    copy_region(&c, off, (uint32_t)w, (uint32_t)h);
    vkCmdCopyBufferToImage(vkd_cmd(), buf, to->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
    if (to == &s_up)
        scale(&s_up, &x->i);
}

typedef struct { VkBuf b; uint64_t mark; size_t bytes; } ReadBack;
static ReadBack s_rd_now, s_rd_later;

static int read_into(ReadBack *r, uint32_t target, int w, int h)
{
    Target *x = target_of(target);
    VkMemoryBarrier2 m = { VK_STRUCTURE_TYPE_MEMORY_BARRIER_2 };
    VkDependencyInfo d = { VK_STRUCTURE_TYPE_DEPENDENCY_INFO };
    VkBufferImageCopy c;
    VkImg *from;
    r->bytes = 0;
    if (!x || w <= 0 || h <= 0)
        return 0;
    if (r->b.size < (VkDeviceSize)w * (VkDeviceSize)h * 4) {
        vkd_buf_free(&r->b);
        if (!vkd_buf(&r->b, (VkDeviceSize)w * (VkDeviceSize)h * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, VKD_READBACK))
            return 0;
    }
    vk_pass_end();
    from = &x->i;
    if ((uint32_t)w != x->d.w || (uint32_t)h != x->d.h) {
        if (!scratch(&s_down, (uint32_t)w, (uint32_t)h))
            return 0;
        scale(from, &s_down);
        from = &s_down;
    }
    use_copy_src(from);
    copy_region(&c, 0, (uint32_t)w, (uint32_t)h);
    m.srcStageMask = m.dstStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;      /* after the buffer's last use... */
    m.srcAccessMask = m.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    d.memoryBarrierCount = 1;
    d.pMemoryBarriers = &m;
    vkCmdPipelineBarrier2(vkd_cmd(), &d);
    vkCmdCopyImageToBuffer(vkd_cmd(), from->img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, r->b.buf, 1, &c);
    m.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT;                           /* ...and before the CPU reads it */
    m.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
    vkCmdPipelineBarrier2(vkd_cmd(), &d);
    r->mark = vkd_mark();
    r->bytes = (size_t)w * (size_t)h * 4;
    return 1;
}

void rb_target_read(uint32_t target, int w, int h, uint32_t *px)
{
    if (!read_into(&s_rd_now, target, w, h))
        return;
    vkd_wait(s_rd_now.mark, ~0ull);
    memcpy(px, s_rd_now.b.m.map, s_rd_now.bytes);
}

void rb_read_start(uint32_t target, int w, int h) { read_into(&s_rd_later, target, w, h); }
const uint32_t *rb_read_map(void)
{
    if (!s_rd_later.bytes)
        return NULL;
    vkd_wait(s_rd_later.mark, ~0ull);
    return (const uint32_t *)s_rd_later.b.m.map;
}
void rb_read_done(void) { s_rd_later.bytes = 0; }

/* ── the window ────────────────────────────────────────────────────────── */
int rb_window_present(uint32_t target, double rowk)
{
    Target *x = target_of(target);
    (void)rowk;                            /* step 5, with the bars' colour */
    return x ? vkw_present(&x->i) : 0;
}

/* ── buffers and fences ────────────────────────────────────────────────── */
#define BUFS 16
static VkBuf s_bf[BUFS];                   /* handle: index + 1 */
static uint32_t s_bfs;

void *rb_buf_make(int kind, size_t size, uint32_t *buf)
{
    static const VkBufferUsageFlags use[] = { VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                                              VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT };
    *buf = 0;
    if (s_bfs == BUFS || !vkd_buf(&s_bf[s_bfs], size, use[kind], VKD_DEVICE_UPLOAD))
        return NULL;
    *buf = ++s_bfs;
    return s_bf[s_bfs - 1].m.map;
}
void rb_buf_written(uint32_t buf, intptr_t off, intptr_t size) { (void)buf; (void)off; (void)size; }   /* shared */

/* a fence is the number of the batch it is in */
void *rb_fence(void) { return (void *)(uintptr_t)vkd_mark(); }
int rb_fence_wait(void *f, uint64_t ns) { return vkd_wait((uint64_t)(uintptr_t)f, ns); }
void rb_fence_free(void *f) { (void)f; }
void rb_wait_idle(void) { vkd_wait(vkd_mark(), ~0ull); }

/* ── start-up, frames, counters ────────────────────────────────────────── */
static RbCaps s_caps;
static char s_version[32];

int rb_init(void)
{
    const uint32_t v = VK_API_VERSION_1_3;
    if (!vkd_init())
        return 0;
    snprintf(s_version, sizeof s_version, "Vulkan %u.%u", VK_API_VERSION_MAJOR(v), VK_API_VERSION_MINOR(v));
    s_caps.version = s_version;
    s_caps.renderer = g_vk.props.deviceName;
    s_caps.vendor = g_vk.props.vendorID == 0x1002 ? "AMD" : g_vk.props.vendorID == 0x10DE ? "NVIDIA"
                    : g_vk.props.vendorID == 0x8086 ? "Intel" : "other";
    s_caps.max_target = (int)g_vk.props.limits.maxFramebufferWidth;
    if (g_vk.props.limits.maxFramebufferHeight < (uint32_t)s_caps.max_target)
        s_caps.max_target = (int)g_vk.props.limits.maxFramebufferHeight;
    s_caps.max_samples = 1;                /* step 5 */
    s_caps.shared_buffers = 1;
    s_caps.dxt = g_vk.has.textureCompressionBC ? 1 : 0;
    s_caps.aniso = g_vk.has.samplerAnisotropy ? (int)g_vk.props.limits.maxSamplerAnisotropy : 0;
    s_caps.fp64 = g_vk.has.shaderFloat64 ? 1 : 0;
    s_caps.cbuf_align = (int)g_vk.props.limits.minUniformBufferOffsetAlignment;
    if (s_caps.cbuf_align < 16) s_caps.cbuf_align = 16;
    return 1;
}
const RbCaps *rb_caps(void) { return &s_caps; }
void rb_init_state(int clip_planes) { (void)clip_planes; }
void rb_thread_start(void) {}              /* step 6 */
int rb_threaded(void) { return 0; }
void rb_pump(void) {}

/* a frame: what is left of it submitted, and no more than the one before it still on the GPU */
void rb_frame_end(void)
{
    static uint64_t last;
    vkd_submit(VK_NULL_HANDLE, VK_NULL_HANDLE);
    vkd_wait(last, ~0ull);
    last = vkd_mark();
}
void rb_gpu_frame_mark(void) {}
int rb_call_stats(char *buf, size_t n, uint64_t draws)
{
    size_t k = (size_t)snprintf(buf, n, "Vulkan: ");
    (void)draws;
    if (k < n) vkd_stats(buf + k, n - k);
    return 1;
}
int rb_gpu_frame_stats(char *buf, size_t n) { if (n) buf[0] = 0; return 0; }
void rb_window_stats(uint64_t *frames, double *behind_avg, uint64_t *behind_max, uint64_t *behind2,
                     double *iv_max_ms, uint64_t *iv20, uint64_t *iv34)
{
    *frames = *behind_max = *behind2 = *iv20 = *iv34 = 0;
    *behind_avg = *iv_max_ms = 0.0;
}

/* ── still to come ─────────────────────────────────────────────────────────
 * Step 3, shaders; step 4, drawing and textures; step 5, the copies, effects and our menus. Handles
 * are numbers that stand for nothing yet. */
static uint32_t s_number;

void rb_shader_options(const char *(*defs)(void), int (*salt)(const char **out, int max)) { (void)defs; (void)salt; }
uint32_t rb_program_build(const char *vsrc, const char *fsrc) { (void)vsrc; (void)fsrc; return ++s_number; }
uint32_t rb_program_build_async(const char *vsrc, const char *fsrc, uint32_t like) { (void)vsrc; (void)fsrc; (void)like; return 0; }
int  rb_program_ready(uint32_t *id) { (void)id; return 1; }
void rb_pipes_ahead(unsigned *made, unsigned *total) { *made = *total = 0; }
void rb_program_stats(unsigned *hits, unsigned *misses, uint64_t *ticks) { *hits = *misses = 0; *ticks = 0; }
void rb_program_load_ticks(uint64_t *ticks) { *ticks = 0; }
void rb_program_delete(uint32_t p) { (void)p; }
void rb_program_slots(uint32_t prog) { (void)prog; }
int  rb_shader_cache_on(void) { return 0; }
void rb_shader_cache_path(char *b, size_t n, const char *vsrc, const char *fsrc) { (void)vsrc; (void)fsrc; if (n) b[0] = 0; }

uint32_t rb_layout(const RbLayoutDesc *d) { (void)d; return 1; }
uint32_t rb_pipeline(const RbPipeDesc *d) { (void)d; return 1; }
void rb_bind_vertex(uint32_t layout, uint32_t vbuf, const intptr_t *offset, uint32_t ibuf, const float (*cval)[4])
{ (void)layout; (void)vbuf; (void)offset; (void)ibuf; (void)cval; }
void rb_bind_pipeline(uint32_t pipe, const RbDynamic *dyn) { (void)pipe; (void)dyn; }
void rb_cbuf_bind(int slot, uint32_t buf, intptr_t off, intptr_t size) { (void)slot; (void)buf; (void)off; (void)size; }
void rb_draw(uint32_t count, uint32_t first, int32_t base) { (void)count; (void)first; (void)base; }
void rb_query_new(int n, uint32_t *ids) { while (n-- > 0) *ids++ = ++s_number; }
void rb_query_begin(uint32_t id) { (void)id; }
void rb_query_end(void) {}
void rb_query_result(uint32_t id, uint32_t *v) { (void)id; *v = 0; }

uint32_t rb_tex_make(const RbTexDesc *d) { (void)d; return ++s_number; }
void rb_tex_free(uint32_t tex) { (void)tex; }
int  rb_tex_write(uint32_t tex, int face, int level, uint32_t size, const void *data)
{ (void)tex; (void)face; (void)level; (void)size; (void)data; return 1; }
void rb_tex_mips(uint32_t tex) { (void)tex; }
void rb_tex_from_target(uint32_t tex, uint32_t target, int w, int h) { (void)tex; (void)target; (void)w; (void)h; }
uint32_t rb_sampler(const RbSamplerDesc *d) { (void)d; return 1; }
void rb_tex_bind(int slot, uint32_t tex, uint32_t sampler) { (void)slot; (void)tex; (void)sampler; }

void rb_target_boost(uint32_t target, float strength, float t, float cx, float cy)
{ (void)target; (void)strength; (void)t; (void)cx; (void)cy; }
void rb_set_overlay(void (*fn)(int cw, int ch, int flip)) { (void)fn; }
int  rb_overlay_init(const unsigned char *atlas, int w, int h) { (void)atlas; (void)w; (void)h; return 0; }
void rb_overlay_draw(const RbOvVert *v, int n, int cw, int ch, int flip, int font)
{ (void)v; (void)n; (void)cw; (void)ch; (void)flip; (void)font; }

const RbOps rbvk_ops = RB_OPS_TABLE("VK");
