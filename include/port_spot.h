/* port/include/port_spot.h -- the Debug page's Save Spot and Jump Back (host/spot.cpp): a place in the
   stage kept, and the first player put back there (the game's side: JSRF/Player/PortSpot.cpp). */
#ifndef PORT_SPOT_H
#define PORT_SPOT_H
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
	float x, y, z;
	int heading;                 /* 0 to 0xFFFF, a full turn */
	unsigned mission;            /* the one it was kept in, as its file's name: mssnNNNN */
	int section;                 /* how far along a race's path, -1 none */
} PortSpot;
/* each frame the first player has control: where it is. 1: it is to go to *to now */
int  __cdecl port_spot_update(const PortSpot *here, int can_go, PortSpot *to);
/* the Debug page's (host/pause_menu.cpp) */
void host_spot_frame(void);      /* each flip */
void host_spot_opened(void);     /* the menu opened */
const char *host_spot_save_label(void);
const char *host_spot_jump_label(void);
void host_spot_save(void);
int  host_spot_jump(void);       /* 1: it goes there as the game goes on */
#ifdef __cplusplus
}
#endif
#endif
