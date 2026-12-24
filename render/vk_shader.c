/* vk_shader.c: the Vulkan backend's programs: GLSL made into SPIR-V (vk_glsl.cpp) once and kept on
 * disk (shader_cache, by a hash of the sources and what they depend on), then shader modules. */
#define RB_BACKEND_PREFIX(n) rbvk_##n
#include "backend_names.h"
#include "backend.h"
#include "vk.h"
#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(_WIN32)
#include <windows.h>
#else
#include <sys/stat.h>
#endif

/* Handles are numbers never given out again, so a pipeline can't be taken for another program's. */
enum { SOURCES, MAKING, MADE, FAILED };
typedef struct { VkdProgram m; int state; uint32_t like; char *vsrc, *fsrc, *defs, path[48]; } Program;
static Program **s_pr;
static uint32_t s_npr, s_pr_cap;
static SDL_mutex *s_lock;                  /* s_pr and each program's state */
static SDL_cond *s_done;
static const char *(*s_defs)(void);
static int (*s_salt)(const char **out, int max);
static unsigned s_hits, s_misses;
static uint64_t s_tm_build, s_tm_load;

void rb_shader_options(const char *(*defs)(void), int (*salt)(const char **out, int max)) { s_defs = defs; s_salt = salt; }

int vk_shader_cache_on(void)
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
static void cache_path(char *b, size_t n, const char *vsrc, const char *fsrc, const char *defs)
{
    uint64_t h = fnv64(0xCBF29CE484222325ull, "spirv 1");
    const char *salt[16];
    int k, ns = s_salt ? s_salt(salt, 16) : 0;
    h = fnv64(h, vsrc);
    h = fnv64(h, fsrc);
    h = fnv64(h, defs);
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

static char *copy_of(const char *s) { char *p = (char *)malloc(strlen(s) + 1); return p ? strcpy(p, s) : NULL; }

/* only noted: what draws with it makes it (vk_program_ready) */
uint32_t rb_program_build(const char *vsrc, const char *fsrc, uint32_t like)
{
    const char *defs = s_defs ? s_defs() : NULL;
    Program *p = (Program *)calloc(1, sizeof *p);
    uint32_t id = 0;
    if (!s_lock) { s_lock = SDL_CreateMutex(); s_done = SDL_CreateCond(); }
    if (!p)
        return 0;
    p->like = like;
    p->vsrc = copy_of(vsrc); p->fsrc = copy_of(fsrc); p->defs = copy_of(defs ? defs : "");
    if (vk_shader_cache_on() && p->defs) cache_path(p->path, sizeof p->path, vsrc, fsrc, p->defs);
    SDL_LockMutex(s_lock);
    if (s_npr == s_pr_cap) {
        uint32_t cap = s_pr_cap ? s_pr_cap * 2 : 1024;
        Program **q = (Program **)realloc(s_pr, cap * sizeof *q);
        if (q) { s_pr = q; s_pr_cap = cap; }
    }
    if (p->vsrc && p->fsrc && p->defs && s_npr < s_pr_cap) {
        s_pr[s_npr] = p;
        id = ++s_npr;
    }
    SDL_UnlockMutex(s_lock);
    if (!id) { free(p->vsrc); free(p->fsrc); free(p->defs); free(p); }
    return id;
}

static Program *program_of(uint32_t id)
{
    Program *p;
    SDL_LockMutex(s_lock);
    p = id && id <= s_npr ? s_pr[id - 1] : NULL;
    SDL_UnlockMutex(s_lock);
    return p;
}

uint32_t vk_program_like(uint32_t id) { const Program *p = program_of(id); return p ? p->like : 0; }

const VkdProgram *vk_program_ready(uint32_t id)
{
    Program *p = program_of(id);
    uint32_t *code[2], words[2];
    uint64_t t0;
    int ok, hit;
    if (!p)
        return NULL;
    SDL_LockMutex(s_lock);
    while (p->state == MAKING)
        SDL_CondWait(s_done, s_lock);
    ok = p->state == MADE;
    if (p->state != SOURCES) {
        SDL_UnlockMutex(s_lock);
        return ok ? &p->m : NULL;
    }
    p->state = MAKING;
    SDL_UnlockMutex(s_lock);
    t0 = SDL_GetPerformanceCounter();
    hit = ok = p->path[0] && cache_load(p->path, code, words);
    if (!ok && (ok = vkg_spirv(p->vsrc, p->fsrc, p->defs, 0, code, words)) && p->path[0])
        cache_save(p->path, code, words);
    if (ok) {
        p->m.vs = vkd_module(code[0], words[0]);
        p->m.fs = vkd_module(code[1], words[1]);
        free(code[0]); free(code[1]);
        ok = p->m.vs && p->m.fs;
    }
    t0 = SDL_GetPerformanceCounter() - t0;
    SDL_LockMutex(s_lock);
    if (hit) { s_hits++; s_tm_load += t0; }
    else { s_misses++; s_tm_build += t0; }
    free(p->vsrc); free(p->fsrc); free(p->defs);
    p->vsrc = p->fsrc = p->defs = NULL;
    p->state = ok ? MADE : FAILED;
    SDL_CondBroadcast(s_done);
    SDL_UnlockMutex(s_lock);
    return ok ? &p->m : NULL;
}

void rb_program_delete(uint32_t id)
{
    Program *p = program_of(id);
    if (!p)
        return;
    vk_pipelines_forget(id);                   /* (none is being made with it after this) */
    SDL_LockMutex(s_lock);
    s_pr[id - 1] = NULL;
    SDL_UnlockMutex(s_lock);
    if (p->m.vs) vkDestroyShaderModule(g_vk.dev, p->m.vs, NULL);          /* (its pipelines don't need them) */
    if (p->m.fs) vkDestroyShaderModule(g_vk.dev, p->m.fs, NULL);
    free(p->vsrc); free(p->fsrc); free(p->defs);
    free(p);
}

void rb_program_stats(unsigned *hits, unsigned *misses, uint64_t *ticks) { *hits = s_hits; *misses = s_misses; *ticks = s_tm_build; }
void rb_program_load_ticks(uint64_t *ticks) { *ticks = s_tm_load; }
