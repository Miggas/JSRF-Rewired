/* the check of host/d3d_kept.c, with the real d3d_draw.c and write_watch.c (run.sh): a made-up game draws
 * from buffers it leaves alone, fills anew, fills twice in a frame, writes without a lock, frees and uses
 * again; what the renderer is given for each draw, kept or not, must be the game's vertices as they are
 * at the draw. */
#include "../../host/d3d_native.h"
#include "../../host/write_watch.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#define ARENA ((uint8_t *)0x80000000u)
#define SIZE  0x04000000u
#define USED  (8u << 20)                     /* the part of it the test uses */
static uint8_t *s_shadow;
unsigned ResetWriteWatch(void *b, size_t n) { (void)b; (void)n; memcpy(s_shadow, ARENA, USED); return 0; }
unsigned GetWriteWatch(uint32_t f, void *b, size_t size, void **pages, uintptr_t *n, uint32_t *g)
{
    uint32_t p, k = 0;
    (void)f; (void)b; (void)size;
    for (p = 0; p < USED; p += 4096)
        if (memcmp(ARENA + p, s_shadow + p, 4096)) { memcpy(s_shadow + p, ARENA + p, 4096); pages[k++] = ARENA + p; }
    *n = k; *g = 4096;
    return 0;
}
static uint32_t rnd(void) { static uint64_t s = 5; s = s * 6364136223846793005ull + 1442695040888963407ull; return (uint32_t)(s >> 33); }

/* the rest of the port */
int d3dn_timed; uint64_t d3dn_time[D3DN_T_N]; uint64_t d3dn_ticks(void) { return 0; }
ptrdiff_t xbox_GetMemoryOffset(void) { return 0; }
static int s_logged;
void port_log(const char *f, ...) { va_list a; va_start(a, f); vprintf(f, a); va_end(a); s_logged += strstr(f, "missed a write: ") != NULL; }
const float (*d3dn_attributes(uint32_t *ever))[4] { static float a[16][4]; *ever = 0; return a; }
const float *d3dn_constants(uint32_t *gen) { static float c[768]; *gen = 1; return c; }
const uint32_t (*d3dn_program(const NativeDraw *d, uint32_t *gen))[4] { (void)d; *gen = 1; return NULL; }
uint32_t d3dn_ff_need(const PortFF *ff) { (void)ff; return 0; }
int render_active(void) { return 1; }
int render_prepare_vsh_handle(int h, int e) { (void)h; (void)e; return 1; }

/* a renderer that keeps the draws' vertices apart, and checks them */
static uint8_t s_kv[4u << 20], s_ring[1u << 20];
static uint32_t s_ki[1u << 20], s_kvat, s_kiat, s_room = sizeof s_kv;
static const RenderKept *s_kept;
static uint32_t s_stride, s_bad, s_from_kept, s_drawn;
int render_keep_on(void) { return 1; }
size_t render_kept_bytes(void) { return s_kvat; }
void render_keep_none(void) { s_kvat = s_kiat = 0; memset(s_kv, 0xEE, sizeof s_kv); }
int render_keep(const uint8_t *v, uint32_t bytes, uint32_t stride, const uint32_t *idx, uint32_t n, RenderKept *k)
{
    uint32_t at = (s_kvat + stride - 1) / stride * stride;
    if (at + bytes > s_room || s_kiat + n > (1u << 20)) return 0;
    memcpy(s_kv + at, v, bytes); memcpy(s_ki + s_kiat, idx, n * 4);
    k->base = (int32_t)(at / stride); k->first = s_kiat; k->n = n;
    s_kvat = at + bytes; s_kiat += n;
    return 1;
}
int render_map_native(uint32_t k, const RdNatAttr *a, const float (*c)[4], uint32_t ns, const uint8_t *const *src, const uint32_t *len, const uint32_t *str)
{ (void)k; (void)a; (void)c; (void)ns; memcpy(s_ring, src[0], len[0]); s_kept = NULL; s_stride = str[0]; return 1; }
int render_map_kept(uint32_t k, const RdNatAttr *a, const float (*c)[4], uint32_t stride, const RenderKept *kept)
{ (void)k; (void)a; (void)c; s_kept = kept; s_stride = stride; return 1; }

typedef struct { uint32_t at, verts, stride; uint16_t *idx; uint32_t n; int kind; } Buf;
static const Buf *s_now; static uint32_t s_prim, s_first, s_n;
static uint32_t index_of(uint32_t i) { return s_now->idx ? s_now->idx[i] : s_first + i; }
void render_draw_raw(const RdState *st, const RdVsState *vs, const uint32_t *idx, uint32_t m)
{
    uint32_t t, want[3];
    (void)st; (void)vs;
    s_drawn++;
    s_from_kept += s_kept != NULL;
    if (m != (s_prim == 5 ? s_n / 3 * 3 : (s_n - 2) * 3)) { s_bad++; return; }
    for (t = 0; t < m; t++) {
        const uint32_t v = s_kept ? s_ki[s_kept->first + t] + (uint32_t)s_kept->base : idx[t], k = t / 3, c = t % 3;
        const uint8_t *got = (s_kept ? s_kv : s_ring) + v * s_stride;
        want[0] = s_prim == 5 ? k * 3 : k + (k & 1); want[1] = s_prim == 5 ? k * 3 + 1 : k + !(k & 1); want[2] = s_prim == 5 ? k * 3 + 2 : k + 2;
        if (memcmp(got, (const uint8_t *)(size_t)(0x80000000u + s_now->at + index_of(want[c]) * s_stride), 24)) { s_bad++; return; }
    }
}

#define BUFS 300
static Buf s_b[BUFS];
unsigned host_contiguous_size(unsigned va) { int i; for (i = 0; i < BUFS; i++) if (0x80000000u + s_b[i].at == va) return s_b[i].verts * s_b[i].stride; return 0; }
static void fill(Buf *b, int locked)
{
    uint32_t i, *w = (uint32_t *)(size_t)(0x80000000u + b->at), n = b->verts * b->stride / 4;
    if (locked) port_vertices_locked(0x80000000u + b->at);
    if (rnd() & 1) w[rnd() % n] ^= 1 + rnd();         /* one word of it */
    else for (i = 0; i < n; i++) w[i] = rnd();
}
static void draw(Buf *b)
{
    static NativeDraw d;
    uint32_t tris, i;
    memset(&d, 0, sizeof d);
    d.ok = 1; d.layout = 2; d.mode = RD_VS_PROGRAM; d.vsh = 1; d.need = 1 | 8;
    d.has_off = 1 | 8;
    for (i = 0; i < 16; i++) d.fmt[i] = 2 | 3 << 4 | b->stride << 8;
    d.off[0] = 0x80000000u + b->at; d.off[3] = d.off[0] + 12;
    d.prim = s_prim = b->kind & 1 ? 5 : 6; d.count = s_n = b->n; d.index = b->idx;
    d.first = s_first = b->idx ? 0 : (b->verts - b->n) / 2;
    s_now = b;
    if (d3dn_draw(&d, &tris) != D3DN_DRAWN) s_bad++;
}
static void make(Buf *b, uint32_t at, uint32_t room)
{
    uint32_t i;
    b->at = at;
    b->stride = 24 + 4 * (rnd() % 5);
    b->verts = 40 + rnd() % (room / b->stride - 40);
    b->n = 3 + rnd() % 36;
    free(b->idx);
    b->idx = NULL;
    if (rnd() % 4) {
        b->idx = malloc(b->n * 2);
        for (i = 0; i < b->n; i++) b->idx[i] = (uint16_t)(rnd() % b->verts);
    }
    fill(b, 1);
}
int main(int argc, char **argv)
{
    uint32_t f, i, at = 0x10000, late = 0, room[BUFS];
    if (mmap(ARENA, SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED | MAP_NORESERVE, -1, 0) != ARENA) { printf("no memory at 80000000\n"); return 1; }
    if (argc > 1) s_room = (uint32_t)atoi(argv[1]) << 10;     /* little room: given up and begun again */
    s_shadow = malloc(USED);
    host_write_watch_on();
    for (i = 0; i < BUFS; i++) {
        room[i] = i % 7 ? 1600 + rnd() % 4000 : 40000; s_b[i].kind = (int)(rnd() % 40);
        make(&s_b[i], at, room[i]);
        at = (at + room[i] + 15) & ~15u;
        if (rnd() & 1) at = (at + 4095) & ~4095u;        /* half have pages of their own */
    }
    for (f = 0; f < 6000; f++) {
        for (i = 0; i < BUFS; i++) {                      /* the update */
            Buf *b = &s_b[i];
            const uint32_t r = rnd() % 20000;
            if (b->kind < 4) fill(b, 1);                  /* every frame */
            else if (b->kind == 4 && r < 200) fill(b, 0); /* now and then, without a lock */
            else if (r < (s_room < sizeof s_kv ? 40 : 4)) make(b, b->at, room[i]);      /* freed, and another there */
            else if (r < 8 && b->idx) b->idx[rnd() % b->n] = (uint16_t)(rnd() % b->verts);
        }
        host_write_watch_frame();
        d3dn_kept_frame();
        for (i = 0; i < BUFS; i++) {
            Buf *b = &s_b[i];
            draw(b);
            if (b->kind < 2 || (b->kind == 5 && rnd() % 300 == 0)) { fill(b, 1); draw(b); late++; }   /* filled again in the frame, and drawn again */
        }
    }
    d3dn_kept_report();
    printf("%u draws, %u from what was kept, %u drawn twice in a frame: %u wrong\n", s_drawn, s_from_kept, late, s_bad);
    return s_bad || s_logged || s_from_kept < s_drawn / (argc > 1 ? 10 : 4);
}
