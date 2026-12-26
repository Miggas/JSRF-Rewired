/* port/host/d3d_present.c -- showing a finished frame (Swap, d3d_native.c).

   The frame waits for its 60 Hz slot first, so frames reach the screen evenly spaced, not whenever
   each one's work ended (RECOMP_FPS_CAP: another rate, 0 for none). Then the renderer reads it back
   (render_present: asynchronous, so what comes back is the frame the previous present started
   reading) and the window shows it. Taken from the recomp's executor (nv2a_pb_exec.c, FLIP_STALL),
   which the port does not build. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include "d3d_native.h"
#include "host.h"
#include "wait.h"
#include "frame_load.h"
#include "../include/port_info.h"

void window_Set(uint32_t fb_va, uint32_t pitch);
void window_Present(uint32_t fb_va, uint32_t pitch);
void window_FrameStats(uint32_t draws);
void render_quit_hold(void);
void render_prebuild_hold(void);

HostWait g_frame_wait;                 /* how its waits go, for the log (thread_load.cpp) */
FrameLoad g_frame_load;

/* The frame's work ends (pace() starts to wait), its slot at `slot` */
static LARGE_INTEGER s_work_from;
static void count_work(LONGLONG now, LONGLONG slot, LONGLONG freq)
{
    const double ms = (double)(now - s_work_from.QuadPart) * 1000.0 / (double)freq;
    if (!s_work_from.QuadPart || ms > 250.0)   /* the first, a load or the held game */
        return;
    g_frame_load.frames++;
    g_frame_load.late += now > slot;
    g_frame_load.work += ms;
    if (ms > g_frame_load.most) g_frame_load.most = ms;
    g_frame_load.core = GetCurrentProcessorNumber();
}

/* the Debug page's (pause_menu.cpp) */
int host_frame_wait_busy(void) { return g_frame_wait.busy; }
void host_frame_wait_toggle(void) { g_frame_wait.busy = !g_frame_wait.busy; }

/* Held until the frame's slot */
static void pace(void)
{
    static int cap = -1;
    static LARGE_INTEGER freq, next;
    LARGE_INTEGER now;
    long long period;
    if (cap < 0) {
        const char *e = getenv("RECOMP_FPS_CAP");
        cap = e ? atoi(e) : 60;
        QueryPerformanceFrequency(&freq);
        timeBeginPeriod(1);
        if (cap > 0)
            fprintf(stderr, "[GPU] frame rate capped at %d (RECOMP_FPS_CAP)\n", cap);
    }
    if (cap <= 0)
        return;
    period = freq.QuadPart / cap;
    QueryPerformanceCounter(&now);
    count_work(now.QuadPart, next.QuadPart, freq.QuadPart);
    if (!next.QuadPart || now.QuadPart > next.QuadPart + 2 * period) {
        next.QuadPart = now.QuadPart + period;   /* the first frame, or far behind: start over */
        s_work_from = now;
        return;
    }
    host_wait_until(&g_frame_wait, next.QuadPart);
    next.QuadPart += period;
    QueryPerformanceCounter(&s_work_from);
}

void d3dn_present(uint32_t surf_va, uint32_t pitch, uint32_t draws)
{
    static uint32_t last_pitch;
    uint32_t show = surf_va, show_pitch = pitch;
    pace();
    window_FrameStats(draws);
    if (render_active()) {
        uint32_t got = show ? render_present(show) : 0;
        if (got && got != show)
            show_pitch = last_pitch ? last_pitch : pitch;   /* the previous frame's */
        show = got;
        render_end_frame();
    }
    if (show) {
        window_Set(show, show_pitch);
        window_Present(show, show_pitch);
    }
    last_pitch = pitch;
    if (render_active()) {
        render_prebuild_hold();             /* the shaders of the known setups, made first */
        host_skip_frame();                  /* the cutscene skip's note */
        host_quit_frame();                  /* the quit window: what it offers this frame */
        host_info_frame();                  /* the information box (info_view.cpp) */
        host_pause_frame();                 /* the pause menu: whether it may open (pause_menu.cpp) */
        render_quit_hold();                 /* and the hold while it is open (quit_window.cpp) */
    }
}
