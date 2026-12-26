/* vk_pipeline.c: the Vulkan backend's pipelines: vertex layouts, the renderer's pipelines by handle,
 * and Vulkan's behind them, made by threads of their own.
 *
 * Depth, stencil, culling and the depth bias are dynamic state (Vulkan 1.3): a VkPipeline is made
 * for a program, a vertex layout, a blend setup, a depth format and a sample count, not for each of
 * the renderer's pipelines.
 *
 * Making one takes the driver tens to hundreds of milliseconds. So:
 *  - those the renderer knows it will want (rb_pipeline_ahead) are made by the threads before they are;
 *  - a draw whose pipeline isn't there yet asks for it and is drawn with the program that stands in
 *    for its own (rb_program_build's like), if that one's pipeline is there; if not, it waits, and
 *    the stand-in is made after it for the next one like it;
 *  - what the driver made is kept on disk (shader_cache/pipelines.vk), so that the next start, or
 *    another pipeline with the same shaders, takes a fraction of that. */
#define RB_BACKEND_PREFIX(n) rbvk_##n
#include "backend_names.h"
#include "backend.h"
#include "vk.h"
#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "keyhash.h"

uint32_t vk_hash(const void *p, size_t n)
{
    const uint8_t *b = (const uint8_t *)p;
    uint32_t h = 2166136261u;
    while (n--) h = (h ^ *b++) * 16777619u;
    return h;
}

/* ── vertex layouts ────────────────────────────────────────────────────── */
#define LAYOUTS 1024
static struct { RbLayoutDesc d; int used; } s_lay[LAYOUTS];        /* handle: index + 1 */

uint32_t rb_layout(const RbLayoutDesc *d)
{
    static uint32_t last;                      /* most draws have the layout of the one before */
    uint32_t i, n;
    if (last && !memcmp(&s_lay[last - 1].d, d, sizeof *d))
        return last;
    i = key_hash(d, sizeof *d) % LAYOUTS;
    for (n = 0; n < LAYOUTS; n++, i = (i + 1) % LAYOUTS) {
        if (!s_lay[i].used) {
            s_lay[i].d = *d;
            s_lay[i].used = 1;
            return last = i + 1;
        }
        if (!memcmp(&s_lay[i].d, d, sizeof *d))
            return last = i + 1;
    }
    return 0;
}

const RbLayoutDesc *vk_layout(uint32_t h) { return h && h <= LAYOUTS && s_lay[h - 1].used ? &s_lay[h - 1].d : NULL; }

static int reads_vertices(VkFormat f)
{
    VkFormatProperties p;
    vkGetPhysicalDeviceFormatProperties(g_vk.pd, f, &p);
    return (p.bufferFeatures & VK_FORMAT_FEATURE_VERTEX_BUFFER_BIT) != 0;
}

static VkFormat input_format(int type, int size)
{
    static const VkFormat f[3][4] = {
        { VK_FORMAT_R32_SFLOAT, VK_FORMAT_R32G32_SFLOAT, VK_FORMAT_R32G32B32_SFLOAT, VK_FORMAT_R32G32B32A32_SFLOAT },
        { VK_FORMAT_R8_UNORM, VK_FORMAT_R8G8_UNORM, VK_FORMAT_R8G8B8_UNORM, VK_FORMAT_R8G8B8A8_UNORM },
        { VK_FORMAT_R16_SSCALED, VK_FORMAT_R16G16_SSCALED, VK_FORMAT_R16G16B16_SSCALED, VK_FORMAT_R16G16B16A16_SSCALED } };
    VkFormat r;
    if (type == RB_VT_BGRA8)
        return VK_FORMAT_B8G8R8A8_UNORM;
    if (size < 1) size = 1;
    if (size > 4) size = 4;
    r = f[type == RB_VT_FLOAT ? 0 : type == RB_VT_UNORM8 ? 1 : 2][size - 1];
    if (!reads_vertices(r)) {
        static int said;
        if (!said++)
            VK_LOG("vertex format %d (type %d, %d components) is not read by this GPU: drawn with four\n", (int)r, type, size);
        r = f[type == RB_VT_FLOAT ? 0 : type == RB_VT_UNORM8 ? 1 : 2][3];
    }
    return r;
}

/* ── Vulkan's pipelines ────────────────────────────────────────────────── */
/* what can't be set as a draw is recorded */
typedef struct { uint32_t prog, layout, blend, src, dst, eq, cmask, depth, samples; } VkKey;
enum { NONE, QUEUED, MAKING, READY, FAILED };   /* NONE: its place taken, nothing asked for */
typedef struct { VkKey k; int used; int ahead; SDL_atomic_t state; VkPipeline p; } Made;
#define MADES 32768
static Made s_vp[MADES];
static uint32_t s_vps;
static VkPipelineLayout s_pl;
static VkPipelineCache s_cache;
static uint32_t s_gen = 1;                     /* raised when pipelines went away */

/* the threads: two lists of places in s_vp, the second for when there is nothing in the first */
#define THREADS 6
typedef struct { uint32_t *at, n, cap, next; } List;
static List s_todo[2];
static SDL_mutex *s_lock;
static SDL_cond *s_work, *s_done;
static int s_threads;                          /* -1: none could be started */
static int s_unsaved, s_later_busy;
static unsigned s_ahead, s_ahead_made;         /* rb_pipes_ahead */
/* since the last report: made by the threads, waited for by a draw (their time, the longest), draws
 * with another program meanwhile */
static unsigned s_n_made, s_n_waited, s_n_stood_in;
static uint64_t s_tm_waited, s_tm_longest;

static VkBlendFactor blend_factor(uint32_t f)
{
    switch (f) {
    case 0:      return VK_BLEND_FACTOR_ZERO;
    case 0x0300: return VK_BLEND_FACTOR_SRC_COLOR;
    case 0x0301: return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
    case 0x0302: return VK_BLEND_FACTOR_SRC_ALPHA;
    case 0x0303: return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    case 0x0304: return VK_BLEND_FACTOR_DST_ALPHA;
    case 0x0305: return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
    case 0x0306: return VK_BLEND_FACTOR_DST_COLOR;
    case 0x0307: return VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
    case 0x0308: return VK_BLEND_FACTOR_SRC_ALPHA_SATURATE;
    case 0x8001: return VK_BLEND_FACTOR_CONSTANT_COLOR;
    case 0x8002: return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR;
    case 0x8003: return VK_BLEND_FACTOR_CONSTANT_ALPHA;
    case 0x8004: return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA;
    default:     return VK_BLEND_FACTOR_ONE;
    }
}
static VkBlendOp blend_op(uint32_t e)
{
    return e == 0x8007 ? VK_BLEND_OP_MIN : e == 0x8008 ? VK_BLEND_OP_MAX : e == 0x800A ? VK_BLEND_OP_SUBTRACT
         : e == 0x800B ? VK_BLEND_OP_REVERSE_SUBTRACT : VK_BLEND_OP_ADD;
}
static VkPipeline pipeline_make(const VkKey *k, const VkdProgram *pr, const RbLayoutDesc *d)
{
    static const VkDynamicState dyn[] = {
        VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_DEPTH_BIAS, VK_DYNAMIC_STATE_BLEND_CONSTANTS,
        VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK, VK_DYNAMIC_STATE_STENCIL_WRITE_MASK, VK_DYNAMIC_STATE_STENCIL_REFERENCE,
        VK_DYNAMIC_STATE_CULL_MODE, VK_DYNAMIC_STATE_FRONT_FACE, VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE,
        VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE, VK_DYNAMIC_STATE_DEPTH_COMPARE_OP, VK_DYNAMIC_STATE_STENCIL_TEST_ENABLE,
        VK_DYNAMIC_STATE_STENCIL_OP, VK_DYNAMIC_STATE_DEPTH_BIAS_ENABLE };
    const VkFormat color = VK_FORMAT_B8G8R8A8_UNORM;
    VkPipelineShaderStageCreateInfo st[2];
    VkVertexInputBindingDescription vb[16];
    VkVertexInputAttributeDescription va[16];
    VkPipelineVertexInputStateCreateInfo vi = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
    VkPipelineInputAssemblyStateCreateInfo ia = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
    VkPipelineViewportStateCreateInfo vp = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
    VkPipelineRasterizationStateCreateInfo rs = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
    VkPipelineRasterizationProvokingVertexStateCreateInfoEXT pv = {
        VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_PROVOKING_VERTEX_STATE_CREATE_INFO_EXT };
    VkPipelineMultisampleStateCreateInfo ms = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
    VkPipelineDepthStencilStateCreateInfo ds = { VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO };
    VkPipelineColorBlendAttachmentState at;
    VkPipelineColorBlendStateCreateInfo cb = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
    VkPipelineDynamicStateCreateInfo dy = { VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
    VkPipelineRenderingCreateInfo ri = { VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO };
    VkGraphicsPipelineCreateInfo ci = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
    VkPipeline p = VK_NULL_HANDLE;
    uint32_t i;
    if (d->nstream > 15)
        return VK_NULL_HANDLE;
    memset(st, 0, sizeof st);
    st[0].sType = st[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    st[0].stage = VK_SHADER_STAGE_VERTEX_BIT; st[0].module = pr->vs;
    st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT; st[1].module = pr->fs;
    st[0].pName = st[1].pName = "main";
    /* the streams, then one of a single element: the inputs that have one value for the whole
     * draw, and those the layout doesn't name */
    for (i = 0; i <= d->nstream; i++) {
        vb[i].binding = i;
        vb[i].stride = i < d->nstream ? d->stride[i] : 0;
        vb[i].inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
    }
    for (i = 0; i < 16; i++) {
        va[i].location = i;
        va[i].binding = d->nstream;
        va[i].format = VK_FORMAT_R32G32B32A32_SFLOAT;
        va[i].offset = i * 16;
    }
    for (i = 0; i < d->nattr; i++) {
        const RbVertexAttr *a = &d->a[i];
        if (a->type == RB_VT_CONST)
            continue;
        va[a->loc & 15].binding = a->stream;
        va[a->loc & 15].format = input_format(a->type, a->size);
        va[a->loc & 15].offset = a->offset;
    }
    vi.vertexBindingDescriptionCount = d->nstream + 1; vi.pVertexBindingDescriptions = vb;
    vi.vertexAttributeDescriptionCount = 16; vi.pVertexAttributeDescriptions = va;
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    vp.viewportCount = vp.scissorCount = 1;
    rs.depthClampEnable = VK_TRUE;
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.lineWidth = 1.0f;
    if (g_vk.last_vertex) {                    /* flat values are the last vertex's, as in OpenGL */
        pv.provokingVertexMode = VK_PROVOKING_VERTEX_MODE_LAST_VERTEX_EXT;
        rs.pNext = &pv;
    }
    ms.rasterizationSamples = (VkSampleCountFlagBits)k->samples;
    memset(&at, 0, sizeof at);
    at.blendEnable = k->blend;
    at.srcColorBlendFactor = at.srcAlphaBlendFactor = blend_factor(k->src);
    at.dstColorBlendFactor = at.dstAlphaBlendFactor = blend_factor(k->dst);
    at.colorBlendOp = at.alphaBlendOp = blend_op(k->eq);
    at.colorWriteMask = k->cmask;              /* 1 R, 2 G, 4 B, 8 A: Vulkan's bits too */
    cb.attachmentCount = 1; cb.pAttachments = &at;
    dy.dynamicStateCount = sizeof dyn / sizeof dyn[0]; dy.pDynamicStates = dyn;
    ri.colorAttachmentCount = 1; ri.pColorAttachmentFormats = &color;
    ri.depthAttachmentFormat = ri.stencilAttachmentFormat = (VkFormat)k->depth;
    ci.pNext = &ri;
    ci.stageCount = 2; ci.pStages = st;
    ci.pVertexInputState = &vi; ci.pInputAssemblyState = &ia; ci.pViewportState = &vp;
    ci.pRasterizationState = &rs; ci.pMultisampleState = &ms; ci.pDepthStencilState = &ds;
    ci.pColorBlendState = &cb; ci.pDynamicState = &dy;
    ci.layout = s_pl;
    if (!vkd_ok(vkCreateGraphicsPipelines(g_vk.dev, s_cache, 1, &ci, NULL, &p), "vkCreateGraphicsPipelines"))
        p = VK_NULL_HANDLE;
    return p;
}

/* a place marked MAKING, made; the lock not held */
static void finish(Made *m)
{
    const VkdProgram *pr = vk_program_ready(m->k.prog);
    const RbLayoutDesc *d = vk_layout(m->k.layout);
    VkPipeline p = pr && d ? pipeline_make(&m->k, pr, d) : VK_NULL_HANDLE;
    SDL_LockMutex(s_lock);
    m->p = p;
    if (m->ahead) { m->ahead = 0; s_ahead_made++; }
    s_unsaved = 1;
    SDL_AtomicSet(&m->state, p ? READY : FAILED);
    SDL_CondBroadcast(s_done);
    SDL_UnlockMutex(s_lock);
}

/* ── kept on disk ──────────────────────────────────────────────────────── */
#define CACHE_FILE "shader_cache/pipelines.vk"
typedef struct { uint32_t magic, bytes, hash, pad; } CacheHead;       /* a driver may crash on a damaged one */
#define CACHE_MAGIC 0x4350564Bu

static void cache_open(void)
{
    VkPipelineCacheCreateInfo ci = { VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO };
    CacheHead h;
    void *data = NULL;
    FILE *f = vk_shader_cache_on() ? fopen(CACHE_FILE, "rb") : NULL;
    if (f) {
        if (fread(&h, sizeof h, 1, f) == 1 && h.magic == CACHE_MAGIC && h.bytes && h.bytes < (512u << 20)
                && (data = malloc(h.bytes)) && fread(data, 1, h.bytes, f) == h.bytes && vk_hash(data, h.bytes) == h.hash) {
            ci.initialDataSize = h.bytes;
            ci.pInitialData = data;
        }
        fclose(f);
    }
    VK_LOG("the driver's pipelines kept from earlier runs: %.1f MB\n", (double)ci.initialDataSize / 1048576.0);
    if (!vkd_ok(vkCreatePipelineCache(g_vk.dev, &ci, NULL, &s_cache), "vkCreatePipelineCache"))
        s_cache = VK_NULL_HANDLE;
    free(data);
}

static void cache_save(void)
{
    CacheHead h = { CACHE_MAGIC, 0, 0, 0 };
    size_t n = 0;
    void *data;
    FILE *f;
    int ok;
    if (!s_cache || !vk_shader_cache_on() || vkGetPipelineCacheData(g_vk.dev, s_cache, &n, NULL) < 0 || !n || !(data = malloc(n)))
        return;
    ok = vkGetPipelineCacheData(g_vk.dev, s_cache, &n, data) == VK_SUCCESS;
    h.bytes = (uint32_t)n;
    h.hash = vk_hash(data, n);
    /* written beside it and put in its place, so that a run ended meanwhile leaves the old one */
    if (ok && (f = fopen(CACHE_FILE ".new", "wb"))) {
        ok = fwrite(&h, sizeof h, 1, f) == 1 && fwrite(data, 1, n, f) == n;
        ok &= fclose(f) == 0;
        if (ok) { remove(CACHE_FILE); rename(CACHE_FILE ".new", CACHE_FILE); }
    }
    free(data);
}

/* ── the threads ───────────────────────────────────────────────────────── */

/* the next place to make, marked so; the lock held */
static Made *take(int *later)
{
    int l;
    for (l = 0; l < 2; l++) {
        if (l && s_later_busy) break;          /* the second list one at a time: the game is running */
        while (s_todo[l].next < s_todo[l].n) {
            Made *m = &s_vp[s_todo[l].at[s_todo[l].next++]];
            if (SDL_AtomicGet(&m->state) != QUEUED) continue;     /* a draw took it, or it went away */
            SDL_AtomicSet(&m->state, MAKING);
            s_later_busy += l;
            *later = l;
            return m;
        }
        s_todo[l].next = s_todo[l].n = 0;
    }
    return NULL;
}

static int thread_main(void *arg)
{
    SDL_SetThreadPriority(SDL_THREAD_PRIORITY_LOW);
    SDL_LockMutex(s_lock);
    for (;;) {
        int later = 0;
        Made *m = take(&later);
        if (m) {
            SDL_UnlockMutex(s_lock);
            finish(m);
            SDL_LockMutex(s_lock);
            s_n_made++;
            if (later) s_later_busy--;
            continue;
        }
        if (arg) {                             /* the first also saves, once it has been quiet for a while */
            if (SDL_CondWaitTimeout(s_work, s_lock, 3000) == SDL_MUTEX_TIMEDOUT && s_unsaved && !g_vk.lost) {
                s_unsaved = 0;
                SDL_UnlockMutex(s_lock);
                cache_save();
                SDL_LockMutex(s_lock);
            }
        } else
            SDL_CondWait(s_work, s_lock);
    }
    return 0;
}

void vk_pipelines_init(VkPipelineLayout pl)
{
    int i, n = SDL_GetCPUCount() - 1;
    s_pl = pl;
    s_lock = SDL_CreateMutex(); s_work = SDL_CreateCond(); s_done = SDL_CreateCond();
    cache_open();
    if (n < 1) n = 1;
    if (n > THREADS) n = THREADS;
    for (i = 0; i < n; i++) {
        /* (the driver's compiler runs on it: more than the usual stack) */
        SDL_Thread *t = SDL_CreateThreadWithStackSize(thread_main, "pipelines", 8u << 20, (void *)(intptr_t)(i == 0));
        if (!t) break;
        SDL_DetachThread(t);
        s_threads++;
    }
    VK_LOG("pipelines made by %d threads\n", s_threads);
}

/* the place put on a list; the lock held */
static void enqueue(Made *m, int later)
{
    List *l = &s_todo[later];
    if (l->n == l->cap) {
        uint32_t cap = l->cap ? l->cap * 2 : 1024;
        uint32_t *p = (uint32_t *)realloc(l->at, cap * sizeof *p);
        if (!p) return;
        l->at = p; l->cap = cap;
    }
    l->at[l->n++] = (uint32_t)(m - s_vp);
    SDL_AtomicSet(&m->state, QUEUED);
    SDL_CondBroadcast(s_work);
}

/* made now, or waited for if a thread is at it: a draw needs it */
static void make_now(Made *m)
{
    const uint64_t t0 = SDL_GetPerformanceCounter();
    uint64_t t;
    int mine = 0;
    SDL_LockMutex(s_lock);
    if (SDL_AtomicGet(&m->state) == NONE || SDL_AtomicGet(&m->state) == QUEUED) {
        SDL_AtomicSet(&m->state, MAKING);
        mine = 1;
    }
    while (!mine && SDL_AtomicGet(&m->state) == MAKING)
        SDL_CondWait(s_done, s_lock);
    SDL_UnlockMutex(s_lock);
    if (mine) finish(m);
    t = SDL_GetPerformanceCounter() - t0;
    s_n_waited++; s_tm_waited += t;
    if (t > s_tm_longest) s_tm_longest = t;
}

/* the place for a key (a new one, NONE, when there is none yet) */
static Made *place(const VkKey *k)
{
    uint32_t i = key_hash(k, sizeof *k) % MADES;
    for (; s_vp[i].used; i = (i + 1) % MADES)
        if (!memcmp(&s_vp[i].k, k, sizeof *k))
            return &s_vp[i];
    if (s_vps >= MADES * 7 / 8)                /* (never seen: a few hundred in a run) */
        return NULL;
    s_vp[i].k = *k;
    s_vp[i].used = 1;
    s_vps++;
    return &s_vp[i];
}

static void key_of(VkKey *k, const RbPipeDesc *d, VkFormat depth, uint32_t samples)
{
    memset(k, 0, sizeof *k);
    k->prog = d->prog; k->layout = d->layout; k->cmask = d->cmask; k->depth = (uint32_t)depth; k->samples = samples;
    if (d->blend) { k->blend = 1; k->src = d->blend_src; k->dst = d->blend_dst; k->eq = d->blend_eq; }
}

/* a program goes: its pipelines with it (their places stay taken; its number never comes again) */
void vk_pipelines_forget(uint32_t prog)
{
    uint32_t i;
    SDL_LockMutex(s_lock);
    for (i = 0; i < MADES; i++) {
        Made *m = &s_vp[i];
        if (!m->used || m->k.prog != prog)
            continue;
        while (SDL_AtomicGet(&m->state) == MAKING)
            SDL_CondWait(s_done, s_lock);
        if (m->ahead) { m->ahead = 0; s_ahead_made++; }
        if (m->p) { vkd_gone_pipeline(m->p); m->p = VK_NULL_HANDLE; s_gen++; }
        SDL_AtomicSet(&m->state, FAILED);
    }
    SDL_UnlockMutex(s_lock);
}

/* ── the renderer's ────────────────────────────────────────────────────── */
/* by handle (index + 1), each with the Vulkan pipeline it was last drawn with */
#define PIPES 16384
typedef struct { RbPipeDesc d; uint32_t used; VkPipeline vk; VkFormat depth; uint32_t samples, gen; } Pipe;
static Pipe s_pipe[PIPES];
static uint32_t s_pipes;

uint32_t rb_pipeline(const RbPipeDesc *d)
{
    uint32_t i = key_hash(d, sizeof *d) % PIPES, n;
    for (n = 0; n < PIPES; n++, i = (i + 1) % PIPES) {
        if (!s_pipe[i].used) {
            if (s_pipes >= PIPES * 3 / 4) {    /* full: start again (handles last a draw) */
                memset(s_pipe, 0, sizeof s_pipe);
                s_pipes = 0;
                i = key_hash(d, sizeof *d) % PIPES;
            }
            s_pipe[i].d = *d;
            s_pipe[i].used = 1;
            s_pipes++;
            return i + 1;
        }
        if (!memcmp(&s_pipe[i].d, d, sizeof *d))
            return i + 1;
    }
    return 0;
}

const RbPipeDesc *vk_pipe_desc(uint32_t h) { return h && h <= PIPES && s_pipe[h - 1].used ? &s_pipe[h - 1].d : NULL; }

VkPipeline vk_pipeline_for(uint32_t pipe, VkFormat depth, uint32_t samples)
{
    Pipe *p = &s_pipe[pipe - 1];
    VkKey k;
    Made *m, *g = NULL;
    uint32_t like;
    int st;
    if (p->gen == s_gen && p->depth == depth && p->samples == samples)
        return p->vk;
    key_of(&k, &p->d, depth, samples);
    if (!(m = place(&k)))
        return VK_NULL_HANDLE;
    st = SDL_AtomicGet(&m->state);
    if (st != READY && st != FAILED) {
        /* the one that stands in for it, if it is there; else this one, waited for */
        like = s_threads > 0 ? vk_program_like(k.prog) : 0;
        if (like) {
            k.prog = like;
            g = place(&k);
            if (g && SDL_AtomicGet(&g->state) == READY) {
                if (st == NONE) {
                    SDL_LockMutex(s_lock);
                    enqueue(m, 0);
                    SDL_UnlockMutex(s_lock);
                }
                s_n_stood_in++;
                return g->p;
            }
        }
        make_now(m);
        /* and the stand-in for the next combiner setup with these vertices and this blending */
        if (like && g && SDL_AtomicGet(&g->state) == NONE) {
            SDL_LockMutex(s_lock);
            enqueue(g, 1);
            SDL_UnlockMutex(s_lock);
        }
    }
    p->vk = m->p; p->depth = depth; p->samples = samples; p->gen = s_gen;
    return p->vk;
}

void rb_pipeline_ahead(const RbPipeDesc *d, uint32_t samples, int float32, int later)
{
    VkKey k;
    Made *m;
    if (s_threads <= 0)
        return;
    key_of(&k, d, float32 ? VK_FORMAT_D32_SFLOAT_S8_UINT : g_vk.d24s8, vk_samples(samples));
    if (!(m = place(&k)))
        return;
    SDL_LockMutex(s_lock);
    if (SDL_AtomicGet(&m->state) == NONE || (SDL_AtomicGet(&m->state) == QUEUED && !later && !m->ahead)) {
        if (!later) { m->ahead = 1; s_ahead++; }
        enqueue(m, later != 0);                /* (one waiting on the second list goes on the first too) */
    }
    SDL_UnlockMutex(s_lock);
}

void rb_pipes_ahead(unsigned *made, unsigned *total)
{
    SDL_LockMutex(s_lock);
    *made = s_ahead_made; *total = s_ahead;
    SDL_UnlockMutex(s_lock);
}

void vk_pipeline_stats(char *b, size_t n)
{
    const double ms = 1000.0 / (double)SDL_GetPerformanceFrequency();
    SDL_LockMutex(s_lock);
    snprintf(b, n, "%u pipelines (%u made by the threads, %u still to make; %u waited for by a draw, %.1f ms, the longest %.1f;"
             " %u draws with the general shader meanwhile)", s_vps, s_n_made, s_todo[0].n - s_todo[0].next + s_todo[1].n - s_todo[1].next,
             s_n_waited, (double)s_tm_waited * ms, (double)s_tm_longest * ms, s_n_stood_in);
    s_n_made = 0;
    SDL_UnlockMutex(s_lock);
    s_n_waited = s_n_stood_in = 0;
    s_tm_waited = s_tm_longest = 0;
}
