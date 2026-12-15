/* host/quit_window.cpp -- the quit window: clicking both sticks (L3 + R3; the keyboard's F + G)
   holds the game and asks "Quit the game?": Quit Game, Quit to Title (while a stage runs) or
   Return. Left / right (d-pad or left stick) picks, A takes the pick, B returns. As JSRF-Recomp's
   (its v250 and v278b); written again for the port, without its list menu and photo mode.

   The renderer draws the window (render/overlay.h) and holds the game at the flip while it is open
   (render.c, render_quit_hold: the last frame shown again, the controllers read from here, through
   xbox_QuitDialogPoll); the mixer is silent meanwhile (sound_out.c, g_xbox_game_held). While the
   window is open, and afterwards until each button that was down is let go, the game reads a
   controller at rest.

   Quit to Title is the game's own way back from a stage (CMission::gameOverIfDeadOrLost_4, a
   game over's "quit"): the sequence's next state, global 0x199, is the title (10), and the mission
   goes to its end state 0x63. The mission offers it each frame it runs (port_quit_title_offer, from
   CMission::Exec0Default under JSRF_PORT) and takes the choice there (port_quit_title_taken);
   the sequence says when that mission is a story or versus one (port_quit_title_stage, from
   CActSequence::Exec0Default), as the title screen runs a mission behind it too.
   [game] quit_window=0 in jsrf_port.ini (RECOMP_QUIT_COMBO=0) turns the window off. */
#define WIN32_LEAN_AND_MEAN
#include "pad.h"
#include <stdlib.h>
#include <string.h>
#include "port_log.h"
#include "host.h"

enum { QUIT_GAME, QUIT_TITLE, QUIT_RETURN };
static const WORD kSticks = XINPUT_GAMEPAD_LEFT_THUMB | XINPUT_GAMEPAD_RIGHT_THUMB;

static volatile LONG s_open;
static volatile LONG s_sel = QUIT_RETURN;
static volatile LONG s_titleFrames;   // flips left in which a mission ran
static volatile LONG s_stageFrames;   // and in which the sequence was in a story or versus mission
static volatile LONG s_titleReq;
static int s_off = -1;

// each controller port: what it had down last time, its stick's side, and whether it is kept
// from the game until it is let go (the press that closed the window)
static WORD s_prevButtons[4];
static BYTE s_prevAB[4];
static signed char s_prevX[4];
static BYTE s_block[4];

static int TitleOK() { return s_titleFrames > 0 && s_stageFrames > 0; }

static int Off() {
	if (s_off < 0) {
		const char *e = getenv("RECOMP_QUIT_COMBO");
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

static void Close(const char *why) {
	for (int p = 0; p < 4; p++) s_block[p] = 1;   // every port: nothing to the game until let go
	InterlockedExchange(&s_open, 0);
	port_log("quit window: %s\n", why);
}

// One port's state, while the window is open: left / right, A, B
static void Step(DWORD port, const XINPUT_GAMEPAD *g) {
	BYTE ab = (BYTE)((g->bAnalogButtons[XINPUT_GAMEPAD_A] > 30 ? 1 : 0) | (g->bAnalogButtons[XINPUT_GAMEPAD_B] > 30 ? 2 : 0));
	int lx = g->sThumbLX;
	int sx = lx > 16000 ? 1 : lx < -16000 ? -1 : (lx > -8000 && lx < 8000) ? 0 : s_prevX[port];
	WORD b = g->wButtons, pb = s_prevButtons[port];
	BYTE pab = s_prevAB[port];
	int psx = s_prevX[port];
	s_prevButtons[port] = b;
	s_prevAB[port] = ab;
	s_prevX[port] = (signed char)sx;
	if (s_block[port]) {   // still the press that opened it
		if (!AnyDown(g)) s_block[port] = 0;
		return;
	}
	int titleOK = TitleOK();
	int left = ((b & XINPUT_GAMEPAD_DPAD_LEFT) && !(pb & XINPUT_GAMEPAD_DPAD_LEFT)) || (sx < 0 && psx >= 0);
	int right = ((b & XINPUT_GAMEPAD_DPAD_RIGHT) && !(pb & XINPUT_GAMEPAD_DPAD_RIGHT)) || (sx > 0 && psx <= 0);
	LONG sel = s_sel;
	if (left && sel > QUIT_GAME) sel = (sel == QUIT_RETURN && !titleOK) ? QUIT_GAME : sel - 1;
	if (right && sel < QUIT_RETURN) sel = (sel == QUIT_GAME && !titleOK) ? QUIT_RETURN : sel + 1;
	InterlockedExchange(&s_sel, sel);
	if ((ab & 2) && !(pab & 2)) {
		Close("back to the game");
	} else if ((ab & 1) && !(pab & 1)) {
		if (sel == QUIT_GAME) {
			port_log("[EXIT] quit from the quit window\n");
			TerminateProcess(GetCurrentProcess(), 0);
		} else if (sel == QUIT_TITLE && titleOK) {
			InterlockedExchange(&s_titleReq, 1);
			Close("quit to the title");
		} else if (sel == QUIT_RETURN) {
			Close("back to the game");
		}
	}
}

extern "C" {

// the pause menu's Quit (pause_menu.cpp): the window opens over the held game, Return picked; the A
// that chose it is kept from the window until let go
void host_quit_window_open(void) {
	for (int p = 0; p < 4; p++) s_block[p] = 1;
	InterlockedExchange(&s_sel, QUIT_RETURN);
	InterlockedExchange(&s_open, 1);
	port_log("quit window: open from the pause menu\n");
}

// the renderer's (render.c, render/overlay.h)
int xbox_QuitDialogOpen(void) { return s_open != 0; }
int xbox_DialogOpen(void) { return s_open != 0 || host_pause_open(); }   // and the pause menu
int xbox_QuitDialogSel(void) { return (int)s_sel; }
int xbox_QuitTitleOK(void) { return TitleOK(); }

// the game is held and reads nothing: every port is read here, for the window or the pause menu
void xbox_QuitDialogPoll(void) {
	XINPUT_STATE st;
	for (DWORD p = 0; p < 4; p++)
		if (host_pad_connected(p) && host_pad_read(p, &st) == 0) {
			if (s_open) Step(p, &st.Gamepad);
			else host_pause_poll(p, &st.Gamepad);
		}
}

// the sequence is in a story or versus mission (the pause menu opens only then: pause_menu.cpp). The
// mission's own offer isn't asked: in a scripted cutscene the mission runs its event mode, which
// doesn't make it
int host_stage_running(void) { return s_stageFrames > 0; }

// the game's read of a port
void host_quit_filter(DWORD port, PXINPUT_STATE state) {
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
	if (!s_open && (b & kSticks) == kSticks && (pb & kSticks) != kSticks) {
		s_block[port] = 1;
		InterlockedExchange(&s_sel, QUIT_RETURN);
		InterlockedExchange(&s_open, 1);
		port_log("quit window: open (left / right, A chooses, B returns)\n");
	}
	if (s_open) memset(g, 0, sizeof *g);
}

// each flip: Quit to Title stays offered while the mission and the sequence keep saying so
void host_quit_frame(void) {
	if (s_titleFrames > 0) InterlockedDecrement(&s_titleFrames);
	if (s_stageFrames > 0) InterlockedDecrement(&s_stageFrames);
}

// the game's (CMission::Exec0Default, under JSRF_PORT)
void __cdecl port_quit_title_offer(void) { InterlockedExchange(&s_titleFrames, 2); }
// (CActSequence::Exec0Default: the title screen runs a mission too, so only a story or versus one)
void __cdecl port_quit_title_stage(void) { InterlockedExchange(&s_stageFrames, 2); }
int __cdecl port_quit_title_taken(void) { return (int)InterlockedExchange(&s_titleReq, 0); }

}
