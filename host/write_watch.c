/* host/write_watch.c -- which pages of the Xbox's memory have been written, for the renderer
   (render/host.h: xbox_gw_*). A texture or surface whose pages nobody wrote since it was last
   uploaded is not hashed again: the renderer used to hash every texture it bound to find the ones
   the game had changed, as a GPU emulator must, never seeing the game's writes.

   Windows keeps the record itself: the arena is mapped with MEM_WRITE_WATCH (xbox_kernel.cpp) and
   GetWriteWatch hands over the pages written since the last call, whoever wrote them (the game, a
   file read, the renderer). Each call is a generation: a page's generation is the last one it was
   seen written in. A mark keeps the generation it was made at; its range is clean while none of its
   pages has a later one. The record is asked for at each frame's first check and whenever a write
   is likely since: a lock (src/D3D/d3d_resource.cpp) or the renderer's own writes (xbox_gw_host_write).
   A write between two binds within a frame with neither is seen in the next frame; the renderer
   checks one watched texture a frame by hashing it and logs any write the record missed
   ("[GW] missed a write", watch_verify_one). */
#include <stdint.h>
#include <stddef.h>
#include <windows.h>

#define ARENA_BASE  0x80000000u
#define ARENA_SIZE  0x04000000u
#define PAGE        4096u
#define PAGES       (ARENA_SIZE / PAGE)

typedef struct { uint32_t count, sum; int ok; } XboxGwMark;   /* render/host.h */

extern void port_log(const char *fmt, ...);
void host_write_watch_wrote(uint32_t va, uint32_t bytes);     /* write_watch.h */

static uint32_t s_page_gen[PAGES];      /* the generation each page was last seen written in */
static uint32_t s_gen = 1;               /* the current generation */
static void *s_addrs[PAGES];
static volatile LONG s_hint, s_hint_seen;
static CRITICAL_SECTION s_lock;
static int s_on;
static uint64_t s_polls, s_written, s_marks;

/* xbox_kernel.cpp, once the arena is mapped with MEM_WRITE_WATCH */
void host_write_watch_on(void)
{
    InitializeCriticalSection(&s_lock);
    ResetWriteWatch((void *)(size_t)ARENA_BASE, ARENA_SIZE);
    s_on = 1;
    port_log("memory: written pages tracked (textures not hashed again while unchanged)\n");
}

static void poll(void)
{
    ULONG_PTR n;
    DWORD gran;
    EnterCriticalSection(&s_lock);
    s_hint_seen = s_hint;
    for (;;) {
        n = PAGES;
        if (GetWriteWatch(WRITE_WATCH_FLAG_RESET, (void *)(size_t)ARENA_BASE, ARENA_SIZE, s_addrs, &n, &gran) != 0)
            break;
        if (n) {
            ULONG_PTR i;
            s_gen++;
            for (i = 0; i < n; i++)
                s_page_gen[((uint32_t)(size_t)s_addrs[i] - ARENA_BASE) / PAGE] = s_gen;
            s_written += n;
        }
        if (n < PAGES)
            break;
    }
    s_polls++;
    LeaveCriticalSection(&s_lock);
}

static void poll_if_hinted(void)
{
    if (s_hint != s_hint_seen)
        poll();
}

/* a write is likely: the record is asked for again before the next check */
void port_ww_hint(void)
{
    InterlockedIncrement(&s_hint);
}

/* once a frame (d3d_native.c, at its first draw): the record is asked for at the check that follows,
   after the game's own updates for that frame, as the hashing it replaces checked each texture at
   its first bind of the frame */
void host_write_watch_frame(void)
{
    port_ww_hint();
}

int xbox_gw_enabled(void) { return s_on; }

static int in_arena(uint32_t va, uint32_t bytes)
{
    return bytes && va >= ARENA_BASE && va - ARENA_BASE < ARENA_SIZE && bytes <= ARENA_SIZE - (va - ARENA_BASE);
}

void xbox_gw_mark(uint32_t va, uint32_t bytes, XboxGwMark *m)
{
    if (!m)
        return;
    m->ok = s_on && in_arena(va, bytes);
    if (!m->ok)
        return;
    poll_if_hinted();
    m->count = s_gen;
    m->sum = 0;
    s_marks++;
}

int xbox_gw_clean(uint32_t va, uint32_t bytes, XboxGwMark *m)
{
    uint32_t p, last;
    if (!m || !m->ok || !s_on || !in_arena(va, bytes))
        return 0;
    poll_if_hinted();
    last = (va - ARENA_BASE + bytes - 1) / PAGE;
    for (p = (va - ARENA_BASE) / PAGE; p <= last; p++)
        if (s_page_gen[p] > m->count)
            return 0;
    return 1;
}

/* The game is about to write there, or has: its pages count as written from now, without the record
   being asked for. (Asked for at every lock of a vertex buffer, it would cost more than it saves.) */
void host_write_watch_wrote(uint32_t va, uint32_t bytes)
{
    uint32_t p, last;
    if (!s_on || !in_arena(va, bytes))
        return;
    last = (va - ARENA_BASE + bytes - 1) / PAGE;
    EnterCriticalSection(&s_lock);
    s_gen++;
    for (p = (va - ARENA_BASE) / PAGE; p <= last; p++)
        s_page_gen[p] = s_gen;
    LeaveCriticalSection(&s_lock);
}

/* the renderer writing the memory itself (a surface read back): its writes are recorded before
   it marks the range again, so they don't count against that mark */
void xbox_gw_host_write(const void *host, size_t len, int begin)
{
    (void)host; (void)len;
    if (s_on && !begin)
        poll();
}

void xbox_gw_stats(uint64_t *f, uint64_t *p, uint64_t *m)
{
    if (f) *f = s_written;
    if (p) *p = s_polls;
    if (m) *m = s_marks;
}
