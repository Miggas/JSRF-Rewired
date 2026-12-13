/* host/render_host.c -- what the renderer (render/: render.c,
   backend_gl.c; window.c) takes from the program around it (render/host.h and the hooks it declares
   where it uses them): guest memory is the port's own (offset 0: the Xbox's addresses are the
   program's), and the recomp's menus, marks, photo mode and write-watch are not here (yet). */
#include <stdint.h>
#include <stddef.h>
#include <windows.h>
#include "../render/marks.h"

/* the recomp's widescreen squeeze: none (the game's screen is as wide as shown: host/screen.cpp),
   and no filled sides */
double ws_squeeze_k(void) { return 1.0; }
double ws_fill_latch(void) { return 0.0; }

/* guest memory */
ptrdiff_t xbox_GetMemoryOffset(void) { return 0; }

/* write-watch: off, so texture changes are found by hashing */
typedef struct { uint32_t count, sum; int ok; } XboxGwMark;
int  xbox_gw_enabled(void) { return 0; }
void xbox_gw_mark(uint32_t va, uint32_t bytes, XboxGwMark *m) { (void)va; (void)bytes; if (m) m->ok = 0; }
int  xbox_gw_clean(uint32_t va, uint32_t bytes, XboxGwMark *m) { (void)va; (void)bytes; (void)m; return 0; }
void xbox_gw_host_write(const void *host, size_t len, int begin) { (void)host; (void)len; (void)begin; }
void xbox_gw_stats(uint64_t *f, uint64_t *p, uint64_t *m) { if (f) *f = 0; if (p) *p = 0; if (m) *m = 0; }

/* the recomp's clock hold */
volatile LONG g_xbox_game_held;   /* the renderer's hold (quit window): the mixer is silent */

/* The time the game was held (render.c's quit window hold), in performance counter ticks: the
   counter goes on, so a game timer that must not count the hold moves its start on by it
   (FileManager::Exec0Default's slow read, port_hold_shift). */
static volatile LONGLONG s_held_ticks;
static LONGLONG s_hold_t0;
static volatile LONG s_hold_on;
void xbox_HoldClock(int on) {
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    if (on) {
        if (!InterlockedExchange(&s_hold_on, 1)) s_hold_t0 = now.QuadPart;
    } else if (InterlockedExchange(&s_hold_on, 0)) {
        InterlockedExchangeAdd64(&s_held_ticks, now.QuadPart - s_hold_t0);
    }
}

/* the game's (include/port_play.h) */
int __cdecl port_game_held(void) { return g_xbox_game_held != 0; }
void __cdecl port_hold_shift(long long *start) {
    static LONGLONG seen;
    LONGLONG held = InterlockedCompareExchange64(&s_held_ticks, 0, 0);
    *start += held - seen;
    seen = held;
}
void (*g_thread_watch_hook)(const char *name);

/* the quit window: quit_window.cpp. The recomp's list menu and photo mode: none (yet) */
int xbox_ListMenuOpen(void) { return 0; }
int xbox_ListMenuCount(void) { return 0; }
int xbox_ListMenuSel(void) { return 0; }
int xbox_ListMenuPickable(int i) { (void)i; return 0; }
const char *xbox_ListMenuTitle(void) { return ""; }
const char *xbox_ListMenuItem(int i) { (void)i; return ""; }
int xbox_PhotoShotTake(void) { return 0; }

/* what the overlays show */
XboxMark g_xbox_marks[4];
volatile int g_xbox_nmarks;
volatile unsigned g_xbox_marks_tick;
char g_xbox_marks_title[96];
char g_xbox_legend[10][40];
char g_xbox_note[96];
char g_xbox_side_title[32], g_xbox_side_rows[5][48];
char g_xbox_timer[24];
int g_xbox_timer_big;
volatile float g_xbox_sun_vis;
volatile unsigned g_xbox_sun_vis_tick;
volatile float g_xbox_sunspot[3];
volatile unsigned g_xbox_sunspot_tick;

/* SDL2's MinGW build probes large stack frames with libgcc's ___chkstk_ms (zig provides only
   _chkstk): touch each 4 KB page below esp down to esp - eax, keeping every register */
__asm__(".globl ___chkstk_ms\n"
	"___chkstk_ms:\n"
	"	pushl %ecx\n"
	"	pushl %eax\n"
	"	cmpl $0x1000, %eax\n"
	"	leal 12(%esp), %ecx\n"
	"	jb 2f\n"
	"1:	subl $0x1000, %ecx\n"
	"	orl $0, (%ecx)\n"
	"	subl $0x1000, %eax\n"
	"	cmpl $0x1000, %eax\n"
	"	ja 1b\n"
	"2:	subl %eax, %ecx\n"
	"	orl $0, (%ecx)\n"
	"	popl %eax\n"
	"	popl %ecx\n"
	"	ret\n");
