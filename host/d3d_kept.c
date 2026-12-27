/* host/d3d_kept.c -- which draws are made from vertices kept on the GPU (render/kept.c).

   Most of what a stage draws is the same every frame, and copying it to the GPU each time was a tenth
   of a frame on the Steam Deck, making its triangle lists nearly as much. A draw is known by where its
   vertices and indices are and how it reads them. Once nothing has written its vertices for QUIET
   frames they are kept, with its triangle list as the renderer takes it, and it is drawn from there
   for as long as they stay the same:
     - the indices, on the game's heap, are compared at every draw;
     - the vertices by the record of written pages (write_watch.c), asked for once a frame. A lock of
       a vertex buffer counts as a write of all of it at once (d3dn_vertices_locked): a buffer filled
       twice in a frame is drawn as filled each time.
   As with the textures one kept range a frame is read again and any write missed is logged.

   Only draws with one stream of vertices from the game's buffers. RECOMP_KEEP_VERTICES=0 (jsrf_rewired.ini
   keep_vertices) copies every draw's, to compare. */
#include <stdlib.h>
#include <string.h>
#include "d3d_native.h"
#include "write_watch.h"
#include "../render/keyhash.h"

#define TABLE 16384u                        /* a power of two */
#define FULL  (TABLE * 3 / 4)
#define QUIET 30                            /* frames */
#define STALE 600                           /* not drawn for so long: of no more use */
#define NEW_A_FRAME 64                      /* kept at most, so that a new stage's don't all come in one */
#define CHECKED_BYTES (256u << 10)          /* longer ranges aren't read again */

typedef struct { uint32_t index, first, n, prim, off, stride, ext; } Key;
typedef struct {
    Key key;                                /* n 0: free */
    int kept;
    uint32_t seen, quiet_from, quiet;       /* the frame last drawn; unwritten since; frames to wait */
    uint32_t lo, hi;                        /* the vertices it uses */
    uint32_t sum;                           /* their hash, 0 not taken */
    uint16_t *copy;                         /* its indices */
    XboxGwMark mark;                        /* of its vertices, when quiet_from began */
    RenderKept at;
} Kept;
static Kept *s_table;
static uint32_t s_count, s_frame, s_new;
static Kept *s_found;                       /* the draw's, from d3dn_kept to d3dn_keep */
static uint64_t s_draws, s_changed, s_missed, s_restarts;

static uint32_t range_va(const Kept *k) { return k->key.off + k->lo * k->key.stride; }
static uint32_t range_bytes(const Kept *k) { return (k->hi - k->lo) * k->key.stride + k->key.ext; }

static uint32_t sum_of(const Kept *k)
{
    const uint32_t bytes = range_bytes(k);
    return bytes > CHECKED_BYTES ? 0 : key_hash((const void *)(size_t)range_va(k), bytes) | 1;
}

/* All given up: too many, or no room, and most of them no more drawn (an earlier stage's) */
static void restart(void)
{
    uint32_t i;
    for (i = 0; i < TABLE; i++)
        free(s_table[i].copy);
    memset(s_table, 0, TABLE * sizeof *s_table);
    s_count = 0;
    render_keep_none();
    s_restarts++;
}

static void restart_if_stale(void)
{
    static uint32_t looked;
    uint32_t i, stale = 0;
    if (s_frame - looked < STALE)
        return;
    looked = s_frame;
    for (i = 0; i < TABLE; i++)
        stale += s_table[i].key.n && s_frame - s_table[i].seen > STALE;
    if (stale > s_count / 2)
        restart();
}

static Kept *find(const Key *key)
{
    uint32_t i;
    if (!s_table && !(s_table = (Kept *)calloc(TABLE, sizeof *s_table)))
        return NULL;
    for (i = key_hash(key, sizeof *key) & (TABLE - 1); s_table[i].key.n; i = (i + 1) & (TABLE - 1))
        if (!memcmp(&s_table[i].key, key, sizeof *key))
            return &s_table[i];
    if (s_count >= FULL) {
        restart_if_stale();
        return NULL;                        /* (looked for again at its next draw) */
    }
    s_count++;
    s_table[i].key = *key;
    s_table[i].quiet = QUIET;
    return &s_table[i];
}

/* Its vertices or indices changed: its room is lost until all is given up, so it waits longer */
static void drop(Kept *k)
{
    k->kept = 0;
    k->mark.ok = 0;
    free(k->copy);
    k->copy = NULL;
    if (k->quiet < 100000)
        k->quiet *= 4;
    s_changed++;
}

const RenderKept *d3dn_kept(const NativeDraw *d, uint32_t off, uint32_t stride, uint32_t ext)
{
    Key key;
    Kept *k;
    s_found = NULL;
    if (d->data || !render_keep_on() || !xbox_gw_enabled())
        return NULL;
    key.index = (uint32_t)(size_t)d->index;
    key.first = d->index ? 0 : d->first;
    key.n = d->count;
    key.prim = d->prim;
    key.off = off;
    key.stride = stride;
    key.ext = ext;
    if (!(k = find(&key)))
        return NULL;
    s_found = k;
    k->seen = s_frame;
    if (!k->kept)
        return NULL;
    if ((k->copy && memcmp(k->copy, d->index, (size_t)d->count * 2))
        || !xbox_gw_clean(range_va(k), range_bytes(k), &k->mark)) {
        drop(k);
        return NULL;
    }
    s_draws++;
    return &k->at;
}

void d3dn_keep(const NativeDraw *d, uint32_t lo, uint32_t hi, const uint8_t *vertices, uint32_t bytes,
               const uint32_t *tri, uint32_t m)
{
    Kept *k = s_found;
    if (!k)
        return;
    if (!k->mark.ok || lo != k->lo || hi != k->hi || !xbox_gw_clean(range_va(k), range_bytes(k), &k->mark)) {
        k->lo = lo;
        k->hi = hi;
        k->quiet_from = s_frame;
        xbox_gw_mark(range_va(k), range_bytes(k), &k->mark);
        return;
    }
    if (s_frame - k->quiet_from < k->quiet || s_new >= NEW_A_FRAME)
        return;
    if (d->index) {
        if (!(k->copy = (uint16_t *)malloc((size_t)d->count * 2)))
            return;
        memcpy(k->copy, d->index, (size_t)d->count * 2);
    }
    if (!render_keep(vertices, bytes, k->key.stride, tri, m, &k->at)) {
        free(k->copy);
        k->copy = NULL;
        restart_if_stale();
        return;
    }
    k->sum = sum_of(k);
    k->kept = 1;
    s_new++;
}

/* src/D3D/d3d_resource.cpp: the game is about to write a vertex buffer */
void __cdecl port_vertices_locked(uint32_t va)
{
    host_write_watch_wrote(va, host_contiguous_size(va));
}

/* Once a frame, at Swap */
void d3dn_kept_frame(void)
{
    static uint32_t at;
    uint32_t i;
    s_frame++;
    s_new = 0;
    for (i = 0; s_table && i < 256; i++) {
        Kept *k = &s_table[at++ & (TABLE - 1)];
        if (!k->kept || !k->sum)
            continue;
        if (xbox_gw_clean(range_va(k), range_bytes(k), &k->mark) && sum_of(k) != k->sum) {
            if (s_missed++ < 20)
                port_log("[GW] missed a write: %u bytes of vertices at %08X changed with their pages still marked clean\n",
                         range_bytes(k), range_va(k));
            drop(k);
        }
        break;
    }
}

void d3dn_kept_report(void)
{
    static uint64_t draws, changed;
    if (!s_table)
        return;
    port_log("kept on the GPU: %llu draws made from what is there; %u draws known, %.1f MB, %llu changed, %llu given up, %llu writes missed\n",
             (unsigned long long)(s_draws - draws), s_count, (double)render_kept_bytes() / 1048576.0,
             (unsigned long long)(s_changed - changed), (unsigned long long)s_restarts, (unsigned long long)s_missed);
    draws = s_draws;
    changed = s_changed;
}
