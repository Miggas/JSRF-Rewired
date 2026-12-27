/* host/frame_load.h -- what the main thread's frames cost (d3d_present.c counts them; thread_load.cpp
   logs them and reads the clock; info_view.cpp shows both). Counted up from the start; the readers
   keep what they last saw. */
#ifndef HOST_FRAME_LOAD_H
#define HOST_FRAME_LOAD_H
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
    volatile unsigned left_out;         /* for the line of pictures to run out (line_full) */
    volatile unsigned frames, late;     /* late: its work ended after its slot */
    volatile double   work, most;       /* ms from one frame's wait to the next, but for the wait for a picture; the longest since the last report */
    volatile unsigned draws;            /* the last one's */
    volatile unsigned core;             /* the processor it last ran on */
    volatile double   clock;            /* that one's clock now in GHz, 0 where it can't be read */
} FrameLoad;
extern FrameLoad g_frame_load;
#ifdef __cplusplus
}
#endif
#endif
