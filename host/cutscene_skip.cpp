/* host/cutscene_skip.cpp -- the pause menu's Skip Cutscene (host/pause_menu.cpp). The idea of
   skipping is JSRF-Recomp's v267 (from mstan's JSRFRecomp; no code taken). Asked each frame a
   scripted event plays (CEventPlayer::Exec0Event, under JSRF_PORT): after the menu asked
   (host_cutscene_skip_request), the event ends itself the way it does after its last frame
   (endEvent_MAYBE), so the mission goes on as it would. A request left when the event ended by
   itself is dropped when the next one begins.

   A cutscene of several events (the game's opening) is skipped whole: an event that begins within
   3 s of a skip is ended at once, and that counts as a skip in turn. A separate cutscene less than
   3 s after one skipped would go too.

   While parts are being skipped the screen is black between them (the game fades each one out and
   waits about 50 frames before the next): "Skipping cutscenes" shows at the bottom meanwhile, in
   the renderer's note box (render/overlay.h, g_xbox_note, as "Building Shaders"), from the first
   skip until 1.5 s after the last one (the gaps seen are 0.85 s).

   Each event's beginning is logged, with the time since the last one played, to set the 3 s by. */
#define WIN32_LEAN_AND_MEAN
#include "pad.h"
#include <stdlib.h>
#include <string.h>
#include "port_log.h"
#include "host.h"

static const DWORD kChain = 3000;   // an event beginning this soon after a skip goes too
static const DWORD kNote = 1500;    // "Skipping cutscenes" shown this long after the last skip

extern "C" char g_xbox_note[96];    // the renderer's note, bottom middle (render_host.c)
static const char kNoteText[] = "Skipping cutscenes";
static volatile DWORD s_noteSince;  // the last skip, while the note shows (0: none)

static void Note(DWORD now) {
	if (!s_noteSince) memcpy(g_xbox_note, kNoteText, sizeof kNoteText);
	s_noteSince = now ? now : 1;
}

static void NoteOff() {
	if (!s_noteSince) return;
	s_noteSince = 0;
	if (!strcmp(g_xbox_note, kNoteText)) g_xbox_note[0] = 0;
}

// each flip (d3d_present.c): the note goes once the skipping is over
extern "C" void host_skip_frame(void) {
	if (s_noteSince && GetTickCount() - s_noteSince >= kNote) NoteOff();
}

// the pause menu's Skip Cutscene: the event playing is skipped at its next frame
static volatile LONG s_request;
extern "C" void host_cutscene_skip_request(void) { InterlockedExchange(&s_request, 1); }

extern "C" int __cdecl port_cutscene_skip(const void *event, int id) {
	static const void *s_event;
	static int s_id = -1;
	static int s_fired;
	static DWORD s_last, s_skipped;
	DWORD now = GetTickCount();
	if (event != s_event || id != s_id) {   // the next part's player can take the freed one's place
		s_event = event;
		s_id = id;
		s_fired = 0;
		InterlockedExchange(&s_request, 0);   // a skip asked for the one that ended is not this one's
		if (s_last) port_log("cutscene: event %d begins, %lu ms after the last one played\n", id, (unsigned long)(now - s_last));
		else port_log("cutscene: event %d begins\n", id);
		if (s_skipped && now - s_skipped < kChain) {   // the next part of one skipped
			s_fired = 1;
			s_skipped = now;
			s_last = now;
			Note(now);
			port_log("cutscene: event %d skipped with the one before\n", id);
			return 1;
		}
		s_skipped = 0;
		NoteOff();   // a cutscene of its own: it plays
	}
	s_last = now;
	if (InterlockedExchange(&s_request, 0) && !s_fired) {
		s_fired = 1;
		s_skipped = now;
		Note(now);
		port_log("cutscene: event %d skipped (the pause menu)\n", id);
		return 1;
	}
	return 0;
}
