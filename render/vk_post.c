/* vk_post.c: what the Vulkan backend does to a whole picture (post_glsl.h's shaders): a picture into
 * a multisampled target, the boost effect, anti-aliasing on the way to the window, and our menus
 * over the frame shown. Each is a draw of its own, outside the game's passes. */
#define RB_BACKEND_PREFIX(n) rbvk_##n
#include "backend_names.h"
#include "backend.h"
#include "vk.h"
#include "present_options.h"
#include "post_glsl.h"
#include <stdlib.h>
#include <string.h>

double xbox_PresentAspect(void);           /* window.c: the shape the picture is shown in */

enum { P_COPY, P_BOOST, P_FXAA, P_EDGES, P_WEIGHTS, P_BLEND, P_MENUS, P_N };
#define PUSH_BYTES 32
#define TEXTURES 3
typedef struct {
    int state;                             /* 0 not built, 1 ready, -1 failed */
    VkShaderModule vs, fs;
    struct { VkFormat fmt; uint32_t samples; VkPipeline p; } pipe[8];
    int npipe;
} Post;
static Post s_post[P_N];
static VkDescriptorSetLayout s_dl;
static VkPipelineLayout s_pl;
static VkSampler s_linear;

/* ── programs and pipelines ────────────────────────────────────────────── */

static char *smaa_source(const char *preset, int fragment, const char *body)
{
    size_t n = 512 + strlen(body), k;
    int i;
    char *b;
    for (i = 0; i < SMAA_GLSL_LINES; i++) n += strlen(SMAA_GLSL_SRC[i]);
    if (!(b = (char *)malloc(n)))
        return NULL;
    smaa_head(b, n, preset, fragment);
    k = strlen(b);
    for (i = 0; i < SMAA_GLSL_LINES; i++) { size_t l = strlen(SMAA_GLSL_SRC[i]); memcpy(b + k, SMAA_GLSL_SRC[i], l); k += l; }
    strcpy(b + k, body);
    return b;
}

static int build(Post *p, const char *vs, const char *fs)
{
    uint32_t *code[2], words[2];
    p->state = -1;
    if (!vs || !fs || !vkg_spirv(vs, fs, NULL, 1, code, words))
        return 0;
    p->vs = vkd_module(code[0], words[0]);
    p->fs = vkd_module(code[1], words[1]);
    free(code[0]); free(code[1]);
    if (!p->vs || !p->fs)
        return 0;
    p->state = 1;
    return 1;
}

static int common(void)
{
    static int state;
    VkDescriptorSetLayoutBinding b[TEXTURES];
    VkDescriptorSetLayoutCreateInfo di = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
    VkPushConstantRange pr = { VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, PUSH_BYTES };
    VkPipelineLayoutCreateInfo li = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
    VkSamplerCreateInfo si = { VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
    uint32_t i;
    if (state)
        return state > 0;
    memset(b, 0, sizeof b);
    for (i = 0; i < TEXTURES; i++) {
        b[i].binding = i;
        b[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        b[i].descriptorCount = 1;
        b[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    di.bindingCount = TEXTURES; di.pBindings = b;
    si.magFilter = si.minFilter = VK_FILTER_LINEAR;
    si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    si.maxLod = VK_LOD_CLAMP_NONE;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    li.setLayoutCount = 1; li.pSetLayouts = &s_dl;
    li.pushConstantRangeCount = 1; li.pPushConstantRanges = &pr;
    state = vkd_ok(vkCreateDescriptorSetLayout(g_vk.dev, &di, NULL, &s_dl), "vkCreateDescriptorSetLayout")
            && vkd_ok(vkCreatePipelineLayout(g_vk.dev, &li, NULL, &s_pl), "vkCreatePipelineLayout")
            && vkd_ok(vkCreateSampler(g_vk.dev, &si, NULL, &s_linear), "vkCreateSampler") ? 1 : -1;
    return state > 0;
}

/* the program for a target of that format and sample count */
static VkPipeline pipeline(int which, VkFormat fmt, uint32_t samples)
{
    static const VkDynamicState dyn[] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    static const VkVertexInputBindingDescription vb = { 0, sizeof(RbOvVert), VK_VERTEX_INPUT_RATE_VERTEX };
    static const VkVertexInputAttributeDescription va[] = { { 0, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(RbOvVert, x) },
        { 1, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(RbOvVert, r) }, { 2, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(RbOvVert, u) } };
    Post *p = &s_post[which];
    VkPipelineShaderStageCreateInfo st[2];
    VkPipelineVertexInputStateCreateInfo vi = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
    VkPipelineInputAssemblyStateCreateInfo ia = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
    VkPipelineViewportStateCreateInfo vp = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
    VkPipelineRasterizationStateCreateInfo rs = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
    VkPipelineMultisampleStateCreateInfo ms = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
    VkPipelineColorBlendAttachmentState at;
    VkPipelineColorBlendStateCreateInfo cb = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
    VkPipelineDynamicStateCreateInfo dy = { VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
    VkPipelineRenderingCreateInfo ri = { VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO };
    VkGraphicsPipelineCreateInfo ci = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
    VkPipeline r = VK_NULL_HANDLE;
    int i;
    for (i = 0; i < p->npipe; i++)
        if (p->pipe[i].fmt == fmt && p->pipe[i].samples == samples)
            return p->pipe[i].p;
    if (p->state != 1 || p->npipe == 8)
        return VK_NULL_HANDLE;
    memset(st, 0, sizeof st);
    st[0].sType = st[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    st[0].stage = VK_SHADER_STAGE_VERTEX_BIT; st[0].module = p->vs;
    st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT; st[1].module = p->fs;
    st[0].pName = st[1].pName = "main";
    memset(&at, 0, sizeof at);
    at.colorWriteMask = 15;
    if (which == P_MENUS) {
        vi.vertexBindingDescriptionCount = 1; vi.pVertexBindingDescriptions = &vb;
        vi.vertexAttributeDescriptionCount = 3; vi.pVertexAttributeDescriptions = va;
        at.blendEnable = VK_TRUE;
        at.srcColorBlendFactor = at.srcAlphaBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        at.dstColorBlendFactor = at.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    }
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    vp.viewportCount = vp.scissorCount = 1;
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.lineWidth = 1.0f;
    ms.rasterizationSamples = (VkSampleCountFlagBits)samples;
    cb.attachmentCount = 1; cb.pAttachments = &at;
    dy.dynamicStateCount = 2; dy.pDynamicStates = dyn;
    ri.colorAttachmentCount = 1; ri.pColorAttachmentFormats = &fmt;
    ci.pNext = &ri;
    ci.stageCount = 2; ci.pStages = st;
    ci.pVertexInputState = &vi; ci.pInputAssemblyState = &ia; ci.pViewportState = &vp;
    ci.pRasterizationState = &rs; ci.pMultisampleState = &ms;
    ci.pColorBlendState = &cb; ci.pDynamicState = &dy;
    ci.layout = s_pl;
    if (!vkd_ok(vkCreateGraphicsPipelines(g_vk.dev, VK_NULL_HANDLE, 1, &ci, NULL, &r), "vkCreateGraphicsPipelines"))
        r = VK_NULL_HANDLE;
    p->pipe[p->npipe].fmt = fmt; p->pipe[p->npipe].samples = samples; p->pipe[p->npipe++].p = r;
    return r;
}

/* the set for up to three images (the rest of its places: the first again), kept; an image made
 * anew has another serial. When all are taken they are given up together. */
#define SETS 64
static VkDescriptorSet set_for(VkImg *const from[TEXTURES])
{
    static VkDescriptorPool pool;
    static struct { uint32_t k[TEXTURES]; VkDescriptorSet s; } sets[SETS];
    static uint32_t n;
    VkDescriptorSetAllocateInfo ai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
    VkDescriptorImageInfo ii[TEXTURES];
    VkWriteDescriptorSet w[TEXTURES];
    uint32_t k[TEXTURES], i;
    for (i = 0; i < TEXTURES; i++) k[i] = (from[i] ? from[i] : from[0])->serial;
    for (i = 0; i < n; i++)
        if (!memcmp(sets[i].k, k, sizeof k))
            return sets[i].s;
    if (!pool || n == SETS) {
        VkDescriptorPoolSize ps = { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, SETS * TEXTURES };
        VkDescriptorPoolCreateInfo pi = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
        if (pool) vkd_gone_pool(pool);
        pool = VK_NULL_HANDLE;
        n = 0;
        pi.maxSets = SETS; pi.poolSizeCount = 1; pi.pPoolSizes = &ps;
        if (!vkd_ok(vkCreateDescriptorPool(g_vk.dev, &pi, NULL, &pool), "vkCreateDescriptorPool"))
            return VK_NULL_HANDLE;
    }
    ai.descriptorPool = pool; ai.descriptorSetCount = 1; ai.pSetLayouts = &s_dl;
    if (!vkd_ok(vkAllocateDescriptorSets(g_vk.dev, &ai, &sets[n].s), "vkAllocateDescriptorSets"))
        return VK_NULL_HANDLE;
    memset(w, 0, sizeof w);
    for (i = 0; i < TEXTURES; i++) {
        ii[i].sampler = s_linear;
        ii[i].imageView = (from[i] ? from[i] : from[0])->view;
        ii[i].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[i].dstSet = sets[n].s;
        w[i].dstBinding = i;
        w[i].descriptorCount = 1;
        w[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        w[i].pImageInfo = &ii[i];
    }
    vkUpdateDescriptorSets(g_vk.dev, TEXTURES, w, 0, NULL);
    memcpy(sets[n].k, k, sizeof k);
    return sets[n++].s;
}

/* ── a draw over a whole picture ───────────────────────────────────────── */

static void begin(VkImageView view, uint32_t w, uint32_t h, VkAttachmentLoadOp load)
{
    VkRenderingAttachmentInfo c = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
    VkRenderingInfo ri = { VK_STRUCTURE_TYPE_RENDERING_INFO };
    VkViewport v = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f };
    c.imageView = view;
    c.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    c.loadOp = load;
    c.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    ri.renderArea.extent.width = w; ri.renderArea.extent.height = h;
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1; ri.pColorAttachments = &c;
    v.width = (float)w; v.height = (float)h;
    vkCmdBeginRendering(vkd_cmd(), &ri);
    vkCmdSetViewport(vkd_cmd(), 0, 1, &v);
    vkCmdSetScissor(vkd_cmd(), 0, 1, &ri.renderArea);
}

static void set_up(VkPipeline p, VkDescriptorSet s, const void *push, uint32_t bytes)
{
    const VkCommandBuffer cb = vkd_cmd();
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, s_pl, 0, 1, &s, 0, NULL);
    if (bytes)
        vkCmdPushConstants(cb, s_pl, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, bytes, push);
    vk_draw_lost();                            /* the game's draws set theirs again */
}

static int post(int which, VkImg *to, VkImg *a, VkImg *b, VkImg *c, const void *push, uint32_t bytes)
{
    VkImg *const from[TEXTURES] = { a, b, c };
    const VkPipeline p = pipeline(which, to->fmt, to->samples);
    const VkDescriptorSet s = p ? set_for(from) : VK_NULL_HANDLE;
    int i;
    if (!s)
        return 0;
    vk_pass_end();
    for (i = 0; i < TEXTURES; i++)
        if (from[i])
            vkd_use(from[i], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                    VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    vkd_use(to, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    begin(to->view, to->w, to->h, VK_ATTACHMENT_LOAD_OP_CLEAR);       /* (SMAA leaves pixels out: 0) */
    set_up(p, s, push, bytes);
    vkCmdDraw(vkd_cmd(), 3, 1, 0, 0);
    vkCmdEndRendering(vkd_cmd());
    return 1;
}

int vk_post_copy(VkImg *from, VkImg *to)
{
    return common() && (s_post[P_COPY].state || build(&s_post[P_COPY], FXAA_VS, MS_UP_FS))
           && post(P_COPY, to, from, NULL, NULL, NULL, 0);
}

int vk_post_boost(VkImg *from, VkImg *to, float strength, float t, float cx, float cy)
{
    const float k[5] = { strength, t, cx, cy, (float)xbox_PresentAspect() };   /* BOOST_FS's uniforms */
    return common() && (s_post[P_BOOST].state || build(&s_post[P_BOOST], FXAA_VS, BOOST_FS))
           && post(P_BOOST, to, from, NULL, NULL, k, sizeof k);
}

/* ── anti-aliasing ─────────────────────────────────────────────────────── */

int vk_scratch(VkImg *i, VkFormat fmt, uint32_t w, uint32_t h)
{
    if (i->img && i->w == w && i->h == h)
        return 1;
    vkd_img_free(i);
    return vkd_img(i, fmt, w, h, 1, 1, 0, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT
                   | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
}

static int aa_build(int mode, VkImg *area, VkImg *search)
{
    static const char *const presets[] = { "", "", "LOW", "MEDIUM", "HIGH", "ULTRA" };
    const char *const vs[3] = { SMAA_EDGE_VS, SMAA_WGT_VS, SMAA_NB_VS }, *const fs[3] = { SMAA_EDGE_FS, SMAA_WGT_FS, SMAA_NB_FS };
    const VkImageUsageFlags use = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    int i, k, ok = 1;
    if (mode == AA_FXAA)
        return s_post[P_FXAA].state ? s_post[P_FXAA].state > 0 : build(&s_post[P_FXAA], FXAA_VS, FXAA_FS);
    for (i = 0; i < 3; i++) {                  /* another preset is other programs */
        Post *p = &s_post[P_EDGES + i];
        char *v = smaa_source(presets[mode], 0, vs[i]), *f = smaa_source(presets[mode], 1, fs[i]);
        for (k = 0; k < p->npipe; k++)
            if (p->pipe[k].p) vkd_gone_pipeline(p->pipe[k].p);
        if (p->vs) vkDestroyShaderModule(g_vk.dev, p->vs, NULL);
        if (p->fs) vkDestroyShaderModule(g_vk.dev, p->fs, NULL);
        memset(p, 0, sizeof *p);
        ok &= build(p, v, f);
        free(v); free(f);
    }
    if (ok && !area->img)
        ok = vkd_img(area, VK_FORMAT_R8G8_UNORM, AREATEX_WIDTH, AREATEX_HEIGHT, 1, 1, 0, use)
             && vkd_img_fill(area, 0, 0, areaTexBytes, AREATEX_WIDTH * AREATEX_HEIGHT * 2)
             && vkd_img(search, VK_FORMAT_R8_UNORM, SEARCHTEX_WIDTH, SEARCHTEX_HEIGHT, 1, 1, 0, use)
             && vkd_img_fill(search, 0, 0, searchTexBytes, SEARCHTEX_WIDTH * SEARCHTEX_HEIGHT);
    return ok;
}

VkImg *vk_post_aa(VkImg *in)
{
    static VkImg area, search, over, edges, weights, out;
    static int mode, ready;                    /* the setting it was last set up for */
    const int want = present_aa();
    float m[4];
    if (want == AA_OFF || !common())
        return in;
    vk_pass_end();
    if (want != mode) {
        mode = want;
        ready = aa_build(want, &area, &search);
        if (!ready) VK_LOG("anti-aliasing can't be set up: off\n");
    }
    m[0] = 1.0f / (float)in->w; m[1] = 1.0f / (float)in->h; m[2] = (float)in->w; m[3] = (float)in->h;
    if (!ready || !vk_scratch(&out, in->fmt, in->w, in->h))
        return in;
    if (want == AA_FXAA)
        return post(P_FXAA, &out, in, NULL, NULL, m, 8) ? &out : in;
    /* SMAA is written for row 0 at the top: it works on the picture turned over, and its last pass
     * turns it back */
    if (!vk_scratch(&over, in->fmt, in->w, in->h) || !vk_scratch(&edges, VK_FORMAT_R8G8_UNORM, in->w, in->h)
            || !vk_scratch(&weights, VK_FORMAT_R8G8B8A8_UNORM, in->w, in->h))
        return in;
    vkd_blit(in, &over, 1);
    if (post(P_EDGES, &edges, &over, NULL, NULL, m, sizeof m)
            && post(P_WEIGHTS, &weights, &edges, &area, &search, m, sizeof m)
            && post(P_BLEND, &out, &over, &weights, NULL, m, sizeof m))
        return &out;
    return in;
}

/* ── our menus over the frame ──────────────────────────────────────────── */
static void (*s_menus)(int cw, int ch, int flip);
static VkImg s_font;
static struct { VkImageView view; VkFormat fmt; int w, h, open; } s_show;

void rb_set_overlay(void (*fn)(int cw, int ch, int flip)) { s_menus = fn; }

int rb_overlay_init(const unsigned char *atlas, int w, int h)
{
    static const unsigned char blank[1] = { 255 };
    uint32_t levels = 1;
    if (!common() || !build(&s_post[P_MENUS], OV_VS, OV_FS))
        return 0;
    if (!atlas) { atlas = blank; w = h = 1; }
    while (w >> levels || h >> levels) levels++;
    if (!vkd_img(&s_font, VK_FORMAT_R8_UNORM, (uint32_t)w, (uint32_t)h, levels, 1, 0,
                 VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT)
            || !vkd_img_fill(&s_font, 0, 0, atlas, (VkDeviceSize)w * (VkDeviceSize)h))
        return 0;
    vkd_img_mips(&s_font);
    vkd_use(&s_font, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    return 1;
}

/* (called back from vk_post_menus) */
void rb_overlay_draw(const RbOvVert *v, int n, int cw, int ch, int flip, int font)
{
    VkImg *const from[TEXTURES] = { &s_font, NULL, NULL };
    const float vp[3] = { (float)cw, (float)ch, flip ? -1.0f : 1.0f };
    VkPipeline p;
    VkDescriptorSet s;
    VkBuffer buf;
    VkDeviceSize off;
    uint8_t *at;
    (void)font;
    if (n <= 0 || !s_show.view || !(p = pipeline(P_MENUS, s_show.fmt, 1)) || !(s = set_for(from))
            || !(at = vkd_staging((VkDeviceSize)n * sizeof *v, &buf, &off)))
        return;
    memcpy(at, v, (size_t)n * sizeof *v);
    if (!s_show.open) {
        begin(s_show.view, (uint32_t)s_show.w, (uint32_t)s_show.h, VK_ATTACHMENT_LOAD_OP_LOAD);
        s_show.open = 1;
    }
    set_up(p, s, vp, sizeof vp);
    vkCmdBindVertexBuffers(vkd_cmd(), 0, 1, &buf, &off);
    vkCmdDraw(vkd_cmd(), (uint32_t)n, 1, 0, 0);
}

void vk_post_menus(VkImageView view, VkFormat fmt, int w, int h)
{
    if (!s_menus)
        return;
    s_show.view = view; s_show.fmt = fmt; s_show.w = w; s_show.h = h; s_show.open = 0;
    s_menus(w, h, 1);                          /* the window's row 0 is the top */
    if (s_show.open)
        vkCmdEndRendering(vkd_cmd());
    s_show.view = VK_NULL_HANDLE;
}
