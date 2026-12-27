/* host/pad.h -- the controllers as the host's own parts read them (xbox_xapi.cpp), apart from the
   game's reads: the pause menu (pause_menu.cpp) and the quit window (quit_window.cpp). */
#ifndef PORT_PAD_H
#define PORT_PAD_H
#include <xtl.h>
extern "C" {
DWORD host_pad_read(DWORD port, PXINPUT_STATE state);   /* pads.c's, and the keyboard on port 1 */
int   host_pad_connected(DWORD port);
void  host_quit_filter(DWORD port, PXINPUT_STATE state); /* the game's read, through the window */
void  host_pause_filter(DWORD port, PXINPUT_STATE state); /* and through the pause menu (pause_menu.cpp) */
void  host_pause_poll(DWORD port, const XINPUT_GAMEPAD *g); /* the pause menu's read while it holds the game */
int   host_pause_open(void);
void  host_photo_filter(DWORD port, PXINPUT_STATE state); /* and through photo mode (photo_mode.cpp) */
void  host_photo_request(void);
}
#endif
