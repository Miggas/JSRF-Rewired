/* vk_device.c: the Vulkan backend's device, memory, images and command batches (vk.h). */
#include "vk.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if !defined(_WIN32)
#include <SDL.h>
#include <SDL_vulkan.h>
#endif

VkCore g_vk;

int vkd_ok(VkResult r, const char *what)
{
    static int said;
    if (r >= 0)
        return 1;
    if (r == VK_ERROR_DEVICE_LOST)
        g_vk.lost = 1;
    if (said++ < 20)
        VK_LOG("%s: error %d%s\n", what, (int)r, r == VK_ERROR_DEVICE_LOST ? " (the GPU was reset or removed)" : "");
    return 0;
}

/* ── start-up ──────────────────────────────────────────────────────────── */

static VKAPI_ATTR VkBool32 VKAPI_CALL debug_said(VkDebugUtilsMessageSeverityFlagBitsEXT sev,
        VkDebugUtilsMessageTypeFlagsEXT type, const VkDebugUtilsMessengerCallbackDataEXT *d, void *u)
{
    static int n;
    (void)type; (void)u;
    if (n++ < 200)
        VK_LOG("%s: %s\n", sev >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT ? "VALIDATION ERROR"
               : "validation warning", d->pMessage);
    return VK_FALSE;
}

static int has_layer(const char *name)
{
    VkLayerProperties *l;
    uint32_t n = 0, i;
    int r = 0;
    vkEnumerateInstanceLayerProperties(&n, NULL);
    l = (VkLayerProperties *)calloc(n ? n : 1, sizeof *l);
    if (l && vkEnumerateInstanceLayerProperties(&n, l) >= 0)
        for (i = 0; i < n; i++)
            r |= !strcmp(l[i].layerName, name);
    free(l);
    return r;
}

static int make_instance(void)
{
    VkApplicationInfo app = { VK_STRUCTURE_TYPE_APPLICATION_INFO };
    VkInstanceCreateInfo ci = { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO };
    VkDebugUtilsMessengerCreateInfoEXT dbg = { VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT };
    const char *ext[16], *layer = "VK_LAYER_KHRONOS_validation", *e = getenv("RECOMP_VK_DEBUG");
    uint32_t n = 0;
    int debug = e && e[0] == '1';
    app.pApplicationName = "JSRF Rewired";
    app.apiVersion = VK_API_VERSION_1_3;
#if defined(_WIN32)
    ext[n++] = VK_KHR_SURFACE_EXTENSION_NAME;
    ext[n++] = VK_KHR_WIN32_SURFACE_EXTENSION_NAME;
#else
    {
        unsigned k = 15;
        SDL_Window *w = (SDL_Window *)vkw_instance_window();
        if (!w || !SDL_Vulkan_GetInstanceExtensions(w, &k, ext)) {
            VK_LOG("no window for Vulkan: %s\n", SDL_GetError());
            return 0;
        }
        n = k;
    }
#endif
    if (debug && !has_layer(layer)) {
        VK_LOG("RECOMP_VK_DEBUG: the validation layer is not installed\n");
        debug = 0;
    }
    if (debug) {
        ext[n++] = VK_EXT_DEBUG_UTILS_EXTENSION_NAME;
        ci.enabledLayerCount = 1;
        ci.ppEnabledLayerNames = &layer;
    }
    ci.pApplicationInfo = &app;
    ci.enabledExtensionCount = n;
    ci.ppEnabledExtensionNames = ext;
    if (!vkd_ok(vkCreateInstance(&ci, NULL, &g_vk.inst), "vkCreateInstance"))
        return 0;
    volkLoadInstance(g_vk.inst);
    if (debug) {
        VkDebugUtilsMessengerEXT m;
        dbg.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT
                              | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
        dbg.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT;
        dbg.pfnUserCallback = debug_said;
        vkCreateDebugUtilsMessengerEXT(g_vk.inst, &dbg, NULL, &m);
        VK_LOG("validation on (RECOMP_VK_DEBUG)\n");
    }
    return 1;
}

static int has_ext(VkPhysicalDevice pd, const char *name)
{
    VkExtensionProperties *x;
    uint32_t n = 0, i;
    int r = 0;
    vkEnumerateDeviceExtensionProperties(pd, NULL, &n, NULL);
    x = (VkExtensionProperties *)calloc(n ? n : 1, sizeof *x);
    if (x && vkEnumerateDeviceExtensionProperties(pd, NULL, &n, x) >= 0)
        for (i = 0; i < n; i++)
            r |= !strcmp(x[i].extensionName, name);
    free(x);
    return r;
}

/* the queue family that draws (and, on Windows, shows on the desktop); -1 none */
static int queue_family(VkPhysicalDevice pd)
{
    VkQueueFamilyProperties q[16];
    uint32_t n = 16, i;
    vkGetPhysicalDeviceQueueFamilyProperties(pd, &n, q);
    for (i = 0; i < n; i++) {
        if (!(q[i].queueFlags & VK_QUEUE_GRAPHICS_BIT))
            continue;
#if defined(_WIN32)
        if (!vkGetPhysicalDeviceWin32PresentationSupportKHR(pd, i))
            continue;
#endif
        return (int)i;
    }
    return -1;
}

/* what of the renderer's needs pd lacks, or NULL */
static const char *lacks(VkPhysicalDevice pd)
{
    VkPhysicalDeviceProperties p;
    VkPhysicalDeviceVulkan13Features f13 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES };
    VkPhysicalDeviceVulkan12Features f12 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES };
    VkPhysicalDeviceFeatures2 f = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2 };
    vkGetPhysicalDeviceProperties(pd, &p);
    if (p.apiVersion < VK_API_VERSION_1_3)
        return "Vulkan 1.3";
    f.pNext = &f12; f12.pNext = &f13;
    vkGetPhysicalDeviceFeatures2(pd, &f);
    if (!f13.dynamicRendering) return "dynamic rendering";
    if (!f13.synchronization2) return "synchronization2";
    if (!f12.timelineSemaphore) return "timeline semaphores";
    if (!f12.hostQueryReset) return "host query reset";
    if (!f.features.depthClamp) return "depth clamping";
    if (!f.features.shaderClipDistance) return "clip distances";
    if (!has_ext(pd, VK_KHR_SWAPCHAIN_EXTENSION_NAME)) return "a swapchain";
    if (queue_family(pd) < 0) return "a queue that draws to the window";
    return NULL;
}

static int pick_device(void)
{
    VkPhysicalDevice pd[16];
    uint32_t n = 16, i;
    int best = -1, score = -1;
    const char *want = getenv("RECOMP_VK_DEVICE");
    if (vkEnumeratePhysicalDevices(g_vk.inst, &n, pd) < 0 || !n) {
        VK_LOG("no Vulkan device\n");
        return 0;
    }
    for (i = 0; i < n; i++) {
        VkPhysicalDeviceProperties p;
        const char *no = lacks(pd[i]);
        int s;
        vkGetPhysicalDeviceProperties(pd[i], &p);
        VK_LOG("device %u: %s, Vulkan %u.%u.%u%s%s\n", i, p.deviceName, VK_API_VERSION_MAJOR(p.apiVersion),
               VK_API_VERSION_MINOR(p.apiVersion), VK_API_VERSION_PATCH(p.apiVersion), no ? " -- lacks " : "", no ? no : "");
        if (no)
            continue;
        s = p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 3
          : p.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 2
          : p.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU ? 0 : 1;
        if (want && atoi(want) == (int)i)
            s = 100;
        if (s > score) { score = s; best = (int)i; }
    }
    if (best < 0)
        return 0;
    g_vk.pd = pd[best];
    vkGetPhysicalDeviceProperties(g_vk.pd, &g_vk.props);
    vkGetPhysicalDeviceFeatures(g_vk.pd, &g_vk.has);
    g_vk.qfam = (uint32_t)queue_family(g_vk.pd);
    return 1;
}

static int make_device(void)
{
    VkPhysicalDeviceVulkan13Features f13 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES };
    VkPhysicalDeviceVulkan12Features f12 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES };
    VkPhysicalDeviceFeatures2 f = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2 };
    VkPhysicalDeviceFeatures2 q2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2 };
    VkDeviceQueueCreateInfo q = { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO };
    VkDeviceCreateInfo ci = { VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO };
    VkPhysicalDeviceProvokingVertexFeaturesEXT pv = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROVOKING_VERTEX_FEATURES_EXT };
    VkPhysicalDeviceNonSeamlessCubeMapFeaturesEXT ns = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_NON_SEAMLESS_CUBE_MAP_FEATURES_EXT };
    const char *ext[3] = { VK_KHR_SWAPCHAIN_EXTENSION_NAME };
    uint32_t n = 1;
    const float one = 1.0f;
    VkFormatProperties fp;
    f13.dynamicRendering = f13.synchronization2 = VK_TRUE;
    f12.timelineSemaphore = f12.hostQueryReset = VK_TRUE;
    f12.pNext = &f13; f.pNext = &f12;
    f.features.depthClamp = f.features.shaderClipDistance = VK_TRUE;
    f.features.samplerAnisotropy = g_vk.has.samplerAnisotropy;
    f.features.textureCompressionBC = g_vk.has.textureCompressionBC;
    f.features.shaderFloat64 = g_vk.has.shaderFloat64;
    f.features.occlusionQueryPrecise = g_vk.has.occlusionQueryPrecise;
    q.queueFamilyIndex = g_vk.qfam;
    q.queueCount = 1;
    q.pQueuePriorities = &one;
    ci.pNext = &f;
    ci.queueCreateInfoCount = 1;
    ci.pQueueCreateInfos = &q;
    /* what draws the same picture as OpenGL where the GPU has it */
    if (has_ext(g_vk.pd, VK_EXT_PROVOKING_VERTEX_EXTENSION_NAME)) { q2.pNext = &pv; }
    if (has_ext(g_vk.pd, VK_EXT_NON_SEAMLESS_CUBE_MAP_EXTENSION_NAME)) { ns.pNext = q2.pNext; q2.pNext = &ns; }
    vkGetPhysicalDeviceFeatures2(g_vk.pd, &q2);
    ns.pNext = pv.pNext = NULL;
    pv.transformFeedbackPreservesProvokingVertex = VK_FALSE;
    if (pv.provokingVertexLast) { g_vk.last_vertex = 1; ext[n++] = VK_EXT_PROVOKING_VERTEX_EXTENSION_NAME; f13.pNext = &pv; }
    if (ns.nonSeamlessCubeMap) { g_vk.cube_edges = 1; ext[n++] = VK_EXT_NON_SEAMLESS_CUBE_MAP_EXTENSION_NAME; ns.pNext = f13.pNext; f13.pNext = &ns; }
    if (n < 3) VK_LOG("not here: %s%s\n", g_vk.last_vertex ? "" : "the last vertex's flat values ", g_vk.cube_edges ? "" : "cube faces filtered apart");
    /* (not used: whether fewer pipelines would do, with the vertices' layout and the blending set per draw) */
    VK_LOG("could be set per draw here: vertex layouts %s, blending %s\n", has_ext(g_vk.pd, "VK_EXT_vertex_input_dynamic_state") ? "yes" : "no",
           has_ext(g_vk.pd, "VK_EXT_extended_dynamic_state3") ? "yes" : "no");
    ci.enabledExtensionCount = n;
    ci.ppEnabledExtensionNames = ext;
    if (!vkd_ok(vkCreateDevice(g_vk.pd, &ci, NULL, &g_vk.dev), "vkCreateDevice"))
        return 0;
    volkLoadDevice(g_vk.dev);
    vkGetDeviceQueue(g_vk.dev, g_vk.qfam, 0, &g_vk.q);
    vkGetPhysicalDeviceFormatProperties(g_vk.pd, VK_FORMAT_D24_UNORM_S8_UINT, &fp);
    g_vk.d24s8 = fp.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT
                 ? VK_FORMAT_D24_UNORM_S8_UINT : VK_FORMAT_D32_SFLOAT_S8_UINT;
    return 1;
}

/* ── memory ────────────────────────────────────────────────────────────────
 * Images share blocks of 64 MB (a driver may allow no more than 4096 allocations), each block a
 * list of its free stretches in order; one over 16 MB, and each buffer, has memory of its own. */
#define BLOCK_BYTES (64ull << 20)
#define BLOCK_OWN   (16ull << 20)
#define BLOCKS 64
#define STRETCHES 1024
typedef struct {
    VkDeviceMemory mem;
    uint32_t type, nfree;
    struct { VkDeviceSize off, size; } f[STRETCHES];
} Block;
static Block *s_block[BLOCKS];
static VkPhysicalDeviceMemoryProperties s_mp;
static uint64_t s_mem_used;

uint64_t vkd_mem_used(void) { return s_mem_used; }

static int mem_type(uint32_t bits, VkMemoryPropertyFlags want)
{
    uint32_t i;
    for (i = 0; i < s_mp.memoryTypeCount; i++)
        if ((bits >> i & 1) && (s_mp.memoryTypes[i].propertyFlags & want) == want)
            return (int)i;
    return -1;
}

static int mem_alloc(VkDeviceSize size, uint32_t type, VkDeviceMemory *mem)
{
    VkMemoryAllocateInfo ai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
    ai.allocationSize = size;
    ai.memoryTypeIndex = type;
    if (!vkd_ok(vkAllocateMemory(g_vk.dev, &ai, NULL, mem), "vkAllocateMemory"))
        return 0;
    s_mem_used += size;
    return 1;
}

static int block_take(Block *b, VkDeviceSize size, VkDeviceSize align, VkDeviceSize *at)
{
    uint32_t k;
    for (k = 0; k < b->nfree; k++) {
        VkDeviceSize a = (b->f[k].off + align - 1) / align * align, pre = a - b->f[k].off, post;
        if (pre + size > b->f[k].size)
            continue;
        post = b->f[k].size - pre - size;
        if (pre && post) {
            if (b->nfree == STRETCHES)
                continue;
            memmove(&b->f[k + 2], &b->f[k + 1], (b->nfree - k - 1) * sizeof b->f[0]);
            b->f[k].size = pre;
            b->f[k + 1].off = a + size; b->f[k + 1].size = post;
            b->nfree++;
        } else if (pre) {
            b->f[k].size = pre;
        } else if (post) {
            b->f[k].off = a + size; b->f[k].size = post;
        } else {
            memmove(&b->f[k], &b->f[k + 1], (b->nfree - k - 1) * sizeof b->f[0]);
            b->nfree--;
        }
        *at = a;
        return 1;
    }
    return 0;
}

static void block_give(Block *b, VkDeviceSize off, VkDeviceSize size)
{
    uint32_t k;
    int l, r;
    for (k = 0; k < b->nfree && b->f[k].off < off; k++) {}
    l = k > 0 && b->f[k - 1].off + b->f[k - 1].size == off;
    r = k < b->nfree && off + size == b->f[k].off;
    if (l && r) {
        b->f[k - 1].size += size + b->f[k].size;
        memmove(&b->f[k], &b->f[k + 1], (b->nfree - k - 1) * sizeof b->f[0]);
        b->nfree--;
    } else if (l) {
        b->f[k - 1].size += size;
    } else if (r) {
        b->f[k].off = off; b->f[k].size += size;
    } else if (b->nfree < STRETCHES) {         /* (a full list loses the stretch until its neighbours come back) */
        memmove(&b->f[k + 1], &b->f[k], (b->nfree - k) * sizeof b->f[0]);
        b->f[k].off = off; b->f[k].size = size;
        b->nfree++;
    }
}

static int mem_image(const VkMemoryRequirements *r, VkMem *m)
{
    int type = mem_type(r->memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT), i, room = -1;
    memset(m, 0, sizeof *m);
    m->size = r->size;
    m->block = -1;
    if (type < 0) type = mem_type(r->memoryTypeBits, 0);
    if (type < 0)
        return 0;
    if (r->size > BLOCK_OWN)
        return mem_alloc(r->size, (uint32_t)type, &m->mem);
    for (i = 0; i < BLOCKS; i++) {
        if (!s_block[i]) { if (room < 0) room = i; continue; }
        if (s_block[i]->type == (uint32_t)type && block_take(s_block[i], r->size, r->alignment, &m->off)) {
            m->mem = s_block[i]->mem;
            m->block = i;
            return 1;
        }
    }
    if (room >= 0) {
        Block *b = (Block *)calloc(1, sizeof *b);
        if (b && mem_alloc(BLOCK_BYTES, (uint32_t)type, &b->mem)) {
            b->type = (uint32_t)type;
            b->nfree = 1;
            b->f[0].size = BLOCK_BYTES;
            s_block[room] = b;
            block_take(b, r->size, r->alignment, &m->off);
            m->mem = b->mem;
            m->block = room;
            return 1;
        }
        free(b);
    }
    return mem_alloc(r->size, (uint32_t)type, &m->mem);
}

static void mem_free(VkMem *m)
{
    if (m->block >= 0)
        block_give(s_block[m->block], m->off, m->size);
    else if (m->mem) {
        vkFreeMemory(g_vk.dev, m->mem, NULL);
        s_mem_used -= m->size;
    }
    memset(m, 0, sizeof *m);
    m->block = -1;
}

/* ── given back once the GPU is done ───────────────────────────────────── */
typedef struct { uint64_t mark; VkImage img; VkImageView view; VkBuffer buf; VkMem m; VkPipeline pipe; VkDescriptorPool pool; } Gone;
static Gone *s_gone;
static uint32_t s_ngone, s_gone_cap;

static void gone_now(Gone *g)
{
    if (g->view) vkDestroyImageView(g_vk.dev, g->view, NULL);
    if (g->img) vkDestroyImage(g_vk.dev, g->img, NULL);
    if (g->buf) vkDestroyBuffer(g_vk.dev, g->buf, NULL);
    if (g->pipe) vkDestroyPipeline(g_vk.dev, g->pipe, NULL);
    if (g->pool) vkDestroyDescriptorPool(g_vk.dev, g->pool, NULL);
    mem_free(&g->m);
}

static void gone_later(Gone g)
{
    g.mark = vkd_mark();
    if (s_ngone == s_gone_cap) {
        uint32_t cap = s_gone_cap ? s_gone_cap * 2 : 64;
        Gone *p = (Gone *)realloc(s_gone, cap * sizeof *p);
        if (!p) {
            vkd_wait(g.mark, ~0ull);
            gone_now(&g);
            return;
        }
        s_gone = p; s_gone_cap = cap;
    }
    s_gone[s_ngone++] = g;
}

void vkd_gone_pipeline(VkPipeline p) { Gone g; memset(&g, 0, sizeof g); g.m.block = -1; g.pipe = p; gone_later(g); }
void vkd_gone_pool(VkDescriptorPool p) { Gone g; memset(&g, 0, sizeof g); g.m.block = -1; g.pool = p; gone_later(g); }

static void gone_collect(void)
{
    uint32_t i, k = 0;
    for (i = 0; i < s_ngone; i++) {
        if (vkd_wait(s_gone[i].mark, 0)) gone_now(&s_gone[i]);
        else s_gone[k++] = s_gone[i];
    }
    s_ngone = k;
}

/* ── buffers ───────────────────────────────────────────────────────────── */
int vkd_buf(VkBuf *b, VkDeviceSize size, VkBufferUsageFlags use, int kind)
{
    const VkMemoryPropertyFlags seen = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    VkBufferCreateInfo ci = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
    VkMemoryRequirements r;
    void *map = NULL;
    int type = -1;
    memset(b, 0, sizeof *b);
    b->m.block = -1;
    ci.size = size;
    ci.usage = use;
    if (!vkd_ok(vkCreateBuffer(g_vk.dev, &ci, NULL, &b->buf), "vkCreateBuffer"))
        return 0;
    vkGetBufferMemoryRequirements(g_vk.dev, b->buf, &r);
    if (kind == VKD_DEVICE_UPLOAD) type = mem_type(r.memoryTypeBits, seen | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (kind == VKD_READBACK)      type = mem_type(r.memoryTypeBits, seen | VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
    if (type < 0 || !mem_alloc(r.size, (uint32_t)type, &b->m.mem)) {
        type = mem_type(r.memoryTypeBits, seen);
        if (type < 0 || !mem_alloc(r.size, (uint32_t)type, &b->m.mem))
            goto fail;
    }
    b->m.size = r.size;
    if (!vkd_ok(vkBindBufferMemory(g_vk.dev, b->buf, b->m.mem, 0), "vkBindBufferMemory")
            || !vkd_ok(vkMapMemory(g_vk.dev, b->m.mem, 0, VK_WHOLE_SIZE, 0, &map), "vkMapMemory"))
        goto fail;
    b->m.map = (uint8_t *)map;
    b->size = size;
    return 1;
fail:
    vkDestroyBuffer(g_vk.dev, b->buf, NULL);
    mem_free(&b->m);
    memset(b, 0, sizeof *b);
    return 0;
}

void vkd_buf_free(VkBuf *b)
{
    if (b->buf) {
        Gone g;
        memset(&g, 0, sizeof g);
        g.buf = b->buf; g.m = b->m;
        gone_later(g);
    }
    memset(b, 0, sizeof *b);
}

/* ── images ────────────────────────────────────────────────────────────── */
int vkd_img(VkImg *i, VkFormat fmt, uint32_t w, uint32_t h, uint32_t levels, uint32_t samples, int kind,
            VkImageUsageFlags use)
{
    static uint32_t serial;
    const int cube = kind & VKI_CUBE;
    VkImageCreateInfo ci = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    VkImageViewCreateInfo vi = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
    VkMemoryRequirements r;
    memset(i, 0, sizeof *i);
    i->m.block = -1;
    ci.flags = cube ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : 0;
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = fmt;
    ci.extent.width = w; ci.extent.height = h; ci.extent.depth = 1;
    ci.mipLevels = levels;
    ci.arrayLayers = cube ? 6 : 1;
    ci.samples = (VkSampleCountFlagBits)samples;
    ci.usage = use;
    if (!vkd_ok(vkCreateImage(g_vk.dev, &ci, NULL, &i->img), "vkCreateImage"))
        return 0;
    vkGetImageMemoryRequirements(g_vk.dev, i->img, &r);
    if (!mem_image(&r, &i->m)
            || !vkd_ok(vkBindImageMemory(g_vk.dev, i->img, i->m.mem, i->m.off), "vkBindImageMemory"))
        goto fail;
    i->fmt = fmt;
    i->aspect = fmt == VK_FORMAT_D24_UNORM_S8_UINT || fmt == VK_FORMAT_D32_SFLOAT_S8_UINT
                ? VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
    i->w = w; i->h = h; i->levels = levels; i->layers = ci.arrayLayers; i->samples = samples;
    i->serial = ++serial;
    i->layout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (use & (VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT
               | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT)) {
        vi.image = i->img;
        vi.viewType = cube ? VK_IMAGE_VIEW_TYPE_CUBE : VK_IMAGE_VIEW_TYPE_2D;
        vi.format = fmt;
        if (kind & VKI_OPAQUE) vi.components.a = VK_COMPONENT_SWIZZLE_ONE;
        vi.subresourceRange.aspectMask = i->aspect;
        vi.subresourceRange.levelCount = levels;
        vi.subresourceRange.layerCount = ci.arrayLayers;
        if (!vkd_ok(vkCreateImageView(g_vk.dev, &vi, NULL, &i->view), "vkCreateImageView"))
            goto fail;
    }
    return 1;
fail:
    vkDestroyImage(g_vk.dev, i->img, NULL);
    mem_free(&i->m);
    memset(i, 0, sizeof *i);
    return 0;
}

void vkd_img_free(VkImg *i)
{
    if (i->img) {
        Gone g;
        memset(&g, 0, sizeof g);
        g.img = i->img; g.view = i->view; g.m = i->m;
        gone_later(g);
    }
    memset(i, 0, sizeof *i);
}

#define WRITES (VK_ACCESS_2_TRANSFER_WRITE_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT \
                | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT)
void vkd_use(VkImg *i, VkImageLayout layout, VkPipelineStageFlags2 stage, VkAccessFlags2 access)
{
    VkImageMemoryBarrier2 b = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2 };
    VkDependencyInfo d = { VK_STRUCTURE_TYPE_DEPENDENCY_INFO };
    if (i->layout == layout && !((i->access | access) & WRITES)
            && (i->stage & stage) == stage && (i->access & access) == access)
        return;                                /* read again, as it already may be */
    b.srcStageMask = i->stage;
    b.srcAccessMask = i->access & WRITES;
    b.dstStageMask = stage;
    b.dstAccessMask = access;
    b.oldLayout = i->layout;
    b.newLayout = layout;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = i->img;
    b.subresourceRange.aspectMask = i->aspect;
    b.subresourceRange.levelCount = i->levels;
    b.subresourceRange.layerCount = i->layers;
    d.imageMemoryBarrierCount = 1;
    d.pImageMemoryBarriers = &b;
    vkCmdPipelineBarrier2(vkd_cmd(), &d);
    if (i->layout == layout && !((i->access | access) & WRITES)) {
        i->stage |= stage;                     /* one more reader: the next write waits for all */
        i->access |= access;
    } else {
        i->layout = layout;
        i->stage = stage;
        i->access = access;
    }
}

int vkd_img_fill(VkImg *i, uint32_t face, uint32_t level, const void *data, VkDeviceSize bytes)
{
    VkBufferImageCopy c;
    VkBuffer buf;
    VkDeviceSize off;
    uint8_t *at = vkd_staging(bytes, &buf, &off);
    if (!at)
        return 0;
    memcpy(at, data, (size_t)bytes);
    vk_pass_pause();
    vkd_use(i, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    memset(&c, 0, sizeof c);
    c.bufferOffset = off;
    c.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    c.imageSubresource.mipLevel = level;
    c.imageSubresource.baseArrayLayer = face;
    c.imageSubresource.layerCount = 1;
    c.imageExtent.width = i->w >> level ? i->w >> level : 1;
    c.imageExtent.height = i->h >> level ? i->h >> level : 1;
    c.imageExtent.depth = 1;
    vkCmdCopyBufferToImage(vkd_cmd(), buf, i->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
    return 1;
}

void vkd_img_mips(VkImg *i)
{
    uint32_t l;
    vk_pass_pause();
    for (l = 1; l < i->levels; l++) {
        VkImageBlit b;
        int k;
        /* (one layout for the whole image: each level is read after the write before it) */
        vkd_use(i, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                VK_ACCESS_2_TRANSFER_READ_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT);
        memset(&b, 0, sizeof b);
        for (k = 0; k < 2; k++) {
            VkImageSubresourceLayers *s = k ? &b.dstSubresource : &b.srcSubresource;
            VkOffset3D *o = k ? &b.dstOffsets[1] : &b.srcOffsets[1];
            const uint32_t at = l - 1 + (uint32_t)k;
            s->aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            s->mipLevel = at;
            s->layerCount = i->layers;
            o->x = (int32_t)(i->w >> at ? i->w >> at : 1);
            o->y = (int32_t)(i->h >> at ? i->h >> at : 1);
            o->z = 1;
        }
        vkCmdBlitImage(vkd_cmd(), i->img, VK_IMAGE_LAYOUT_GENERAL, i->img, VK_IMAGE_LAYOUT_GENERAL, 1, &b, VK_FILTER_LINEAR);
    }
}

void vkd_blit(VkImg *from, VkImg *to, int over)
{
    VkImageBlit b;
    memset(&b, 0, sizeof b);
    vkd_use(from, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
    vkd_use(to, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    b.srcSubresource.aspectMask = b.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    b.srcSubresource.layerCount = b.dstSubresource.layerCount = 1;
    b.srcOffsets[1].x = (int32_t)from->w; b.srcOffsets[1].y = (int32_t)from->h; b.srcOffsets[1].z = 1;
    b.dstOffsets[1].x = (int32_t)to->w; b.dstOffsets[1].z = 1;
    b.dstOffsets[over ? 0 : 1].y = (int32_t)to->h;
    vkCmdBlitImage(vkd_cmd(), from->img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, to->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                   1, &b, from->w == to->w && from->h == to->h ? VK_FILTER_NEAREST : VK_FILTER_LINEAR);
}

VkShaderModule vkd_module(const uint32_t *code, uint32_t words)
{
    VkShaderModuleCreateInfo ci = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
    VkShaderModule m = VK_NULL_HANDLE;
    ci.codeSize = words * 4u;
    ci.pCode = code;
    return vkd_ok(vkCreateShaderModule(g_vk.dev, &ci, NULL, &m), "vkCreateShaderModule") ? m : VK_NULL_HANDLE;
}

/* ── command batches ───────────────────────────────────────────────────── */
#define BATCHES 8
static struct { VkCommandPool pool; VkCommandBuffer cb; uint64_t mark; } s_batch[BATCHES];
static VkSemaphore s_time;                 /* the counter */
static uint64_t s_next = 1, s_reached;     /* the number of the batch being recorded or to come; the
                                              counter as last read */
static int s_open;                         /* s_batch[s_next % BATCHES] is being recorded */
static uint32_t s_n_submit, s_n_wait;

/* staging: chunks used from their start on, again once the GPU is past them */
#define CHUNK_BYTES (8ull << 20)
#define CHUNKS 32
static struct { VkBuf b; VkDeviceSize used; uint64_t mark; } s_chunk[CHUNKS];
static int s_cur_chunk = -1;

static int commands_init(void)
{
    VkSemaphoreTypeCreateInfo ti = { VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO };
    VkSemaphoreCreateInfo si = { VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
    int i;
    ti.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
    si.pNext = &ti;
    if (!vkd_ok(vkCreateSemaphore(g_vk.dev, &si, NULL, &s_time), "vkCreateSemaphore"))
        return 0;
    for (i = 0; i < BATCHES; i++) {
        VkCommandPoolCreateInfo pi = { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
        VkCommandBufferAllocateInfo ai = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
        pi.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
        pi.queueFamilyIndex = g_vk.qfam;
        if (!vkd_ok(vkCreateCommandPool(g_vk.dev, &pi, NULL, &s_batch[i].pool), "vkCreateCommandPool"))
            return 0;
        ai.commandPool = s_batch[i].pool;
        ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ai.commandBufferCount = 1;
        if (!vkd_ok(vkAllocateCommandBuffers(g_vk.dev, &ai, &s_batch[i].cb), "vkAllocateCommandBuffers"))
            return 0;
    }
    return 1;
}

VkCommandBuffer vkd_cmd(void)
{
    const int i = (int)(s_next % BATCHES);
    if (!s_open) {
        VkCommandBufferBeginInfo bi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
        vkd_wait(s_batch[i].mark, ~0ull);      /* its last use */
        vkd_ok(vkResetCommandPool(g_vk.dev, s_batch[i].pool, 0), "vkResetCommandPool");
        bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkd_ok(vkBeginCommandBuffer(s_batch[i].cb, &bi), "vkBeginCommandBuffer");
        s_batch[i].mark = s_next;
        s_open = 1;
    }
    return s_batch[i].cb;
}

uint64_t vkd_mark(void) { return s_open ? s_next : s_next - 1; }

int vkd_wait(uint64_t mark, uint64_t ns)
{
    VkSemaphoreWaitInfo wi = { VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO };
    VkResult r;
    if (mark <= s_reached || g_vk.lost)
        return 1;
    if (mark >= s_next) {                      /* still being recorded */
        if (!ns)
            return 0;
        vkd_submit(VK_NULL_HANDLE, VK_NULL_HANDLE);
    }
    vkGetSemaphoreCounterValue(g_vk.dev, s_time, &s_reached);
    if (mark <= s_reached)
        return 1;
    if (!ns)
        return 0;
    wi.semaphoreCount = 1;
    wi.pSemaphores = &s_time;
    wi.pValues = &mark;
    s_n_wait++;
    r = vkWaitSemaphores(g_vk.dev, &wi, ns);
    if (r == VK_TIMEOUT)
        return 0;
    if (vkd_ok(r, "vkWaitSemaphores") && mark > s_reached)
        s_reached = mark;
    return 1;
}

void vkd_submit(VkSemaphore wait, VkSemaphore signal)
{
    VkCommandBufferSubmitInfo c = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO };
    VkSemaphoreSubmitInfo w = { VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO }, s[2];
    VkSubmitInfo2 si = { VK_STRUCTURE_TYPE_SUBMIT_INFO_2 };
    vk_pass_end();
    if (!s_open && !wait && !signal)
        return;
    c.commandBuffer = vkd_cmd();
    vkd_ok(vkEndCommandBuffer(c.commandBuffer), "vkEndCommandBuffer");
    s_open = 0;
    memset(s, 0, sizeof s);
    s[0].sType = s[1].sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
    s[0].semaphore = s_time;
    s[0].value = s_next;
    s[0].stageMask = s[1].stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    s[1].semaphore = signal;
    w.semaphore = wait;
    w.stageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT | VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    si.waitSemaphoreInfoCount = wait ? 1 : 0;
    si.pWaitSemaphoreInfos = &w;
    si.commandBufferInfoCount = 1;
    si.pCommandBufferInfos = &c;
    si.signalSemaphoreInfoCount = signal ? 2 : 1;
    si.pSignalSemaphoreInfos = s;
    if (!g_vk.lost && !vkd_ok(vkQueueSubmit2(g_vk.q, 1, &si, VK_NULL_HANDLE), "vkQueueSubmit2"))
        g_vk.lost = 1;                         /* its number would never be reached */
    s_next++;
    s_n_submit++;
    s_cur_chunk = -1;
    gone_collect();
}

uint8_t *vkd_staging(VkDeviceSize bytes, VkBuffer *buf, VkDeviceSize *off)
{
    int i, room = -1;
    if (s_cur_chunk >= 0) {
        VkDeviceSize at = (s_chunk[s_cur_chunk].used + 15) & ~(VkDeviceSize)15;
        if (at + bytes <= s_chunk[s_cur_chunk].b.size) {
            s_chunk[s_cur_chunk].used = at + bytes;
            *buf = s_chunk[s_cur_chunk].b.buf;
            *off = at;
            return s_chunk[s_cur_chunk].b.m.map + at;
        }
    }
    vkd_cmd();                                 /* the batch it belongs to */
    for (i = 0; i < CHUNKS; i++) {
        if (!s_chunk[i].b.buf) { if (room < 0) room = i; continue; }
        if (s_chunk[i].b.size >= bytes && vkd_wait(s_chunk[i].mark, 0))
            break;
    }
    if (i == CHUNKS) {
        if (room < 0) {                        /* all in use: one that is too small, or the oldest, gives way */
            for (room = 0, i = 1; i < CHUNKS; i++)
                if (s_chunk[i].mark < s_chunk[room].mark) room = i;
            vkd_buf_free(&s_chunk[room].b);
        }
        i = room;
        if (!vkd_buf(&s_chunk[i].b, bytes > CHUNK_BYTES ? bytes : CHUNK_BYTES, 
                     VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, VKD_UPLOAD))
            return NULL;
    }
    s_chunk[i].mark = s_next;
    s_chunk[i].used = bytes;
    s_cur_chunk = i;
    *buf = s_chunk[i].b.buf;
    *off = 0;
    return s_chunk[i].b.m.map;
}

void vkd_stats(char *b, size_t n)
{
    snprintf(b, n, "%u batches submitted, %u waits for the GPU; %.0f MB of memory", s_n_submit, s_n_wait,
             (double)s_mem_used / 1048576.0);
    s_n_submit = s_n_wait = 0;
}

int vkd_init(void)
{
    if (volkInitialize() != VK_SUCCESS) {
        VK_LOG("no Vulkan on this computer (its loader was not found)\n");
        return 0;
    }
    if (volkGetInstanceVersion() < VK_API_VERSION_1_3) {
        VK_LOG("Vulkan %u.%u here: 1.3 is needed\n", VK_API_VERSION_MAJOR(volkGetInstanceVersion()),
               VK_API_VERSION_MINOR(volkGetInstanceVersion()));
        return 0;
    }
    if (!make_instance() || !pick_device() || !make_device())
        return 0;
    vkGetPhysicalDeviceMemoryProperties(g_vk.pd, &s_mp);
    return commands_init();
}
