/* host/pause_menu.cpp -- the pause menu: the Back button (the keyboard's Esc or Backspace) holds
   the game, while the player has control of the character or a cutscene plays, and offers Resume Game, Photo Mode, Settings and Quit. Up / down
   (d-pad or left stick) picks, A takes the pick; B or Back resumes. Quit opens the quit window
   (quit_window.cpp: Quit Game, Quit to Title, Return). Photo Mode and Settings are not made yet:
   picking them does nothing. Opened in a scripted cutscene, Photo Mode is
   Skip Cutscene instead: the cutscene (with its parts) ends as the hold-START skip ends it
   (host/cutscene_skip.cpp).

   The game says when it may open, each frame (port_pause_offer, under JSRF_PORT): CPlayerInput::
   Exec0Default when it reads a player's controller (the player has control) or a camera animation
   has taken a player's controls (a cutscene in the stage), and CEventPlayer::Exec0Event while a
   scripted cutscene plays. Not in the game's own menus, its pause screen, the clear screen or a
   load; and only in a story or versus mission (the title's demo runs one too).

   Drawn by the renderer as the recomp's list menu (render/overlay.h: a title bar, a row each, the
   pick pulsing red); the game is held at the flip while it is open, as for the quit window
   (render.c, render_quit_hold, which reads the controllers through xbox_QuitDialogPoll, here
   through host_pause_poll). While it is open, and afterwards until each button that was down is
   let go, the game reads a controller at rest.
   [game] pause_menu=0 in jsrf_port.ini (RECOMP_PAUSE_MENU=0) turns it off: Back goes to the game. */
#define WIN32_LEAN_AND_MEAN
#include "pad.h"
#include <stdlib.h>
#include <string.h>
#include "port_log.h"

enum { PAUSE_RESUME, PAUSE_PHOTO, PAUSE_SETTINGS, PAUSE_QUIT, PAUSE_COUNT };
static const char *const kItems[PAUSE_COUNT] = { "Resume Game", "Photo Mode", "Settings", "Quit" };
static const char kSkip[] = "Skip Cutscene";   // in Photo Mode's place in a scripted cutscene
static const WORD kBack = XINPUT_GAMEPAD_BACK;

static volatile LONG s_open;
static volatile LONG s_sel;
static volatile LONG s_offerFrames;   // flips left in which the game said the menu may open
static volatile LONG s_eventFrames;   // and in which a scripted cutscene played
static int s_inEvent;                 // the menu was opened in a scripted cutscene

extern "C" void host_cutscene_skip_request(void);   // cutscene_skip.cpp
static int s_off = -1;

// each controller port: what it had down last time, its stick's side, and whether it is kept from
// the game (or from the menu) until it is let go
static WORD s_prevButtons[4];
static BYTE s_prevAB[4];
static signed char s_prevY[4];
static BYTE s_block[4];

static int Off() {
	if (s_off < 0) {
		const char *e = getenv("RECOMP_PAUSE_MENU");
		s_off = e && e[0] == '0';
	}
	return s_off;
}

static int AnyDown(const XINPUT_GAMEPAD *g) {
	if (g->wButtons) return 1;
	for (int i = 0; i < 8; i++)
		if (g->bAnalogButtons[i] > 30) return 1;
	return 0;
}

extern "C" void host_quit_window_open(void);   // quit_window.cpp

static void Close(const char *why) {
	for (int p = 0; p < 4; p++) s_block[p] = 1;   // every port: nothing to the game until let go
	InterlockedExchange(&s_open, 0);
	port_log("pause menu: %s\n", why);
}

static void Take(LONG sel) {
	switch (sel) {
	case PAUSE_RESUME:
		Close("resume");
		break;
	case PAUSE_PHOTO:
		if (s_inEvent) {
			host_cutscene_skip_request();
			Close("skip the cutscene");
			break;
		}
		port_log("pause menu: %s is not made yet\n", kItems[sel]);
		break;
	case PAUSE_QUIT:
		// the quit window, opened before this closes: the game stays held between them
		host_quit_window_open();
		InterlockedExchange(&s_open, 0);
		port_log("pause menu: quit window\n");
		break;
	default:
		port_log("pause menu: %s is not made yet\n", kItems[sel]);
		break;
	}
}

extern "C" {

int host_stage_running(void);   // quit_window.cpp: the sequence is in a story or versus mission

int host_pause_open(void) { return s_open != 0; }

// One port's state while the menu is open (the game held): up / down, A, B, Back
void host_pause_poll(DWORD port, const XINPUT_GAMEPAD *g) {
	if (port >= 4 || !s_open) return;
	BYTE ab = (BYTE)((g->bAnalogButtons[XINPUT_GAMEPAD_A] > 30 ? 1 : 0) | (g->bAnalogButtons[XINPUT_GAMEPAD_B] > 30 ? 2 : 0));
	int ly = g->sThumbLY;
	int sy = ly > 16000 ? 1 : ly < -16000 ? -1 : (ly > -8000 && ly < 8000) ? 0 : s_prevY[port];
	WORD b = g->wButtons, pb = s_prevButtons[port];
	BYTE pab = s_prevAB[port];
	int psy = s_prevY[port];
	s_prevButtons[port] = b;
	s_prevAB[port] = ab;
	s_prevY[port] = (signed char)sy;
	if (s_block[port]) {   // still the press that opened it
		if (!AnyDown(g)) s_block[port] = 0;
		return;
	}
	int up = ((b & XINPUT_GAMEPAD_DPAD_UP) && !(pb & XINPUT_GAMEPAD_DPAD_UP)) || (sy > 0 && psy <= 0);
	int down = ((b & XINPUT_GAMEPAD_DPAD_DOWN) && !(pb & XINPUT_GAMEPAD_DPAD_DOWN)) || (sy < 0 && psy >= 0);
	LONG sel = s_sel;
	if (up) sel = (sel + PAUSE_COUNT - 1) % PAUSE_COUNT;
	if (down) sel = (sel + 1) % PAUSE_COUNT;
	InterlockedExchange(&s_sel, sel);
	if (((ab & 2) && !(pab & 2)) || ((b & kBack) && !(pb & kBack)))
		Close("resume");
	else if ((ab & 1) && !(pab & 1))
		Take(sel);
}

// the game's read of a port: Back opens the menu while a stage runs
void host_pause_filter(DWORD port, PXINPUT_STATE state) {
	if (port >= 4 || Off()) return;
	XINPUT_GAMEPAD *g = &state->Gamepad;
	WORD b = g->wButtons, pb = s_prevButtons[port];
	s_prevButtons[port] = b;
	if (s_block[port]) {
		if (AnyDown(g)) {
			memset(g, 0, sizeof *g);
			return;
		}
		s_block[port] = 0;
	}
	if (!s_open && (b & kBack) && !(pb & kBack) && s_offerFrames > 0 && host_stage_running()) {
		for (int p = 0; p < 4; p++) s_block[p] = 1;   // what is down now stays from the menu and the game
		InterlockedExchange(&s_sel, PAUSE_RESUME);
		s_inEvent = s_eventFrames > 0;
		InterlockedExchange(&s_open, 1);
		port_log("pause menu: open (up / down, A chooses, B or Back resumes)\n");
	}
	if (s_open) memset(g, 0, sizeof *g);
}

// the game's (CPlayerInput::Exec0Default, CEventPlayer::Exec0Event, under JSRF_PORT): it may open;
// the event player's: and a scripted cutscene plays
void __cdecl port_pause_offer(void) { InterlockedExchange(&s_offerFrames, 2); }
void __cdecl port_pause_offer_cutscene(void) {
	InterlockedExchange(&s_offerFrames, 2);
	InterlockedExchange(&s_eventFrames, 2);
}

// each flip: the offer stays while the game keeps making it
void host_pause_frame(void) {
	if (s_offerFrames > 0) InterlockedDecrement(&s_offerFrames);
	if (s_eventFrames > 0) InterlockedDecrement(&s_eventFrames);
}

// the renderer's list menu (render/overlay.h)
int xbox_ListMenuOpen(void) { return s_open != 0; }
int xbox_ListMenuCount(void) { return PAUSE_COUNT; }
int xbox_ListMenuSel(void) { return (int)s_sel; }
int xbox_ListMenuPickable(int i) { return i >= 0 && i < PAUSE_COUNT; }
const char *xbox_ListMenuTitle(void) { return "Paused"; }
const char *xbox_ListMenuItem(int i) {
	if (i == PAUSE_PHOTO && s_inEvent) return kSkip;
	return i >= 0 && i < PAUSE_COUNT ? kItems[i] : "";
}

}
