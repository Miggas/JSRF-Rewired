/* vk_draw.c: the Vulkan backend's drawing: textures, samplers, vertex layouts, pipelines, constant
 * buffers, occlusion queries and the draw itself. The binds only note what is bound; rb_draw sends
 * the commands for what differs from the draw before it.
 *
 * Depth, stencil, culling and the depth bias are dynamic state (Vulkan 1.3): a VkPipeline is made
 * for a program, a vertex layout, a blend setup and a depth format, not for each of the renderer's
 * pipelines. */
#define RB_BACKEND_PREFIX(n) rbvk_##n
#include "backend_names.h"
#include "backend.h"
#include "timing.h"
#include "vk.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t hash_of(const void *p, size_t n)
{
    const uint8_t *b = (const uint8_t *)p;
    uint32_t h = 2166136261u;
    while (n--) h = (h ^ *b++) * 16777619u;
    return h;
}

/* ── textures ──────────────────────────────────────────────────────────── */
/* a handle: the texture's place, and a count, so one given back is never taken for another */
#define TEXTURES 16384
typedef struct { RbTexDesc d; uint32_t handle; VkImg i; } Texture;
static Texture s_tx[TEXTURES];
static uint32_t s_tex_next, s_tex_made, s_ntex;
static int s_tex_work;                 /* some were written since the last draw: not ready to be read */

static Texture *tex_of(uint32_t h) { Texture *x = &s_tx[h % TEXTURES]; return h && x->handle == h ? x : NULL; }

static VkFormat tex_format(uint32_t f)
{
    switch (f) {
    case RB_TF_DXT1: return VK_FORMAT_BC1_RGBA_UNORM_BLOCK;
    case RB_TF_DXT3: return VK_FORMAT_BC2_UNORM_BLOCK;
    case RB_TF_DXT5: return VK_FORMAT_BC3_UNORM_BLOCK;
    default:         return VK_FORMAT_B8G8R8A8_UNORM;
    }
}
static int tex_block(uint32_t f) { return f == RB_TF_DXT1 ? 8 : f == RB_TF_DXT3 || f == RB_TF_DXT5 ? 16 : 0; }

uint32_t rb_tex_make(const RbTexDesc *d)
{
    uint32_t n;
    for (n = 0; n < TEXTURES; n++) {
        const uint32_t i = s_tex_next;
        Texture *x = &s_tx[i];
        s_tex_next = (i + 1) % TEXTURES;
        if (x->handle)
            continue;
        if (!vkd_img(&x->i, tex_format(d->format), d->w, d->h, d->levels,
                     (d->cube ? VKI_CUBE : 0) | (d->format == RB_TF_BGRX8 ? VKI_OPAQUE : 0),
                     VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT))
            return 0;
        x->d = *d;
        s_tex_made = (s_tex_made + 1) % (0xFFFFFFFFu / TEXTURES);
        x->handle = (s_tex_made + 1) * TEXTURES + i;
        s_ntex++;
        return x->handle;
    }
    return 0;
}

void rb_tex_free(uint32_t tex)
{
    Texture *x = tex_of(tex);
    if (!x)
        return;
    vkd_img_free(&x->i);
    x->handle = 0;
    s_ntex--;
}

int rb_tex_write(uint32_t tex, int face, int level, uint32_t size, const void *data)
{
    Texture *x = tex_of(tex);
    VkBufferImageCopy c;
    VkBuffer buf;
    VkDeviceSize off;
    uint32_t w, h, need;
    uint8_t *at;
    int b;
    if (!x || (uint32_t)level >= x->i.levels || (uint32_t)face >= x->i.layers)
        return 0;
    w = x->d.w >> level; h = x->d.h >> level;
    if (!w) w = 1;
    if (!h) h = 1;
    b = tex_block(x->d.format);
    need = b ? (w + 3) / 4 * ((h + 3) / 4) * (uint32_t)b : w * h * 4;
    if (!b) size = need;                       /* (the renderer's rows are tight) */
    if (size < need || !(at = vkd_staging(need, &buf, &off)))
        return 0;
    memcpy(at, data, need);
    vk_pass_pause();
    vkd_use(&x->i, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    memset(&c, 0, sizeof c);
    c.bufferOffset = off;
    c.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    c.imageSubresource.mipLevel = (uint32_t)level;
    c.imageSubresource.baseArrayLayer = (uint32_t)face;
    c.imageSubresource.layerCount = 1;
    c.imageExtent.width = w; c.imageExtent.height = h; c.imageExtent.depth = 1;
    vkCmdCopyBufferToImage(vkd_cmd(), buf, x->i.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
    s_tex_work = 1;
    return 1;
}

void rb_tex_mips(uint32_t tex)
{
    Texture *x = tex_of(tex);
    uint32_t l;
    if (!x || x->i.levels < 2 || tex_block(x->d.format))
        return;
    vk_pass_pause();
    for (l = 1; l < x->i.levels; l++) {
        VkImageBlit b;
        int k;
        /* (one layout for the whole image: each level is read after the write before it) */
        vkd_use(&x->i, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                VK_ACCESS_2_TRANSFER_READ_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT);
        memset(&b, 0, sizeof b);
        for (k = 0; k < 2; k++) {
            VkImageSubresourceLayers *s = k ? &b.dstSubresource : &b.srcSubresource;
            VkOffset3D *o = k ? &b.dstOffsets[1] : &b.srcOffsets[1];
            const uint32_t at = l - 1 + (uint32_t)k;
            s->aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            s->mipLevel = at;
            s->layerCount = x->i.layers;
            o->x = (int32_t)(x->i.w >> at ? x->i.w >> at : 1);
            o->y = (int32_t)(x->i.h >> at ? x->i.h >> at : 1);
            o->z = 1;
        }
        vkCmdBlitImage(vkd_cmd(), x->i.img, VK_IMAGE_LAYOUT_GENERAL, x->i.img, VK_IMAGE_LAYOUT_GENERAL, 1, &b, VK_FILTER_LINEAR);
    }
    s_tex_work = 1;
}

void rb_tex_from_target(uint32_t tex, uint32_t target, int w, int h)
{
    Texture *x = tex_of(tex);
    VkImg *from;
    VkImageBlit b;
    int cw, ch;
    if (!x || w <= 0 || h <= 0)
        return;
    vk_pass_end();                             /* what is drawn and cleared so far is in it */
    if (!(from = vk_target_at(target, (uint32_t)w, (uint32_t)h)))
        return;
    cw = (int)x->d.w < w ? (int)x->d.w : w;
    ch = (int)x->d.h < h ? (int)x->d.h : h;
    vkd_use(from, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
    vkd_use(&x->i, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    memset(&b, 0, sizeof b);
    b.srcSubresource.aspectMask = b.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    b.srcSubresource.layerCount = b.dstSubresource.layerCount = 1;
    /* a target's rows run bottom-up, a texture's top-down */
    b.srcOffsets[0].y = h - ch;
    b.srcOffsets[1].x = cw; b.srcOffsets[1].y = h; b.srcOffsets[1].z = 1;
    b.dstOffsets[0].y = ch;
    b.dstOffsets[1].x = cw; b.dstOffsets[1].z = 1;
    vkCmdBlitImage(vkd_cmd(), from->img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, x->i.img,
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &b, VK_FILTER_NEAREST);
    s_tex_work = 1;
}

/* ── samplers ──────────────────────────────────────────────────────────── */
#define SAMPLERS 256
static struct { RbSamplerDesc d; VkSampler s; } s_sm[SAMPLERS];      /* handle: index + 1 */
static uint32_t s_nsm;

uint32_t rb_sampler(const RbSamplerDesc *d)
{
    static const VkSamplerAddressMode addr[] = { VK_SAMPLER_ADDRESS_MODE_REPEAT, VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT,
                                                 VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE };
    VkSamplerCreateInfo ci = { VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
    uint32_t i;
    for (i = 0; i < s_nsm; i++)
        if (!memcmp(&s_sm[i].d, d, sizeof *d))
            return i + 1;
    if (s_nsm == SAMPLERS)
        return 1;
    /* a face's edge isn't blended with the next one's: as OpenGL does it, and Direct3D 8 */
    ci.flags = g_vk.cube_edges ? VK_SAMPLER_CREATE_NON_SEAMLESS_CUBE_MAP_BIT_EXT : 0;
    ci.magFilter = d->mag == RB_FILTER_LINEAR ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    ci.minFilter = d->min == RB_FILTER_LINEAR ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    ci.mipmapMode = d->mip == RB_MIP_LINEAR ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
    ci.maxLod = d->mip == RB_MIP_NONE ? 0.25f : VK_LOD_CLAMP_NONE;   /* level 0 alone, min or mag still told apart */
    ci.addressModeU = addr[d->addr_u]; ci.addressModeV = addr[d->addr_v]; ci.addressModeW = addr[d->addr_w];
    if (d->aniso > 1 && g_vk.has.samplerAnisotropy) {
        ci.anisotropyEnable = VK_TRUE;
        ci.maxAnisotropy = (float)d->aniso;
    }
    if (!vkd_ok(vkCreateSampler(g_vk.dev, &ci, NULL, &s_sm[s_nsm].s), "vkCreateSampler"))
        return 0;
    s_sm[s_nsm].d = *d;
    return ++s_nsm;
}

/* ── what is bound ─────────────────────────────────────────────────────── */
static struct {
    uint32_t pipe;
    RbDynamic dyn;
    uint32_t layout, vbuf, ibuf;
    intptr_t off[16];
    float    cval[16][4];                      /* by location */
    struct { uint32_t buf; intptr_t off, size; } cb[RB_CB_N];
    struct { uint32_t tex, sampler; } ts[RB_TS_N];
    int      sc[4];
    int      tex_new, cb_new, vtx_new;
} s_b;

void rb_scissor(int x, int y, int w, int h) { s_b.sc[0] = x; s_b.sc[1] = y; s_b.sc[2] = w; s_b.sc[3] = h; }

void rb_cbuf_bind(int slot, uint32_t buf, intptr_t off, intptr_t size)
{
    s_b.cb[slot].buf = buf; s_b.cb[slot].off = off; s_b.cb[slot].size = size;
    s_b.cb_new = 1;
}

void rb_tex_bind(int slot, uint32_t tex, uint32_t sampler)
{
    if (s_b.ts[slot].tex == tex && s_b.ts[slot].sampler == sampler)
        return;
    s_b.ts[slot].tex = tex; s_b.ts[slot].sampler = sampler;
    s_b.tex_new = 1;
}

/* ── vertex layouts ────────────────────────────────────────────────────── */
#define LAYOUTS 1024
static struct { RbLayoutDesc d; int used; } s_lay[LAYOUTS];        /* handle: index + 1 */

uint32_t rb_layout(const RbLayoutDesc *d)
{
    uint32_t i = hash_of(d, sizeof *d) % LAYOUTS, n;
    for (n = 0; n < LAYOUTS; n++, i = (i + 1) % LAYOUTS) {
        if (!s_lay[i].used) {
            s_lay[i].d = *d;
            s_lay[i].used = 1;
            return i + 1;
        }
        if (!memcmp(&s_lay[i].d, d, sizeof *d))
            return i + 1;
    }
    return 0;
}

void rb_bind_vertex(uint32_t layout, uint32_t vbuf, const intptr_t *offset, uint32_t ibuf, const float (*cval)[4])
{
    const RbLayoutDesc *d;
    uint32_t k;
    if (!layout || layout > LAYOUTS || !s_lay[layout - 1].used)
        return;
    d = &s_lay[layout - 1].d;
    s_b.layout = layout; s_b.vbuf = vbuf; s_b.ibuf = ibuf;
    memcpy(s_b.off, offset, d->nstream * sizeof *offset);
    if (cval)
        for (k = 0; k < d->nattr; k++)
            if (d->a[k].type == RB_VT_CONST)
                memcpy(s_b.cval[d->a[k].loc & 15], cval[k], sizeof s_b.cval[0]);
    s_b.vtx_new = 1;
}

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

/* ── pipelines ─────────────────────────────────────────────────────────── */
/* the renderer's, by handle (index + 1), each with the Vulkan pipeline it was last drawn with */
#define PIPES 16384
typedef struct { RbPipeDesc d; uint32_t used; VkPipeline vk; VkFormat depth; uint32_t gen; } Pipe;
static Pipe s_pipe[PIPES];
static uint32_t s_pipes, s_gen = 1;            /* s_gen: raised when Vulkan pipelines went away */

uint32_t rb_pipeline(const RbPipeDesc *d)
{
    uint32_t i = hash_of(d, sizeof *d) % PIPES, n;
    for (n = 0; n < PIPES; n++, i = (i + 1) % PIPES) {
        if (!s_pipe[i].used) {
            if (s_pipes >= PIPES * 3 / 4) {    /* full: start again (handles last a draw) */
                memset(s_pipe, 0, sizeof s_pipe);
                s_pipes = 0;
                i = hash_of(d, sizeof *d) % PIPES;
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

void rb_bind_pipeline(uint32_t pipe, const RbDynamic *dyn) { s_b.pipe = pipe; s_b.dyn = *dyn; }

/* Vulkan's: what can't be set as a draw is recorded */
typedef struct { uint32_t prog, layout, blend, src, dst, eq, cmask, depth; } VkKey;
#define VKPIPES 8192
static struct { VkKey k; VkPipeline p; int used; } s_vp[VKPIPES];
static uint32_t s_vps;
static VkPipelineLayout s_pl;
static unsigned s_made;                        /* since the last report: how many, their time, the longest */
static uint64_t s_made_tm, s_made_max;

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
static VkCompareOp compare_op(uint32_t f) { return (VkCompareOp)(f & 7); }        /* the same order */
static VkStencilOp stencil_op(uint32_t o)
{
    switch (o) {
    case 0:      return VK_STENCIL_OP_ZERO;
    case 0x1E01: return VK_STENCIL_OP_REPLACE;
    case 0x1E02: return VK_STENCIL_OP_INCREMENT_AND_CLAMP;
    case 0x1E03: return VK_STENCIL_OP_DECREMENT_AND_CLAMP;
    case 0x150A: return VK_STENCIL_OP_INVERT;
    case 0x8507: return VK_STENCIL_OP_INCREMENT_AND_WRAP;
    case 0x8508: return VK_STENCIL_OP_DECREMENT_AND_WRAP;
    default:     return VK_STENCIL_OP_KEEP;
    }
}

static VkPipeline pipeline_make(const VkKey *k)
{
    static const VkDynamicState dyn[] = {
        VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_DEPTH_BIAS, VK_DYNAMIC_STATE_BLEND_CONSTANTS,
        VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK, VK_DYNAMIC_STATE_STENCIL_WRITE_MASK, VK_DYNAMIC_STATE_STENCIL_REFERENCE,
        VK_DYNAMIC_STATE_CULL_MODE, VK_DYNAMIC_STATE_FRONT_FACE, VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE,
        VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE, VK_DYNAMIC_STATE_DEPTH_COMPARE_OP, VK_DYNAMIC_STATE_STENCIL_TEST_ENABLE,
        VK_DYNAMIC_STATE_STENCIL_OP, VK_DYNAMIC_STATE_DEPTH_BIAS_ENABLE };
    const VkFormat color = VK_FORMAT_B8G8R8A8_UNORM;
    const VkdProgram *pr = vk_program(k->prog);
    const RbLayoutDesc *d = &s_lay[k->layout - 1].d;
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
    const uint64_t t0 = TM_NOW();
    uint64_t t;
    if (!pr || d->nstream > 15)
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
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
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
    if (!vkd_ok(vkCreateGraphicsPipelines(g_vk.dev, VK_NULL_HANDLE, 1, &ci, NULL, &p), "vkCreateGraphicsPipelines"))
        p = VK_NULL_HANDLE;
    t = TM_NOW() - t0;
    s_made++; s_made_tm += t;
    if (t > s_made_max) s_made_max = t;
    return p;
}

static VkPipeline pipeline_for(Pipe *p, VkFormat depth)
{
    VkKey k;
    uint32_t i, n;
    if (p->gen == s_gen && p->depth == depth)
        return p->vk;
    memset(&k, 0, sizeof k);
    k.prog = p->d.prog; k.layout = p->d.layout; k.cmask = p->d.cmask; k.depth = (uint32_t)depth;
    if (p->d.blend) { k.blend = 1; k.src = p->d.blend_src; k.dst = p->d.blend_dst; k.eq = p->d.blend_eq; }
    if (s_vps >= VKPIPES * 3 / 4) {            /* (never seen: a few hundred in a run) */
        for (i = 0; i < VKPIPES; i++)
            if (s_vp[i].p) vkd_gone_pipeline(s_vp[i].p);
        memset(s_vp, 0, sizeof s_vp);
        s_vps = 0;
        s_gen++;
    }
    for (n = 0, i = hash_of(&k, sizeof k) % VKPIPES; n < VKPIPES && s_vp[i].used; n++, i = (i + 1) % VKPIPES)
        if (!memcmp(&s_vp[i].k, &k, sizeof k))
            break;
    if (!s_vp[i].used) {
        s_vp[i].k = k;
        s_vp[i].p = pipeline_make(&k);
        s_vp[i].used = 1;
        s_vps++;
    }
    p->vk = s_vp[i].p; p->depth = depth; p->gen = s_gen;
    return p->vk;
}

/* a program goes: its pipelines with it (their places stay taken; its number never comes again) */
void vk_pipelines_forget(uint32_t prog)
{
    uint32_t i;
    for (i = 0; i < VKPIPES; i++)
        if (s_vp[i].used && s_vp[i].k.prog == prog && s_vp[i].p) {
            vkd_gone_pipeline(s_vp[i].p);
            s_vp[i].p = VK_NULL_HANDLE;
            s_gen++;
        }
}

/* ── descriptor sets ───────────────────────────────────────────────────────
 * Set 0: the constant buffers, their offsets given with each draw: a set for each combination of
 * buffers and sizes, a handful in a run. Set 1: the eight texture slots: a set for each combination
 * seen, found again by it. A texture given back leaves its sets unused (its handle never comes
 * again); when all are taken, they are given up together. */
#define CBSETS 64
#define TXSETS 4096
#define TXTABLE (TXSETS * 2)
typedef struct { uint32_t buf[RB_CB_N], size[RB_CB_N]; } CbKey;
typedef struct { uint32_t t[RB_TS_N * 2]; } TxKey;
static VkDescriptorSetLayout s_dl[2];
static VkDescriptorPool s_cpool, s_tpool;
static struct { CbKey k; VkDescriptorSet s; } s_cs[CBSETS];
static struct { TxKey k; VkDescriptorSet s; } s_ts[TXTABLE];
static uint32_t s_ncs, s_nts;
#define ZERO_BYTES 16384u                      /* (what every GPU can bind) */
static VkBuf s_zero;                           /* for a slot with no buffer */
static uint32_t s_none[2], s_none_samp;        /* for one with no texture: 2D, cube (black, as OpenGL) */

static VkDescriptorPool tex_pool(void)
{
    VkDescriptorPoolSize ps = { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, TXSETS * RB_TS_N };
    VkDescriptorPoolCreateInfo ci = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
    VkDescriptorPool p = VK_NULL_HANDLE;
    ci.maxSets = TXSETS;
    ci.poolSizeCount = 1; ci.pPoolSizes = &ps;
    vkd_ok(vkCreateDescriptorPool(g_vk.dev, &ci, NULL, &p), "vkCreateDescriptorPool");
    return p;
}

int vk_draw_init(void)
{
    static const uint32_t black = 0xFF000000u;
    const RbSamplerDesc sd = { RB_FILTER_NEAREST, RB_FILTER_NEAREST, RB_MIP_NONE, RB_ADDR_CLAMP, RB_ADDR_CLAMP, RB_ADDR_CLAMP, 1 };
    VkDescriptorSetLayoutBinding b[8];
    VkDescriptorPoolSize ps = { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, CBSETS * RB_CB_N };
    VkDescriptorPoolCreateInfo pi = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
    VkPipelineLayoutCreateInfo li = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
    uint32_t i, k;
    for (k = 0; k < 2; k++) {
        VkDescriptorSetLayoutCreateInfo ci = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
        memset(b, 0, sizeof b);
        ci.bindingCount = k ? RB_TS_N : RB_CB_N;
        ci.pBindings = b;
        for (i = 0; i < ci.bindingCount; i++) {
            b[i].binding = i;
            b[i].descriptorType = k ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
            b[i].descriptorCount = 1;
            b[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT | (k ? 0 : VK_SHADER_STAGE_VERTEX_BIT);
        }
        if (!vkd_ok(vkCreateDescriptorSetLayout(g_vk.dev, &ci, NULL, &s_dl[k]), "vkCreateDescriptorSetLayout"))
            return 0;
    }
    li.setLayoutCount = 2; li.pSetLayouts = s_dl;
    pi.maxSets = CBSETS; pi.poolSizeCount = 1; pi.pPoolSizes = &ps;
    if (!vkd_ok(vkCreatePipelineLayout(g_vk.dev, &li, NULL, &s_pl), "vkCreatePipelineLayout")
            || !vkd_ok(vkCreateDescriptorPool(g_vk.dev, &pi, NULL, &s_cpool), "vkCreateDescriptorPool")
            || !(s_tpool = tex_pool())
            || !vkd_buf(&s_zero, ZERO_BYTES, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, VKD_UPLOAD))
        return 0;
    memset(s_zero.m.map, 0, ZERO_BYTES);
    s_none_samp = rb_sampler(&sd);
    for (k = 0; k < 2; k++) {
        RbTexDesc d = { RB_TF_BGRA8, 0, 1, 1, 1 };
        d.cube = k;
        s_none[k] = rb_tex_make(&d);
        for (i = 0; i < (k ? 6u : 1u); i++) rb_tex_write(s_none[k], (int)i, 0, 4, &black);
    }
    for (i = 0; i < 16; i++) s_b.cval[i][3] = 1.0f;
    s_b.tex_new = s_b.cb_new = s_b.vtx_new = 1;
    return s_none_samp && s_none[0] && s_none[1];
}

static VkDescriptorSet set_alloc(VkDescriptorPool pool, uint32_t which)
{
    VkDescriptorSetAllocateInfo ai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
    VkDescriptorSet s = VK_NULL_HANDLE;
    ai.descriptorPool = pool;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &s_dl[which];
    vkd_ok(vkAllocateDescriptorSets(g_vk.dev, &ai, &s), "vkAllocateDescriptorSets");
    return s;
}

static VkDescriptorSet const_set(uint32_t off[RB_CB_N])
{
    VkDescriptorBufferInfo bi[RB_CB_N];
    VkWriteDescriptorSet w[RB_CB_N];
    CbKey k;
    uint32_t i;
    memset(&k, 0, sizeof k);
    for (i = 0; i < RB_CB_N; i++) {
        const VkBuf *b = vk_buffer(s_b.cb[i].buf);
        off[i] = b ? (uint32_t)s_b.cb[i].off : 0;
        k.buf[i] = b ? s_b.cb[i].buf : 0;
        k.size[i] = b ? (uint32_t)s_b.cb[i].size : ZERO_BYTES;
    }
    for (i = 0; i < s_ncs; i++)
        if (!memcmp(&s_cs[i].k, &k, sizeof k))
            return s_cs[i].s;
    if (s_ncs == CBSETS || !(s_cs[s_ncs].s = set_alloc(s_cpool, 0)))
        return VK_NULL_HANDLE;
    memset(w, 0, sizeof w);
    for (i = 0; i < RB_CB_N; i++) {
        const VkBuf *b = vk_buffer(k.buf[i]);
        bi[i].buffer = b ? b->buf : s_zero.buf;
        bi[i].offset = 0;
        bi[i].range = k.size[i];
        w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[i].dstSet = s_cs[s_ncs].s;
        w[i].dstBinding = i;
        w[i].descriptorCount = 1;
        w[i].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
        w[i].pBufferInfo = &bi[i];
    }
    vkUpdateDescriptorSets(g_vk.dev, RB_CB_N, w, 0, NULL);
    s_cs[s_ncs].k = k;
    return s_cs[s_ncs++].s;
}

/* the textures of the slots, a stand-in where there is none */
static Texture *slot_tex(int i)
{
    Texture *x = tex_of(s_b.ts[i].tex);
    return x ? x : tex_of(s_none[i >= RB_TS_CUBE]);
}

static VkDescriptorSet tex_set(void)
{
    VkDescriptorImageInfo ii[RB_TS_N];
    VkWriteDescriptorSet w[RB_TS_N];
    TxKey k;
    uint32_t at;
    int i;
    for (i = 0; i < RB_TS_N; i++) {
        const uint32_t sm = s_b.ts[i].sampler;
        k.t[i * 2] = slot_tex(i)->handle;
        k.t[i * 2 + 1] = sm && sm <= s_nsm ? sm : s_none_samp;
    }
    if (s_nts == TXSETS) {
        VkDescriptorPool p = tex_pool();
        if (!p)
            return VK_NULL_HANDLE;
        vkd_gone_pool(s_tpool);
        s_tpool = p;
        s_nts = 0;
        memset(s_ts, 0, sizeof s_ts);
    }
    for (at = hash_of(&k, sizeof k) % TXTABLE; s_ts[at].s; at = (at + 1) % TXTABLE)
        if (!memcmp(&s_ts[at].k, &k, sizeof k))
            return s_ts[at].s;
    if (!(s_ts[at].s = set_alloc(s_tpool, 1)))
        return VK_NULL_HANDLE;
    s_ts[at].k = k;
    s_nts++;
    memset(w, 0, sizeof w);
    for (i = 0; i < RB_TS_N; i++) {
        ii[i].sampler = s_sm[k.t[i * 2 + 1] - 1].s;
        ii[i].imageView = slot_tex(i)->i.view;
        ii[i].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[i].dstSet = s_ts[at].s;
        w[i].dstBinding = (uint32_t)i;
        w[i].descriptorCount = 1;
        w[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        w[i].pImageInfo = &ii[i];
    }
    vkUpdateDescriptorSets(g_vk.dev, RB_TS_N, w, 0, NULL);
    return s_ts[at].s;
}

/* ── occlusion queries ─────────────────────────────────────────────────────
 * A query counts the draws of one pass: it begins with the first after rb_query_begin and ends with
 * rb_query_end, or with the pass. */
#define QUERIES 8192
static VkQueryPool s_qp;
static uint64_t s_q_mark[QUERIES];             /* the batch each was last in; 0: none, it counted nothing */
static uint32_t s_nq, s_q_on, s_q_open;        /* ids (index + 1): asked for; begun in the commands */

void rb_query_new(int n, uint32_t *ids)
{
    if (!s_qp) {
        VkQueryPoolCreateInfo ci = { VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO };
        ci.queryType = VK_QUERY_TYPE_OCCLUSION;
        ci.queryCount = QUERIES;
        vkd_ok(vkCreateQueryPool(g_vk.dev, &ci, NULL, &s_qp), "vkCreateQueryPool");
    }
    while (n-- > 0) *ids++ = s_qp && s_nq < QUERIES ? ++s_nq : 0;
}
void rb_query_begin(uint32_t id)
{
    if (!id || id > s_nq)
        return;
    vkd_wait(s_q_mark[id - 1], ~0ull);         /* its last use */
    vkResetQueryPool(g_vk.dev, s_qp, id - 1, 1);
    s_q_mark[id - 1] = 0;
    s_q_on = id;
}
void vk_query_break(void)
{
    if (s_q_open) {
        vkCmdEndQuery(vkd_cmd(), s_qp, s_q_open - 1);
        s_q_open = s_q_on = 0;
    }
}
void rb_query_end(void) { vk_query_break(); s_q_on = 0; }
void rb_query_result(uint32_t id, uint32_t *v)
{
    *v = 0;
    if (!id || id > s_nq || !s_q_mark[id - 1])
        return;
    vkd_wait(s_q_mark[id - 1], ~0ull);
    if (!g_vk.lost)
        vkGetQueryPoolResults(g_vk.dev, s_qp, id - 1, 1, sizeof *v, v, sizeof *v, VK_QUERY_RESULT_WAIT_BIT);
}

/* ── the draw ──────────────────────────────────────────────────────────── */
/* what the batch being recorded was last told */
static struct {
    uint64_t batch;
    VkPipeline vk;
    RbPipeDesc d;
    RbDynamic y;
    int vw, vh, sc[4];
    uint32_t ibuf;
    VkBuffer cval_buf;
    VkDeviceSize cval_off;
    float cval[16][4];
} s_c;
static uint32_t s_n_draw, s_n_skip;

static void dynamic_state(VkCommandBuffer cb, const RbPipeDesc *d, int all)
{
    const VkStencilFaceFlags both = VK_STENCIL_FACE_FRONT_AND_BACK;
    const RbPipeDesc *o = &s_c.d;
    const RbDynamic *y = &s_b.dyn;
#define DIFF(f) (all || d->f != o->f)
    if (DIFF(depth_test)) vkCmdSetDepthTestEnable(cb, d->depth_test);
    if (DIFF(depth_mask)) vkCmdSetDepthWriteEnable(cb, d->depth_mask);
    if (DIFF(depth_func)) vkCmdSetDepthCompareOp(cb, compare_op(d->depth_func));
    if (DIFF(stencil_test)) vkCmdSetStencilTestEnable(cb, d->stencil_test);
    if (DIFF(stencil_func) || DIFF(stencil_fail) || DIFF(stencil_zfail) || DIFF(stencil_zpass))
        vkCmdSetStencilOp(cb, both, stencil_op(d->stencil_fail), stencil_op(d->stencil_zpass),
                          stencil_op(d->stencil_zfail), compare_op(d->stencil_func));
    if (DIFF(stencil_mask)) vkCmdSetStencilCompareMask(cb, both, d->stencil_mask);
    if (DIFF(stencil_wmask)) vkCmdSetStencilWriteMask(cb, both, d->stencil_wmask);
    if (DIFF(cull) || DIFF(cull_face))
        vkCmdSetCullMode(cb, !d->cull ? VK_CULL_MODE_NONE : d->cull_face == 0x0404 ? VK_CULL_MODE_FRONT_BIT
                         : d->cull_face == 0x0408 ? VK_CULL_MODE_FRONT_AND_BACK : VK_CULL_MODE_BACK_BIT);
    /* rows run bottom-up here and Vulkan counts them top-down: the other way round */
    if (DIFF(front_face))
        vkCmdSetFrontFace(cb, d->front_face == 0x0900 ? VK_FRONT_FACE_COUNTER_CLOCKWISE : VK_FRONT_FACE_CLOCKWISE);
    if (DIFF(poly_offset)) vkCmdSetDepthBiasEnable(cb, d->poly_offset);
#undef DIFF
    if (all || y->poly_factor != s_c.y.poly_factor || y->poly_units != s_c.y.poly_units)
        vkCmdSetDepthBias(cb, y->poly_units, 0.0f, y->poly_factor);
    if (all || y->stencil_ref != s_c.y.stencil_ref) vkCmdSetStencilReference(cb, both, y->stencil_ref);
    if (all || memcmp(y->blend_color, s_c.y.blend_color, sizeof y->blend_color))
        vkCmdSetBlendConstants(cb, y->blend_color);
    s_c.d = *d;
    s_c.y = *y;
}

static void area(VkCommandBuffer cb, const VkPassArea *a, int all)
{
    int x0 = s_b.sc[0], y0 = s_b.sc[1], x1 = x0 + s_b.sc[2], y1 = y0 + s_b.sc[3], sc[4];
    if (all || s_c.vw != (int)a->w || s_c.vh != (int)a->h) {
        VkViewport v;
        v.x = v.y = 0.0f;
        v.width = (float)a->w; v.height = (float)a->h;
        v.minDepth = 0.0f; v.maxDepth = 1.0f;
        vkCmdSetViewport(cb, 0, 1, &v);
        s_c.vw = (int)a->w; s_c.vh = (int)a->h;
    }
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > (int)a->aw) x1 = (int)a->aw;
    if (y1 > (int)a->ah) y1 = (int)a->ah;
    if (x1 < x0) x1 = x0 = 0;
    if (y1 < y0) y1 = y0 = 0;
    sc[0] = x0; sc[1] = y0; sc[2] = x1 - x0; sc[3] = y1 - y0;
    if (all || memcmp(sc, s_c.sc, sizeof sc)) {
        VkRect2D r;
        r.offset.x = sc[0]; r.offset.y = sc[1];
        r.extent.width = (uint32_t)sc[2]; r.extent.height = (uint32_t)sc[3];
        vkCmdSetScissor(cb, 0, 1, &r);
        memcpy(s_c.sc, sc, sizeof sc);
    }
}

static int vertex_buffers(VkCommandBuffer cb, const RbLayoutDesc *d, int all)
{
    const VkBuf *v = vk_buffer(s_b.vbuf), *ix = vk_buffer(s_b.ibuf);
    VkBuffer b[16];
    VkDeviceSize off[16];
    uint32_t i;
    if (!v || !ix)
        return 0;
    if (all || memcmp(s_c.cval, s_b.cval, sizeof s_c.cval)) {
        uint8_t *at = vkd_staging(sizeof s_b.cval, &s_c.cval_buf, &s_c.cval_off);
        if (!at)
            return 0;
        memcpy(at, s_b.cval, sizeof s_b.cval);
        memcpy(s_c.cval, s_b.cval, sizeof s_c.cval);
    }
    for (i = 0; i < d->nstream; i++) { b[i] = v->buf; off[i] = (VkDeviceSize)s_b.off[i]; }
    b[i] = s_c.cval_buf; off[i] = s_c.cval_off;
    vkCmdBindVertexBuffers(cb, 0, d->nstream + 1, b, off);
    if (all || s_c.ibuf != s_b.ibuf) {
        vkCmdBindIndexBuffer(cb, ix->buf, 0, VK_INDEX_TYPE_UINT32);
        s_c.ibuf = s_b.ibuf;
    }
    return 1;
}

void rb_draw(uint32_t count, uint32_t first, int32_t base)
{
    const VkPipelineBindPoint gfx = VK_PIPELINE_BIND_POINT_GRAPHICS;
    VkPassArea a;
    VkCommandBuffer cb;
    VkPipeline vk;
    Pipe *p;
    int all, i;
    if (!s_b.pipe || s_b.pipe > PIPES || !s_b.layout || g_vk.lost)
        return;
    p = &s_pipe[s_b.pipe - 1];
    if (s_tex_work || s_b.tex_new) {           /* the textures ready to be read, before the pass */
        for (i = 0; i < RB_TS_N; i++) {
            Texture *x = slot_tex(i);
            if (x->i.layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
                continue;
            vk_pass_pause();
            vkd_use(&x->i, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                    VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
        }
        s_tex_work = 0;
    }
    if (!vk_pass_open(&a) || p->d.layout != s_b.layout || !(vk = pipeline_for(p, a.depth))) {
        s_n_skip++;
        return;
    }
    cb = vkd_cmd();
    all = s_c.batch != vkd_mark();             /* new commands: nothing is set */
    if (all || vk != s_c.vk)
        vkCmdBindPipeline(cb, gfx, vk);
    dynamic_state(cb, &p->d, all);
    area(cb, &a, all);
    if ((all || s_b.vtx_new) && !vertex_buffers(cb, &s_lay[s_b.layout - 1].d, all)) {
        s_n_skip++;
        s_c.batch = 0;
        return;
    }
    if (all || s_b.cb_new) {
        uint32_t off[RB_CB_N];
        VkDescriptorSet s = const_set(off);
        if (s) vkCmdBindDescriptorSets(cb, gfx, s_pl, 0, 1, &s, RB_CB_N, off);
    }
    if (all || s_b.tex_new) {
        VkDescriptorSet s = tex_set();
        if (s) vkCmdBindDescriptorSets(cb, gfx, s_pl, 1, 1, &s, 0, NULL);
    }
    s_b.vtx_new = s_b.cb_new = s_b.tex_new = 0;
    s_c.vk = vk;
    s_c.batch = vkd_mark();
    if (s_q_on && !s_q_open) {
        vkCmdBeginQuery(cb, s_qp, s_q_on - 1, g_vk.has.occlusionQueryPrecise ? VK_QUERY_CONTROL_PRECISE_BIT : 0);
        s_q_open = s_q_on;
        s_q_mark[s_q_on - 1] = s_c.batch;
    }
    vkCmdDrawIndexed(cb, count, 1, first, base, 0);
    s_n_draw++;
}

void vk_draw_stats(char *b, size_t n)
{
    const double ms = 1000.0 / (double)SDL_GetPerformanceFrequency();
    snprintf(b, n, "%u draws (%u skipped), %u textures, %u texture sets, %u pipelines (%u made, %.1f ms, the longest %.1f)",
             s_n_draw, s_n_skip, s_ntex, s_nts, s_vps, s_made, (double)s_made_tm * ms, (double)s_made_max * ms);
    s_n_draw = s_n_skip = s_made = 0;
    s_made_tm = s_made_max = 0;
}
