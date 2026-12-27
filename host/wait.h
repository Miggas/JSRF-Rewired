/* host/wait.h -- waiting for a moment (host/wait.c): asleep until just before it, then yielding. */
#ifndef HOST_WAIT_H
#define HOST_WAIT_H
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {                /* one a thread; zero at first */
    void  *timer;
    int    tried;
    int    missed;              /* times in a row the timer didn't end */
    int    busy;                /* 1: no sleeping, the whole wait yielded (d3d_present.c, choose_wait) */
    double early, late;         /* ms: how long before the moment the sleep ends; the latest it was since the last report */
} HostWait;
void host_wait_until(HostWait *w, long long when);   /* in QueryPerformanceCounter's units */
#ifdef __cplusplus
}
#endif
#endif
