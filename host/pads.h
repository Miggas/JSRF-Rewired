/* host/pads.h -- the controllers there are (pads.c), in XInput's terms */
#ifndef PORT_PADS_H
#define PORT_PADS_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
	uint16_t buttons;                 /* XInput's bits: d-pad 1 2 4 8, start 10, back 20, sticks 40 80, LB 100, RB 200, A 1000, B 2000, X 4000, Y 8000 */
	uint8_t  lt, rt;
	int16_t  lx, ly, rx, ry;          /* up and right positive */
} Pad;
int  pads_read(unsigned port, Pad *pad);          /* 0: nothing on that port (0 to 3) */
void pads_rumble(unsigned port, unsigned low, unsigned high);   /* 0 to 65535 */
#ifdef __cplusplus
}
#endif
#endif
