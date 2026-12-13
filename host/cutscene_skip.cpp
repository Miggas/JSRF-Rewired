/* host/cutscene_skip.cpp -- hold START for 1.3 s to skip a cutscene, as JSRF-Recomp's v267 (the
   idea from mstan's JSRFRecomp; no code taken). Asked each frame a scripted event plays
   (CEventPlayer::Exec0Event, under JSRF_PORT); the event then ends itself the way it does after
   its last frame (endEvent_MAYBE), so the mission goes on as it would. START must have been let go
   at least once since the event began, so a START held from before doesn't skip it, and only the
   time while the event plays counts.

   A cutscene of several events (the game's opening): a mission made only of cutscenes has a
   command (0xF9, CMission::startBlockingCall) that ends the whole mission when A or START is
   pressed, once its first event has been seen. A hold skip makes that command go too, for half a
   second after it (port_cutscene_skip_all), so the whole cutscene goes, the first time as well.
   Where there is no such command, the next event to begin within a second of a skip is armed while
   START stays held, so holding on skips each part in turn.

   [game] hold_skip=0 in jsrf_port.ini (RECOMP_HOLD_SKIP=0) turns it off. */
#define WIN32_LEAN_AND_MEAN
#include "pad.h"
#include <stdlib.h>
#include "port_log.h"

static DWORD s_skipped;   // when the last skip fired (0: none waiting for the mission)

extern "C" int __cdecl port_cutscene_skip(const void *event) {
	static int on = -1;
	static const void *s_event;
	static int s_armed, s_fired;
	static DWORD s_begin, s_last, s_lastSkip;
	if (on < 0) {
		const char *e = getenv("RECOMP_HOLD_SKIP");
		on = !(e && e[0] == '0');
	}
	if (!on) return 0;
	DWORD now = GetTickCount();
	if (event != s_event) {
		s_event = event;
		s_fired = 0;
		s_begin = 0;
		s_armed = s_lastSkip && now - s_lastSkip < 1000;   // the next part, START still held
	}
	if (now - s_last > 250) s_begin = 0;   // another event or a pause between: start again
	s_last = now;
	if (!host_pad_start_held()) { s_armed = 1; s_begin = 0; s_lastSkip = 0; return 0; }
	if (!s_armed || s_fired) return 0;
	if (!s_begin) { s_begin = now; return 0; }
	if (now - s_begin < 1333) return 0;
	s_fired = 1;
	s_lastSkip = now;
	s_skipped = now ? now : 1;
	port_log("cutscene skipped (START held)\n");
	return 1;
}

extern "C" int __cdecl port_cutscene_skip_all(void) {
	if (!s_skipped) return 0;
	DWORD age = GetTickCount() - s_skipped;
	s_skipped = 0;
	if (age > 500) return 0;
	port_log("cutscene skipped: the whole of it (its mission ends)\n");
	return 1;
}
