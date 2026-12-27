/* os/linux/wait.c -- waiting for a moment exactly (host/wait.h) on Linux: clock_nanosleep ends some
   0.05 ms late, less than a sleep on Windows can promise; the last bit is yielded away. How late sleeps
   end is measured, as in os/win/wait.c. */
#define _GNU_SOURCE
#include <errno.h>
#include <sched.h>
#include <sys/prctl.h>
#include <time.h>
#include "../../host/wait.h"

#define EARLY_LEAST 0.02
#define EARLY_MOST  2.0

static long long now(void)            /* 100 ns, as QueryPerformanceCounter's (threads.c) */
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (long long)t.tv_sec * 10000000 + t.tv_nsec / 100;
}

void host_wait_until(HostWait *w, long long when)
{
	double left;
	if (!w->tried) {
		w->tried = 1;
		w->timer = w;                 /* (for the log: a precise one) */
		w->early = 0.1;
		prctl(PR_SET_TIMERSLACK, 1000ul);   /* ns: this thread's sleeps end when asked, not up to 0.05 ms later */
	}
	while ((left = (double)(when - now()) / 10000.0) > 0.0) {
		if (w->busy || left <= w->early + 0.02) {
			sched_yield();
		} else {
			const long long to = when - (long long)(w->early * 10000.0);
			struct timespec t;
			double over;
			t.tv_sec = (time_t)(to / 10000000);
			t.tv_nsec = (long)(to % 10000000) * 100;
			while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &t, NULL) == EINTR)
				;
			over = (double)(now() - to) / 10000.0 + 0.02;
			w->early += (over - w->early) * (over > w->early ? 0.5 : 0.02);
			if (w->early < EARLY_LEAST) w->early = EARLY_LEAST;
			if (w->early > EARLY_MOST) w->early = EARLY_MOST;
		}
	}
	if (-left > w->late)
		w->late = -left;
}
