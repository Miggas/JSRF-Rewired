/* host/pad.h -- the controllers as the host's own parts read them (xbox_xapi.cpp), apart from the
   game's reads: the quit window (quit_window.cpp) and the cutscene skip (cutscene_skip.cpp). */
#ifndef PORT_PAD_H
#define PORT_PAD_H
#include <xtl.h>
extern "C" {
DWORD host_pad_read(DWORD port, PXINPUT_STATE state);   /* XInput, or the keyboard on port 1 */
int   host_pad_connected(DWORD port);
int   host_pad_start_held(void);                        /* START down on any of them */
void  host_quit_filter(DWORD port, PXINPUT_STATE state); /* the game's read, through the window */
void  host_pause_filter(DWORD port, PXINPUT_STATE state); /* and through the pause menu (pause_menu.cpp) */
void  host_pause_poll(DWORD port, const XINPUT_GAMEPAD *g); /* the pause menu's read while it holds the game */
int   host_pause_open(void);
}
#endif
