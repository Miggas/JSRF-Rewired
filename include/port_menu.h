/* port/include/port_menu.h -- the game's menu screens tell the port's renderer they are shown.
   Called by Jet2's menu code under JSRF_PORT each frame a menu screen runs; the renderer then keeps
   depth exactly, as the menus' small models need (host/d3d_native.c). */
#ifndef PORT_MENU_H
#define PORT_MENU_H
#ifdef __cplusplus
extern "C"
#endif
void __cdecl port_menu_screen(void);

/* Layers the game sets apart by a depth bias: while on, the renderer keeps the title's own z for the
   draws, which the bias moves (host/d3d_native.c) */
#ifdef __cplusplus
extern "C"
#endif
void __cdecl port_depth_title_z(int on);

/* p144, diagnostic: a note in the F9 draw log, and the log started from the game */
#ifdef __cplusplus
extern "C" {
#endif
void __cdecl port_drawlog_note(const char *text);
void __cdecl port_drawlog_start(unsigned n);
#ifdef __cplusplus
}
#endif
#endif
