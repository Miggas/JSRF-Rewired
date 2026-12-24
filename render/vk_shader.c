/* vk_shader.c: the Vulkan backend's programs: GLSL made into SPIR-V (vk_glsl.cpp) once and kept on
 * disk (shader_cache, by a hash of the sources and what they depend on), then shader modules. */
#define RB_BACKEND_PREFIX(n) rbvk_##n
#include "backend_names.h"
#include "backend.h"
#include "vk.h"
#include "timing.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(_WIN32)
#include <windows.h>
#else
#include <sys/stat.h>
#endif

/* Handles are numbers never given out again, so a pipeline can't be taken for another program's. */
static VkdProgram *s_pr;
static uint32_t s_npr, s_pr_cap;
static const char *(*s_defs)(void);
static int (*s_salt)(const char **out, int max);
static unsigned s_hits, s_misses;
static uint64_t s_tm_build, s_tm_load;

const VkdProgram *vk_program(uint32_t id) { return id && id <= s_npr && s_pr[id - 1].vs ? &s_pr[id - 1] : NULL; }

void rb_shader_options(const char *(*defs)(void), int (*salt)(const char **out, int max)) { s_defs = defs; s_salt = salt; }

int rb_shader_cache_on(void)
{
    static int on = -1;
    if (on < 0) {
        on = !getenv("RECOMP_GL_NO_SHADER_CACHE");
#if defined(_WIN32)
        if (on) CreateDirectoryA("shader_cache", NULL);
#else
        if (on) mkdir("shader_cache", 0755);
#endif
        VK_LOG("shader cache %s\n", on ? "on (shader_cache)" : "off (RECOMP_GL_NO_SHADER_CACHE)");
    }
    return on;
}

static uint64_t fnv64(uint64_t h, const char *p)
{
    while (*p) h = (h ^ (uint8_t)*p++) * 0x100000001B3ull;
    return (h ^ 0xFF) * 0x100000001B3ull;      /* where one ends and the next begins */
}

/* "spirv 1": raised when vk_glsl.cpp makes something else of the same sources */
void rb_shader_cache_path(char *b, size_t n, const char *vsrc, const char *fsrc)
{
    uint64_t h = fnv64(0xCBF29CE484222325ull, "spirv 1");
    const char *salt[16];
    int k, ns = s_salt ? s_salt(salt, 16) : 0;
    const char *defs = s_defs ? s_defs() : NULL;
    h = fnv64(h, vsrc);
    h = fnv64(h, fsrc);
    h = fnv64(h, defs ? defs : "");
    for (k = 0; k < ns; k++) h = fnv64(h, salt[k]);
    snprintf(b, n, "shader_cache/%016llx.spv", (unsigned long long)h);
}

#define SPV_MAGIC 0x07230203u
static int cache_load(const char *path, uint32_t *code[2], uint32_t words[2])
{
    FILE *f = fopen(path, "rb");
    int i, ok;
    code[0] = code[1] = NULL;
    if (!f)
        return 0;
    ok = fread(words, 4, 2, f) == 2;
    for (i = 0; i < 2 && ok; i++)
        ok = words[i] > 5 && words[i] < (16u << 20) && (code[i] = (uint32_t *)malloc(words[i] * 4u)) != NULL
             && fread(code[i], 4, words[i], f) == words[i] && code[i][0] == SPV_MAGIC;
    fclose(f);
    if (!ok) {
        free(code[0]); free(code[1]);
        code[0] = code[1] = NULL;
    }
    return ok;
}

static void cache_save(const char *path, uint32_t *const code[2], const uint32_t words[2])
{
    FILE *f = fopen(path, "wb");
    int ok;
    if (!f)
        return;
    ok = fwrite(words, 4, 2, f) == 2 && fwrite(code[0], 4, words[0], f) == words[0]
         && fwrite(code[1], 4, words[1], f) == words[1];
    ok &= fclose(f) == 0;
    if (!ok) remove(path);
}

static VkShaderModule module(const uint32_t *code, uint32_t words)
{
    VkShaderModuleCreateInfo ci = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
    VkShaderModule m = VK_NULL_HANDLE;
    ci.codeSize = words * 4u;
    ci.pCode = code;
    return vkd_ok(vkCreateShaderModule(g_vk.dev, &ci, NULL, &m), "vkCreateShaderModule") ? m : VK_NULL_HANDLE;
}

uint32_t rb_program_build(const char *vsrc, const char *fsrc)
{
    const uint64_t t0 = TM_NOW();
    uint32_t *code[2], words[2];
    VkdProgram p;
    char path[64];
    const int cache = rb_shader_cache_on();
    if (cache) rb_shader_cache_path(path, sizeof path, vsrc, fsrc);
    if (cache && cache_load(path, code, words)) {
        s_hits++;
        s_tm_load += TM_NOW() - t0;
    } else {
        if (!vkg_spirv(vsrc, fsrc, s_defs ? s_defs() : NULL, code, words))
            return 0;
        if (cache) cache_save(path, code, words);
        s_misses++;
        s_tm_build += TM_NOW() - t0;
    }
    p.vs = module(code[0], words[0]);
    p.fs = module(code[1], words[1]);
    free(code[0]); free(code[1]);
    if (s_npr == s_pr_cap) {
        uint32_t cap = s_pr_cap ? s_pr_cap * 2 : 256;
        VkdProgram *q = (VkdProgram *)realloc(s_pr, cap * sizeof *q);
        if (q) { s_pr = q; s_pr_cap = cap; }
    }
    if (!p.vs || !p.fs || s_npr == s_pr_cap) {
        if (p.vs) vkDestroyShaderModule(g_vk.dev, p.vs, NULL);
        if (p.fs) vkDestroyShaderModule(g_vk.dev, p.fs, NULL);
        return 0;
    }
    s_pr[s_npr] = p;
    return ++s_npr;
}

void rb_program_delete(uint32_t id)
{
    const VkdProgram *p = vk_program(id);
    if (!p)
        return;
    vk_pipelines_forget(id);
    vkDestroyShaderModule(g_vk.dev, p->vs, NULL);          /* (its pipelines don't need them) */
    vkDestroyShaderModule(g_vk.dev, p->fs, NULL);
    s_pr[id - 1].vs = s_pr[id - 1].fs = VK_NULL_HANDLE;
}

/* no building in the background yet (step 6): the caller builds at once */
uint32_t rb_program_build_async(const char *vsrc, const char *fsrc, uint32_t like) { (void)vsrc; (void)fsrc; (void)like; return 0; }
int  rb_program_ready(uint32_t *id) { (void)id; return 1; }
void rb_pipes_ahead(unsigned *made, unsigned *total) { *made = *total = 0; }
void rb_program_slots(uint32_t prog) { (void)prog; }       /* in the SPIR-V */
void rb_program_stats(unsigned *hits, unsigned *misses, uint64_t *ticks) { *hits = s_hits; *misses = s_misses; *ticks = s_tm_build; }
void rb_program_load_ticks(uint64_t *ticks) { *ticks = s_tm_load; }
