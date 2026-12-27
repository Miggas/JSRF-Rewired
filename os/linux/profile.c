/* os/linux/profile.c -- [debug] profile=1 (host/profile.h) isn't there on Linux: perf does that, on the
   program as it is ("perf record -g -p <pid>"). */
#include "../../host/profile.h"
volatile int g_profile_on, g_profile_waits;
void host_profile_menu(int open) { (void)open; }
void host_profile_frame(double work_ms, int late) { (void)work_ms; (void)late; }
