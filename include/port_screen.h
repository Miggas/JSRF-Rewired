/* port/include/port_screen.h -- the game's screen at the shape it is shown at (host/screen.cpp):
   W x 480, W even (640 when the picture is 4:3). The game builds its device, viewport
   and projection from it under JSRF_PORT; its 2D, laid out for 640, is drawn in the middle unless
   the game says a draw goes across the whole screen. */
#ifndef PORT_SCREEN_H
#define PORT_SCREEN_H
#ifdef __cplusplus
extern "C" {
#endif
unsigned __cdecl port_screen_width(void);
void __cdecl port_screen_2d_full(int on);   /* 1: the 2D drawn now spans the whole screen; 0: done */
void __cdecl port_screen_copy_next(void);  /* the next viewport set on a texture copies the screen:
                                                its view as wide as the screen's */
void __cdecl port_screen_stretch(int on);   /* 1: projections set now keep the 4:3 view, stretched
                                                across the screen (MUSASHI/DeviceLights.cpp) */
#ifdef __cplusplus
}
#endif
#endif
