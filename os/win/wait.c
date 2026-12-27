/* host/wait.c -- waiting for a moment exactly, without keeping a core busy for it. Sleep() can end up to
   2 ms late, so both the frame pacing and the vertical blank slept short and yielded the last 2 ms
   away, a tenth of a core each. A high-resolution timer (Windows 10 1803 on, and Wine) ends much
   closer; how close is measured at each wait, and only that much is yielded away. Where there is
   no such timer it is Sleep(1) and 2 ms, as before. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "../../host/wait.h"

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 2
#endif
#define EARLY_LEAST 0.1
#define EARLY_MOST  2.0

void host_wait_until(HostWait *w, long long when)
{
    static LARGE_INTEGER freq;
    LARGE_INTEGER now;
    double left;
    if (!freq.QuadPart)
        QueryPerformanceFrequency(&freq);
    if (!w->tried) {
        w->tried = 1;
        w->timer = CreateWaitableTimerExW(NULL, NULL, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
        w->early = w->timer ? 1.0 : EARLY_MOST;
    }
    for (;;) {
        QueryPerformanceCounter(&now);
        left = (double)(when - now.QuadPart) * 1000.0 / (double)freq.QuadPart;
        if (left <= 0.0)
            break;
        if (w->busy || left <= w->early + 0.05) {
            SwitchToThread();
        } else if (w->timer) {
            double sleep = left - w->early, over;
            LARGE_INTEGER due;
            due.QuadPart = -(long long)(sleep * 10000.0);      /* 100 ns, from now */
            const int set = SetWaitableTimer(w->timer, &due, 0, NULL, NULL, FALSE);
            if (!set || WaitForSingleObject(w->timer, (DWORD)sleep + 20) != WAIT_OBJECT_0) {
                /* no use here: as without one. Once or twice may be the whole computer standing still
                   for a moment, as the Steam Deck does now and then: the timer is kept */
                if (!set || ++w->missed == 3) {
                    CloseHandle(w->timer);
                    w->timer = NULL;
                    w->early = EARLY_MOST;
                }
                continue;
            }
            w->missed = 0;
            /* how late that ended, and a little: up at once by half, down slowly, so that about one
               sleep in twenty-five ends later than allowed for */
            QueryPerformanceCounter(&now);
            over = left - (double)(when - now.QuadPart) * 1000.0 / (double)freq.QuadPart - sleep + 0.05;
            w->early += (over - w->early) * (over > w->early ? 0.5 : 0.02);
            if (w->early < EARLY_LEAST) w->early = EARLY_LEAST;
            if (w->early > EARLY_MOST) w->early = EARLY_MOST;
        } else {
            Sleep(1);
        }
    }
    if (-left > w->late)
        w->late = -left;
}
