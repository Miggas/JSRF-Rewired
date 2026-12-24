/* port/include/port_collision.h -- the debug menu's collision view (host/collision_view.c): on or
   off, the kind of a surface from its flags, and a kind's tile (size x size, ARGB, rows from the
   top); and its rails: on or off, and a rail's colour (ARGB) from its flags. Drawn by the game's
   side (JSRF/Stage/PortCollisionView.cpp). */
#ifndef PORT_COLLISION_H
#define PORT_COLLISION_H
#define PORT_COLLISION_KINDS 12
#ifdef __cplusplus
extern "C" {
#endif
int  __cdecl port_collision_view(void);
int  __cdecl port_collision_kind(unsigned flags);
void __cdecl port_collision_tile(int kind, unsigned *argb, int size);
int  __cdecl port_rails_view(void);
unsigned __cdecl port_rail_colour(unsigned flags);
void __cdecl host_collision_view_toggle(void);   /* the pause menu's Debug page */
void __cdecl host_rails_view_toggle(void);
#ifdef __cplusplus
}
#endif
#endif
