/* port/include/port_collision.h -- the debug menu's views (host/collision_view.c). The collision: on or
   off, the kind of a surface from its flags, and a kind's tile (size x size, ARGB, rows from the
   top); and its rails: on or off, and a rail's colour (ARGB) from its flags. The trigger zones: the
   kinds shown (a bit each), a kind's colour and name; their tiles come after the surfaces'. Drawn by
   the game's side (JSRF/Stage/PortCollisionView.cpp, PortZones.cpp). */
#ifndef PORT_COLLISION_H
#define PORT_COLLISION_H
#define PORT_COLLISION_KINDS 12
enum {
    PORT_ZONE_PORTAL, PORT_ZONE_TELEPORTER, PORT_ZONE_WARP, PORT_ZONE_NAME,
    PORT_ZONE_LINE, PORT_ZONE_AREA, PORT_ZONE_CHALLENGE, PORT_ZONE_FAIL, PORT_ZONE_TALK,
    PORT_ZONE_CAMERA, PORT_ZONES
};
#define PORT_TILES (PORT_COLLISION_KINDS + PORT_ZONES)
#ifdef __cplusplus
extern "C" {
#endif
int  __cdecl port_collision_view(void);
int  __cdecl port_collision_kind(unsigned flags);
const char *__cdecl port_collision_name(int kind);
void __cdecl port_collision_tile(int tile, unsigned *argb, int size);
int  __cdecl port_rails_view(void);
unsigned __cdecl port_rail_colour(unsigned flags);
void __cdecl host_collision_view_toggle(void);   /* the pause menu's Debug page */
void __cdecl host_rails_view_toggle(void);
unsigned __cdecl port_zones_shown(void);
unsigned __cdecl port_zone_colour(int zone);
const char *__cdecl port_zone_name(int zone);
void __cdecl host_zones_next(void);              /* off, warps, triggers, cameras, all */
const char *__cdecl host_zones_label(void);
#ifdef __cplusplus
}
#endif
#endif
