/* port/include/port_collision.h -- the debug menu's collision view (host/collision_view.c): on or
   off, the kind of a surface from its flags, and a kind's tile (size x size, ARGB, rows from the
   top). Drawn by the game's side, PortDrawCollisionView (JSRF/Stage/PortCollisionView.cpp). */
#ifndef PORT_COLLISION_H
#define PORT_COLLISION_H
#define PORT_COLLISION_KINDS 12
#ifdef __cplusplus
extern "C" {
#endif
int  __cdecl port_collision_view(void);
int  __cdecl port_collision_kind(unsigned flags);
void __cdecl port_collision_tile(int kind, unsigned *argb, int size);
void __cdecl host_collision_view_toggle(void);   /* the pause menu's Debug page */
#ifdef __cplusplus
}
#endif
#endif
