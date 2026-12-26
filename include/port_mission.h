/* port/include/port_mission.h -- the mission select (host/mission_select.cpp) and the game's side
   of it (JSRF/Mission/PortMissionSelect.cpp), under JSRF_PORT. */
#ifndef PORT_MISSION_H
#define PORT_MISSION_H
#ifdef __cplusplus
extern "C" {
#endif

/* How a picked mission starts, worked out from the disc's mission files: where the player starts
   (a spawn index, -1 the mission's own), the save flag words to write first, and a start spot
   chosen by hand (has_place) */
typedef struct {
	int spawn;
	unsigned words[96];
	int count;
	int has_place;
	float place[3], yaw;      /* yaw in degrees, 0 along +Z */
} PortMissionPlan;

/* the title runs (CActSequence, each step at WaitEndTitle): the mission select (LB + RB) and the
   pause menu (Back) may open */
void __cdecl port_mission_title_offer(void);
/* the pick armed for the next new game, taken once: its id (CC * 100 + MM) and cans (0 none, 1
   twenty, 2 as many as the character carries); 0 when nothing is armed */
int  __cdecl port_mission_take(unsigned *id, int *cans);
/* a game started some other way (LOAD GAME): the pick is dropped */
void __cdecl port_mission_disarm(void);
/* the plan of mission id (0 when it has no parent in its chapter: as it is) */
int  __cdecl port_mission_plan(unsigned id, PortMissionPlan *plan);
/* a mission's number as its file's name has it, CCMM: the game keeps the chapter and the mission,
   and the mission is at times the whole number already (816 in chapter 8) */
static __inline unsigned port_mission_id(unsigned chapter, unsigned mission) {
	chapter &= 0xFFFF;
	mission &= 0xFFFF;
	return mission >= 100 ? mission : chapter * 100 + mission;
}
/* mission file mssnCCMM.bin is on the disc */
int  __cdecl port_mission_exists(unsigned id);
/* the timer, top-left (frames at 60 a second; big: at the clear screen, bottom middle; shown 0:
   hidden), and a cleared time for the personal bests with the character played (global 13) */
void __cdecl port_mission_timer(unsigned frames, int big, int shown);
void __cdecl port_mission_best(unsigned id, unsigned frames, unsigned character);
/* Early Test Runs (Settings, [game] early_testruns): 0 off (the end of the story first, as the
   game), 1 story (by chapter and battles, souls held), 2 souls (souls held, any chapter) */
int  __cdecl port_early_testruns(void);
void __cdecl port_early_testruns_set(int mode);

#ifdef __cplusplus
}
#endif
#endif
