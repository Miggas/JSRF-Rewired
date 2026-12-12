/* port/include/port_menu.h -- the game's menu screens tell the port's renderer they are shown.
   Called by Jet2's menu code under JSRF_PORT each frame a menu screen runs; the renderer then keeps
   depth exactly, as the menus' small models need (host/d3d_native.c). */
#ifndef PORT_MENU_H
#define PORT_MENU_H
#ifdef __cplusplus
extern "C"
#endif
void __cdecl port_menu_screen(void);
#endif
