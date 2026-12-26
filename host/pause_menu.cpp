/* host/pause_menu.cpp -- the pause menu: the Back button (the keyboard's Esc or Backspace) holds
   the game, while the player has control of the character or a cutscene plays, and offers Resume
   Game, Photo Mode, Settings and Quit. Up / down (d-pad or left stick) picks, A takes the pick; B
   or Back resumes. Quit opens the quit window (quit_window.cpp: Quit Game, Quit to Title, Return).
   Photo Mode starts photo mode (photo_mode.cpp) as the menu closes. Opened in a scripted cutscene, Photo Mode is
   Skip Cutscene instead: the cutscene ends itself, its parts with it (host/cutscene_skip.cpp).
   Opened in a cutscene (scripted, or a camera animation that has the player's controls), the list
   has no Settings.

   Settings opens its page (settings_menu.cpp, drawn by the renderer as tabs over a list): LB / RB
   (the keyboard's Q / E) the tab, up / down the row, left / right (or A) the choice, repeated while
   held; Y (the keyboard's C) shows or hides the help; B or Back goes back to the list.

   With [debug] menu=1 in jsrf_port.ini (RECOMP_DEBUG_MENU=1) the list has Debug too, a page with
   the information box (info_view.cpp), the collision view, the rails and the trigger zones
   (collision_view.c), named logs (port_log.cpp) and how a frame waits for its time (wait.c): A turns the picked one on or off (the zones and the wait: to
   the next choice), B or Back goes back to the list.

   The game says when it may open, each frame (port_pause_offer, under JSRF_PORT): CPlayerInput::
   Exec0Default when it reads a player's controller (the player has control) or a camera animation
   has taken a player's controls (a cutscene in the stage), and CEventPlayer::Exec0Event while a
   scripted cutscene plays. Not in the game's own menus, its pause screen, the clear screen or a
   load; and only in a story or versus mission (the title's demo runs one too). At the title it
   opens too (host_title_running), without Photo Mode; the quit window blocks Quit to Title there.

   Drawn by the renderer as the recomp's list menu (render/overlay.h: a title bar, a row each, the
   pick pulsing red); the game is held at the flip while it is open, as for the quit window
   (render.c, render_quit_hold, which reads the controllers through xbox_QuitDialogPoll, here
   through host_pause_poll). While it is open, and afterwards until each button that was down is
   let go, the game reads a controller at rest.
   At the title, LB + RB opens the mission select on the same menu (mission_select.cpp): page 2,
   the missions under their chapters (up / down a mission, left / right a chapter, the personal
   bests beside it), and page 3, "Start with" (the cans); A on it arms the pick for the next NEW
   GAME, B goes back a page. The game isn't held meanwhile: the menu reads the controllers from the
   game's own reads (host_pause_filter), the game seeing them at rest.

   [game] pause_menu=0 in jsrf_port.ini (RECOMP_PAUSE_MENU=0) turns it off: Back goes to the game. */
#define WIN32_LEAN_AND_MEAN
#include "pad.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "port_collision.h"
#include "port_info.h"
#include "port_log.h"
#include "profile.h"

enum { PAUSE_RESUME, PAUSE_PHOTO, PAUSE_SETTINGS, PAUSE_DEBUG, PAUSE_QUIT, PAUSE_COUNT };
static const char *const kItems[PAUSE_COUNT] = { "Resume Game", "Photo Mode", "Settings", "Debug", "Quit" };
enum { DEBUG_INFO, DEBUG_COLLISION, DEBUG_RAILS, DEBUG_ZONES, DEBUG_LOGS, DEBUG_WAIT, DEBUG_PROFILE, DEBUG_COUNT };   // the Debug page's rows
enum { PAGE_LIST, PAGE_SETTINGS, PAGE_MISSIONS, PAGE_CANS, PAGE_DEBUG };
static const char kSkip[] = "Skip Cutscene";   // in Photo Mode's place in a scripted cutscene
static const WORD kBack = XINPUT_GAMEPAD_BACK;

static volatile LONG s_open;
static volatile LONG s_sel;
static volatile LONG s_page;          // PAGE_: the list, Settings, the missions, "Start with", Debug
static int s_missionRow = -1;         // the mission picked on page 2 (and opened on next time)
static int s_items[PAUSE_COUNT];      // the list as opened: the items' ids
static volatile LONG s_count;
static volatile LONG s_offerFrames;   // flips left in which the game said the menu may open
static volatile LONG s_eventFrames;   // and in which a scripted cutscene played
static int s_inEvent;                 // the menu was opened in a scripted cutscene
static volatile LONG s_sceneFrames;   // and in which a camera animation had a player's controls

extern "C" const char *host_frame_wait_label(void);  // d3d_present.c
extern "C" void host_frame_wait_next(void);
extern "C" void host_cutscene_skip_request(void);   // cutscene_skip.cpp
static int s_off = -1;

// each controller port: what it had down last time, its stick's side, and whether it is kept from
// the game (or from the menu) until it is let go
static WORD s_prevButtons[4];
static BYTE s_prevAB[4];
static signed char s_prevX[4], s_prevY[4];
static DWORD s_repeatAt[4];   // left / right held: when it steps again
static BYTE s_prevShoulders[4];   // the game's read: LB and RB last time (the mission select)
static BYTE s_block[4];

extern "C" {
void host_settings_enter(void);       // settings_menu.cpp
void host_settings_tab(int d);
void host_settings_move(int d);
void host_settings_change(int d);
void host_settings_help(void);
int  host_title_running(void);        // mission_select.cpp
int  host_mission_menu_ok(void);
int  host_mission_count(void);
const char *host_mission_label(int row);
int  host_mission_pickable(int row);
const char *host_mission_cans(int i);
void host_mission_panel(int row);
void host_mission_arm(int row, int cans);
void host_mission_frame(void);
}

// the mission list's next pickable row from row, d rows a step (wrapping); chapter: to the next
// or the previous chapter's first mission instead
static int MissionStep(int row, int d, int chapter) {
	int n = host_mission_count();
	if (n <= 0) return 0;
	if (chapter) {
		int r = row;
		if (d < 0) {   // back to this chapter's heading, then to the one before it
			while (r > 0 && host_mission_label(r)[0] != '\x01') r--;
			r--;
			while (r > 0 && host_mission_label(r)[0] != '\x01') r--;
		} else {
			r++;
			while (r < n && host_mission_label(r)[0] != '\x01') r++;
		}
		if (r < 0 || r >= n) return row;
		while (r < n && !host_mission_pickable(r)) r++;
		return r < n ? r : row;
	}
	for (int i = 0; i < n; i++) {
		row = (row + d + n) % n;
		if (host_mission_pickable(row)) return row;
	}
	return row;
}

static int MissionPage() { return s_page == PAGE_MISSIONS || s_page == PAGE_CANS; }

// the Debug item is there: [debug] menu=1 in jsrf_port.ini
static int DebugMenu() {
	static int on = -1;
	if (on < 0) {
		const char *e = getenv("RECOMP_DEBUG_MENU");
		on = e && e[0] == '1';
	}
	return on;
}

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
	host_mission_panel(-1);
	for (int p = 0; p < 4; p++) s_block[p] = 1;   // every port: nothing to the game until let go
	InterlockedExchange(&s_open, 0);
	port_log("pause menu: %s\n", why);
}

// an item chosen (its id, not its row: the list has no Settings in a cutscene)
static void Take(int id) {
	switch (id) {
	case PAUSE_RESUME:
		Close("resume");
		break;
	case PAUSE_PHOTO:
		if (s_inEvent) {
			host_cutscene_skip_request();
			Close("skip the cutscene");
			break;
		}
		host_photo_request();   // photo_mode.cpp: the game takes it at its next frame
		Close("photo mode");
		break;
	case PAUSE_SETTINGS:
		host_settings_enter();
		InterlockedExchange(&s_page, PAGE_SETTINGS);
		port_log("pause menu: settings\n");
		break;
	case PAUSE_DEBUG:
		InterlockedExchange(&s_sel, 0);
		InterlockedExchange(&s_page, PAGE_DEBUG);
		port_log("pause menu: debug\n");
		break;
	case PAUSE_QUIT:
		// the quit window, opened before this closes: the game stays held between them
		host_quit_window_open();
		InterlockedExchange(&s_open, 0);
		port_log("pause menu: quit window\n");
		break;
	default:
		port_log("pause menu: %s is not made yet\n", kItems[id]);
		break;
	}
}

extern "C" {

int host_stage_running(void);   // quit_window.cpp: the sequence is in a story or versus mission

// the game held for the menu: not for the mission select, which the title runs on behind
int host_pause_open(void) { return s_open != 0 && !MissionPage(); }

// One port's state while the menu is open (the game held): up / down, left / right, A, B, Back, and
// LB / RB on the Settings page
void host_pause_poll(DWORD port, const XINPUT_GAMEPAD *g) {
	if (port >= 4 || !s_open) return;
	const BYTE *an = g->bAnalogButtons;
	BYTE ab = (BYTE)((an[XINPUT_GAMEPAD_A] > 30 ? 1 : 0) | (an[XINPUT_GAMEPAD_B] > 30 ? 2 : 0)
	               | (an[XINPUT_GAMEPAD_WHITE] > 30 ? 4 : 0) | (an[XINPUT_GAMEPAD_BLACK] > 30 ? 8 : 0)
	               | (an[XINPUT_GAMEPAD_Y] > 30 ? 16 : 0));
	int lx = g->sThumbLX, ly = g->sThumbLY;
	int sx = lx > 16000 ? 1 : lx < -16000 ? -1 : (lx > -8000 && lx < 8000) ? 0 : s_prevX[port];
	int sy = ly > 16000 ? 1 : ly < -16000 ? -1 : (ly > -8000 && ly < 8000) ? 0 : s_prevY[port];
	WORD b = g->wButtons, pb = s_prevButtons[port];
	BYTE pab = s_prevAB[port];
	int psx = s_prevX[port], psy = s_prevY[port];
	s_prevButtons[port] = b;
	s_prevAB[port] = ab;
	s_prevX[port] = (signed char)sx;
	s_prevY[port] = (signed char)sy;
	if (s_block[port]) {   // still the press that opened it
		if (!AnyDown(g)) s_block[port] = 0;
		return;
	}
#define PRESSED(bit) ((b & (bit)) && !(pb & (bit)))
#define PRESSED_AB(bit) ((ab & (bit)) && !(pab & (bit)))
	int up = PRESSED(XINPUT_GAMEPAD_DPAD_UP) || (sy > 0 && psy <= 0);
	int down = PRESSED(XINPUT_GAMEPAD_DPAD_DOWN) || (sy < 0 && psy >= 0);
	int back = PRESSED_AB(2) || PRESSED(kBack);
	if (s_page == PAGE_MISSIONS) {   // the missions
		int hx = (b & XINPUT_GAMEPAD_DPAD_LEFT) || sx < 0 ? -1 : (b & XINPUT_GAMEPAD_DPAD_RIGHT) || sx > 0 ? 1 : 0;
		int was = (pb & XINPUT_GAMEPAD_DPAD_LEFT) || psx < 0 ? -1 : (pb & XINPUT_GAMEPAD_DPAD_RIGHT) || psx > 0 ? 1 : 0;
		LONG sel = s_sel;
		if (up) sel = MissionStep(sel, -1, 0);
		if (down) sel = MissionStep(sel, 1, 0);
		if (hx && hx != was) sel = MissionStep(sel, hx, 1);
		InterlockedExchange(&s_sel, sel);
		host_mission_panel(sel);
		if (back) {
			Close("mission select closed");
		} else if (PRESSED_AB(1) && host_mission_pickable(sel)) {
			s_missionRow = sel;
			InterlockedExchange(&s_sel, 0);
			InterlockedExchange(&s_page, PAGE_CANS);
			host_mission_panel(-1);
		}
		return;
	}
	if (s_page == PAGE_CANS) {   // "Start with"
		LONG sel = s_sel;
		if (up) sel = (sel + 2) % 3;
		if (down) sel = (sel + 1) % 3;
		InterlockedExchange(&s_sel, sel);
		if (back) {
			InterlockedExchange(&s_sel, s_missionRow);
			InterlockedExchange(&s_page, PAGE_MISSIONS);
		} else if (PRESSED_AB(1)) {
			host_mission_arm(s_missionRow, (int)sel);
			Close("a mission armed");
		}
		return;
	}
	if (s_page == PAGE_SETTINGS) {
		// left / right: once on the press, then again every 80 ms after 400 ms held
		int hx = (b & XINPUT_GAMEPAD_DPAD_LEFT) || sx < 0 ? -1 : (b & XINPUT_GAMEPAD_DPAD_RIGHT) || sx > 0 ? 1 : 0;
		int was = (pb & XINPUT_GAMEPAD_DPAD_LEFT) || psx < 0 ? -1 : (pb & XINPUT_GAMEPAD_DPAD_RIGHT) || psx > 0 ? 1 : 0;
		DWORD now = GetTickCount();
		int step = 0;
		if (hx && hx != was) { step = hx; s_repeatAt[port] = now + 400; }
		else if (hx && (int)(now - s_repeatAt[port]) >= 0) { step = hx; s_repeatAt[port] = now + 80; }
		if (back) {
			InterlockedExchange(&s_page, PAGE_LIST);
			port_log("pause menu: back from the settings\n");
			return;
		}
		if (PRESSED_AB(16)) host_settings_help();
		if (PRESSED_AB(4)) host_settings_tab(-1);
		if (PRESSED_AB(8)) host_settings_tab(1);
		if (up) host_settings_move(-1);
		if (down) host_settings_move(1);
		if (step) host_settings_change(step);
		else if (PRESSED_AB(1)) host_settings_change(1);
		return;
	}
	if (s_page == PAGE_DEBUG) {
		LONG sel = s_sel;
		if (up) sel = (sel + DEBUG_COUNT - 1) % DEBUG_COUNT;
		if (down) sel = (sel + 1) % DEBUG_COUNT;
		InterlockedExchange(&s_sel, sel);
		if (back) {
			LONG row = 0;
			while (row < s_count - 1 && s_items[row] != PAUSE_DEBUG) row++;
			InterlockedExchange(&s_sel, row);
			InterlockedExchange(&s_page, PAGE_LIST);
		} else if (PRESSED_AB(1)) {
			if (sel == DEBUG_COLLISION) host_collision_view_toggle();
			else if (sel == DEBUG_RAILS) host_rails_view_toggle();
			else if (sel == DEBUG_ZONES) host_zones_next();
			else if (sel == DEBUG_INFO) host_info_toggle();
			else if (sel == DEBUG_WAIT) host_frame_wait_next();
			else if (sel == DEBUG_PROFILE) host_profile_toggle();
			else host_named_logs_toggle();
			port_log("debug menu: information %s, collision view %s, rails %s, zones %s, named logs %s, frame wait %s, profile %s\n",
			         port_info_shown() ? "on" : "off", port_collision_view() ? "on" : "off", port_rails_view() ? "on" : "off",
			         host_zones_label(), host_named_logs() ? "on" : "off", host_frame_wait_label(), g_profile_on ? "on" : "off");
		}
		return;
	}
	LONG sel = s_sel, n = s_count;
	if (up) sel = (sel + n - 1) % n;
	if (down) sel = (sel + 1) % n;
	InterlockedExchange(&s_sel, sel);
	if (back)
		Close("resume");
	else if (PRESSED_AB(1))
		Take(s_items[sel]);
#undef PRESSED
#undef PRESSED_AB
}

// an item in the list as it opens: at the title no Photo Mode, in a cutscene no Settings
static int Listed(int id, int title) {
	if (id == PAUSE_PHOTO) return !title;
	if (id == PAUSE_SETTINGS) return title || !(s_inEvent || s_sceneFrames > 0);
	return id != PAUSE_DEBUG || DebugMenu();
}

// the game's read of a port: Back opens the menu while a stage or the title runs
void host_pause_filter(DWORD port, PXINPUT_STATE state) {
	if (port >= 4 || Off()) return;
	XINPUT_GAMEPAD *g = &state->Gamepad;
	if (s_open && MissionPage()) {   // the mission select: read here, the title going on at rest
		host_pause_poll(port, g);
		memset(g, 0, sizeof *g);
		return;
	}
	WORD b = g->wButtons, pb = s_prevButtons[port];
	s_prevButtons[port] = b;
	BYTE sh = (BYTE)((g->bAnalogButtons[XINPUT_GAMEPAD_WHITE] > 30 ? 1 : 0) | (g->bAnalogButtons[XINPUT_GAMEPAD_BLACK] > 30 ? 2 : 0));
	BYTE psh = s_prevShoulders[port];
	s_prevShoulders[port] = sh;
	if (s_block[port]) {
		if (AnyDown(g)) {
			memset(g, 0, sizeof *g);
			return;
		}
		s_block[port] = 0;
	}
	if (!s_open && sh == 3 && psh != 3 && host_mission_menu_ok()) {   // LB + RB at the title
		for (int p = 0; p < 4; p++) s_block[p] = 1;
		int row = s_missionRow >= 0 ? s_missionRow : MissionStep(-1, 1, 0);
		InterlockedExchange(&s_sel, row);
		InterlockedExchange(&s_page, PAGE_MISSIONS);
		InterlockedExchange(&s_open, 1);
		host_mission_panel(row);
		port_log("mission select: open (up / down a mission, left / right a chapter, A chooses, B closes)\n");
	}
	int title = host_title_running();
	if (!s_open && (b & kBack) && !(pb & kBack) && (title || (s_offerFrames > 0 && host_stage_running()))) {
		for (int p = 0; p < 4; p++) s_block[p] = 1;   // what is down now stays from the menu and the game
		InterlockedExchange(&s_sel, PAUSE_RESUME);
		InterlockedExchange(&s_page, PAGE_LIST);
		s_inEvent = !title && s_eventFrames > 0;
		int n = 0;
		for (int i = 0; i < PAUSE_COUNT; i++)
			if (Listed(i, title)) s_items[n++] = i;
		InterlockedExchange(&s_count, n);
		InterlockedExchange(&s_open, 1);
		port_log("pause menu: open%s (up / down, A chooses, B or Back resumes)\n", title ? " at the title" : "");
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
// (CPlayerInput::Exec0Default) a camera animation has a player's controls: a cutscene in the stage
void __cdecl port_pause_offer_scene(void) {
	InterlockedExchange(&s_offerFrames, 2);
	InterlockedExchange(&s_sceneFrames, 2);
}

// each flip: the offer stays while the game keeps making it
void host_pause_frame(void) {
	if (s_offerFrames > 0) InterlockedDecrement(&s_offerFrames);
	if (s_eventFrames > 0) InterlockedDecrement(&s_eventFrames);
	if (s_sceneFrames > 0) InterlockedDecrement(&s_sceneFrames);
	host_mission_frame();
}

// the renderer's list menu (render/overlay.h)
int xbox_ListMenuOpen(void) { return s_open != 0 && s_page != PAGE_SETTINGS; }
int xbox_SettingsOpen(void) { return s_open != 0 && s_page == PAGE_SETTINGS; }
int xbox_ListMenuCount(void) { return s_page == PAGE_MISSIONS ? host_mission_count() : s_page == PAGE_CANS ? 3 : s_page == PAGE_DEBUG ? DEBUG_COUNT : (int)s_count; }
int xbox_ListMenuSel(void) { return (int)s_sel; }
int xbox_ListMenuPickable(int i) {
	if (s_page == PAGE_MISSIONS) return host_mission_pickable(i);
	return i >= 0 && i < xbox_ListMenuCount();
}
// the list's box as see-through as Menu Transparency leaves it: not the mission select's
int xbox_ListMenuClear(void) { return !MissionPage(); }
const char *xbox_ListMenuTitle(void) { return s_page == PAGE_MISSIONS ? "Mission Select" : s_page == PAGE_CANS ? "Start with" : s_page == PAGE_DEBUG ? "Debug" : "Paused"; }
const char *xbox_ListMenuItem(int i) {
	if (s_page == PAGE_MISSIONS) return host_mission_label(i);
	if (s_page == PAGE_CANS) return host_mission_cans(i);
	if (s_page == PAGE_DEBUG) {
		if (i == DEBUG_COLLISION) return port_collision_view() ? "Collision View: On" : "Collision View: Off";
		if (i == DEBUG_INFO) return port_info_shown() ? "Information: On" : "Information: Off";
		if (i == DEBUG_ZONES) {
			static char row[32];
			_snprintf(row, sizeof row - 1, "Zones: %s", host_zones_label());
			return row;
		}
		if (i == DEBUG_RAILS) return port_rails_view() ? "Rails: On" : "Rails: Off";
		if (i == DEBUG_WAIT) {
			static char row[32];
			_snprintf(row, sizeof row - 1, "Frame Wait: %s", host_frame_wait_label());
			return row;
		}
		if (i == DEBUG_PROFILE) return g_profile_on ? "Profile: On" : "Profile: Off";
		return host_named_logs() ? "Named Logs: On" : "Named Logs: Off";
	}
	if (i < 0 || i >= s_count) return "";
	int id = s_items[i];
	if (id == PAUSE_PHOTO && s_inEvent) return kSkip;
	return kItems[id];
}

}
