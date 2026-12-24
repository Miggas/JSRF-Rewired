/* setups.c: see setups.h. */
#include "setups.h"
#include "setup_list.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FILE_NAME "shader_cache/setups.bin"
#define WORDS (sizeof(Setup) / 4)
/* the file: its name, version and the size of a setup, then setups. Another version's is left behind */
typedef struct { char magic[8]; uint32_t version, bytes; } Head;
static const Head HEAD = { "JSRFSET", SETUP_LIST_VERSION, sizeof(Setup) };

static Setup *s_all;
static unsigned s_n, s_cap, s_shipped;
static uint32_t *s_at, s_atn;                  /* where each is, by hash: index + 1 */
static int s_read;

static uint32_t hash_of(const Setup *s)
{
    const uint32_t *w = (const uint32_t *)s;
    uint32_t h = 2166136261u;
    size_t i;
    for (i = 0; i < WORDS; i++) h = (h ^ w[i]) * 16777619u ^ h >> 15;
    return h;
}

/* 1 when it wasn't known (and is now) */
static int add(const Setup *s)
{
    uint32_t i;
    if (s_n * 2 >= s_atn) {                    /* more room, everything put in again */
        const uint32_t n = s_atn ? s_atn * 2 : 4096;
        uint32_t *at = (uint32_t *)calloc(n, sizeof *at);
        unsigned k;
        if (!at) return 0;
        for (k = 0; k < s_n; k++) {
            for (i = hash_of(&s_all[k]) & (n - 1); at[i]; i = (i + 1) & (n - 1)) {}
            at[i] = k + 1;
        }
        free(s_at);
        s_at = at; s_atn = n;
    }
    for (i = hash_of(s) & (s_atn - 1); s_at[i]; i = (i + 1) & (s_atn - 1))
        if (!memcmp(&s_all[s_at[i] - 1], s, sizeof *s))
            return 0;
    if (s_n == s_cap) {
        const unsigned cap = s_cap ? s_cap * 2 : 1024;
        Setup *p = (Setup *)realloc(s_all, cap * sizeof *p);
        if (!p) return 0;
        s_all = p; s_cap = cap;
    }
    s_all[s_n] = *s;
    s_at[i] = ++s_n;
    return 1;
}

static void read_all(void)
{
    const uint32_t *w = SETUP_LIST;
    Setup s;
    FILE *f;
    Head h;
    unsigned i;
    if (s_read)
        return;
    s_read = 1;
    memset(&s, 0, sizeof s);
    for (i = 0; i < SETUP_LIST_COUNT; i++) {
        uint32_t n = *w++;
        for (; n; n--, w += 2) if (w[0] < WORDS) ((uint32_t *)&s)[w[0]] = w[1];
        add(&s);
    }
    s_shipped = s_n;
    f = fopen(FILE_NAME, "rb");
    if (f) {
        if (fread(&h, sizeof h, 1, f) == 1 && !memcmp(&h, &HEAD, sizeof h))
            while (fread(&s, sizeof s, 1, f) == 1)
                if (s.layout.nattr <= 16 && s.layout.nstream <= 16) add(&s);
        fclose(f);
    }
    fprintf(stderr, "[SETUPS] known: %u from the program's list, %u more from earlier runs\n", s_shipped, s_n - s_shipped);
}

unsigned setups_count(void) { read_all(); return s_n; }
const Setup *setups_at(unsigned i) { return &s_all[i]; }

int setups_note(const Setup *s)
{
    static FILE *f;
    static int failed;
    Head h;
    read_all();
    if (!add(s))
        return 0;
    if (!f && !failed) {
        FILE *was = fopen(FILE_NAME, "rb");
        const int ours = was && fread(&h, sizeof h, 1, was) == 1 && !memcmp(&h, &HEAD, sizeof h);
        if (was) fclose(was);
        f = fopen(FILE_NAME, ours ? "ab" : "wb");
        if (f && !ours) fwrite(&HEAD, sizeof HEAD, 1, f);
        failed = !f;                           /* (no shader_cache folder: nothing is kept) */
    }
    if (f) {
        fwrite(s, sizeof *s, 1, f);
        fflush(f);
    }
    return 1;
}

void setups_program(const uint32_t (*words)[4], int n, uint32_t name[2])
{
    uint64_t h = 0xCBF29CE484222325ull ^ (uint64_t)n;
    int i;
    for (i = 0; i < n * 4; i++) h = (h ^ words[i / 4][i % 4]) * 0x100000001B3ull;
    name[0] = (uint32_t)h; name[1] = (uint32_t)(h >> 32);
}
