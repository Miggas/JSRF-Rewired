/* host/spot.cpp -- the Debug page's Save Spot and Jump Back: a place kept for each stage, in
   jsrf_port.ini ([spots], the stage's number), and the player put back there. The game's side,
   which tells where the player is and puts it there, is JSRF/Player/PortSpot.cpp.

   The menu is open while the game is held, so what is saved is the player's place in the frame
   before; in a cutscene, a load or the game's own menus there is none, and nothing to jump from.
   A jump asked for is made in the first frame the player can go: at once, or after the second a
   respawn takes. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include "port_log.h"
#include "../include/port_spot.h"

extern "C" int host_stage_index(void);          // draw_distance.cpp
extern "C" int host_title_running(void);        // mission_select.cpp
extern "C" const WCHAR *host_ini_path(void);    // settings.cpp

static const int kWait = 300;    // frames a jump is waited for
static PortSpot s_here;
static int s_age = 100;          // flips since the game told where the player is
static PortSpot s_spot;          // the stage's, read as the menu opens...
static bool s_have;              // ...if there is one
static int s_wait;               // frames left for the jump asked for
static int s_stage;              // the stage it was asked for in
static bool s_saved;             // saved since the menu opened

// the stage where the player has control now, -1 none
static int Stage() { return s_age <= 2 && !host_title_running() ? host_stage_index() : -1; }

static bool Read(int stage, PortSpot *s) {
	const WCHAR *ini = host_ini_path();
	WCHAR key[8], value[128];
	if (stage < 0 || !ini) return false;
	_snwprintf(key, 8, L"%d", stage);
	GetPrivateProfileStringW(L"spots", key, L"", value, 128, ini);
	return swscanf(value, L"%f %f %f %d %u %d", &s->x, &s->y, &s->z, &s->heading, &s->mission, &s->section) == 6;
}

extern "C" {

int __cdecl port_spot_update(const PortSpot *here, int can_go, PortSpot *to) {
	s_here = *here;
	s_age = 0;
	if (s_wait <= 0) return 0;
	if (host_stage_index() != s_stage || (!can_go && --s_wait == 0)) {
		s_wait = 0;
		port_log("spot: not jumped to: %s\n", host_stage_index() != s_stage ? "another stage" : "the player couldn't go");
		return 0;
	}
	if (!can_go) return 0;
	s_wait = 0;
	*to = s_spot;
	port_log("spot: stage %d, jumped to %.1f, %.1f, %.1f from %.1f, %.1f, %.1f\n", s_stage, to->x, to->y, to->z, here->x, here->y, here->z);
	return 1;
}

void host_spot_frame(void) { if (s_age < 100) s_age++; }
void host_spot_opened(void) {
	s_saved = false;
	s_wait = 0;
	s_have = Read(host_stage_index(), &s_spot);
}

const char *host_spot_save_label(void) { return Stage() < 0 ? "Save Spot: Not Here" : s_saved ? "Save Spot: Saved" : "Save Spot"; }

const char *host_spot_jump_label(void) {
	return Stage() < 0 ? "Jump Back: Not Here" : s_have ? "Jump Back" : "Jump Back: No Spot";
}

void host_spot_save(void) {
	const WCHAR *ini = host_ini_path();
	WCHAR key[8], value[128];
	int stage = Stage();
	if (stage < 0 || !ini) return;
	_snwprintf(key, 8, L"%d", stage);
	_snwprintf(value, 128, L"%.3f %.3f %.3f %d %u %d", s_here.x, s_here.y, s_here.z, s_here.heading, s_here.mission, s_here.section);
	s_saved = WritePrivateProfileStringW(L"spots", key, value, ini) != 0;
	s_spot = s_here;
	s_have = true;                // (for this run even if it can't be written)
	port_log("spot: stage %d, %.1f, %.1f, %.1f facing %.0f %s\n", stage, s_here.x, s_here.y, s_here.z,
	         s_here.heading * 360.0 / 65536.0, s_saved ? "saved" : "can't be written");
}

int host_spot_jump(void) {
	int stage = Stage();
	if (stage < 0 || !s_have) return 0;
	s_stage = stage;
	s_wait = kWait;
	return 1;
}

}
