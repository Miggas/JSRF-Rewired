/* port/include/port_info.h -- the debug menu's information box (host/info_view.cpp): what the game
   says of itself each frame (JSRF/Player/PortInfo.cpp). */
#ifndef PORT_INFO_H
#define PORT_INFO_H
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
	unsigned mission;            /* as its file's name: mssnNNNN */
	float x, y, z;               /* the first player's place */
	float heading;               /* in degrees */
	unsigned state;              /* CPlayer's MovementState */
	unsigned surface, rail;      /* the flags of the last surface stood on and the last rail taken */
	unsigned inside, crossed;    /* the zones it is in and the gates it went through (PORT_ZONE_ bits) */
} PortInfo;
int  __cdecl port_info_shown(void);
void __cdecl port_info_set(const PortInfo *info);
void host_info_toggle(void);     /* the pause menu's Debug page */
void host_info_frame(void);      /* each flip */
#ifdef __cplusplus
}
#endif
#endif
