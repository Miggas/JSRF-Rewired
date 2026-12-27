/* host/profile.h -- the main thread's profile, with [debug] profile=1 (host/profile.cpp). */
#ifndef HOST_PROFILE_H
#define HOST_PROFILE_H
#ifdef __cplusplus
extern "C" {
#endif
extern volatile int g_profile_on;       /* one is being taken */
extern volatile int g_profile_waits;    /* the main thread is in the frame's wait (d3d_present.c) */
void host_profile_menu(int open);       /* the pause menu opens, or the game goes on; these two from the main thread */
void host_profile_frame(double work_ms, int late);   /* a frame's work ended */
#ifdef __cplusplus
}
#endif
#endif
