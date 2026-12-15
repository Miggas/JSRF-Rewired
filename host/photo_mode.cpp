/* host/photo_mode.cpp -- photo mode, as JSRF-Recomp's v313 (the game's holds and the camera's draw as
   JSRF-PC's photo mode found them, spriteice/JSRF-PC: its findings only, no code taken); written
   again for the port. The pause menu's Photo Mode asks for it (host_photo_request); the game's
   side (JSRF/Event/PortPhoto.cpp) holds the world with the game's own uncovered pause, flies the
   camera and leaves the 2D out, asking the controls here each frame (port_photo_input).

   The controls (any controller, or the keyboard): the left stick moves along the view, the right
   stick turns it (inverted as the right stick's camera is), RT / LT go up / down, RB four times as
   fast, LB a quarter; A takes a photo (the renderer saves the next frame, without the legend:
   render.c, photo_save, through xbox_PhotoShotTake), Y goes back to where photo mode started, B or
   Back leaves. The legend shows at the window's top left (render/overlay.h, g_xbox_legend).

   The press that chose Photo Mode counts for nothing: the controls wait until every button is let
   go. Meanwhile, and afterwards until each button that was down is let go, the game reads a
   controller at rest. */
#define WIN32_LEAN_AND_MEAN
#include "pad.h"
#include <stdlib.h>
#include <string.h>
#include "port_log.h"

extern "C" char g_xbox_legend[10][40];   // the renderer's (render_host.c)

static volatile LONG s_want;     // asked for, not left yet
static volatile LONG s_holding;  // the game holds the world for it
static volatile LONG s_shot;     // A: a photo of the next frame
static int s_armed;              // every button let go since it opened
static WORD s_prevButtons;
static BYTE s_prevAB;
static BYTE s_block[4];          // after it closes: what was down stays from the game

static const char *const kLegend[] = {
	"Photo Mode",
	"Left stick: move",
	"Right stick: look",
	"RT / LT: up / down",
	"RB: faster   LB: slower",
	"A: take a photo",
	"Y: back to the start",
	"B: leave",
};

static void Legend(int on) {
	memset(g_xbox_legend, 0, sizeof g_xbox_legend);
	if (on)
		for (size_t i = 0; i < sizeof kLegend / sizeof *kLegend && i < 10; i++)
			strncpy(g_xbox_legend[i], kLegend[i], sizeof g_xbox_legend[i] - 1);
}

static void Leave(const char *why) {
	InterlockedExchange(&s_want, 0);
	for (int p = 0; p < 4; p++) s_block[p] = 1;
	port_log("photo mode: %s\n", why);
}

static int AnyDown(const XINPUT_GAMEPAD *g) {
	if (g->wButtons) return 1;
	for (int i = 0; i < 8; i++)
		if (g->bAnalogButtons[i] > 30) return 1;
	return 0;
}

static float Axis(int v) {   // the dead zone out, and a gentle curve: fine moves near the middle
	float x = v / 32767.0f, a = x < 0 ? -x : x;
	if (a < 0.2f) return 0.0f;
	if (a > 1.0f) a = 1.0f;
	a = (a - 0.2f) / 0.8f;
	return (x < 0 ? -a : a) * a;
}

extern "C" {

// the pause menu's Photo Mode (pause_menu.cpp)
void host_photo_request(void) {
	s_armed = 0;
	InterlockedExchange(&s_shot, 0);
	InterlockedExchange(&s_want, 1);
	port_log("photo mode: asked for\n");
}

int host_photo_on(void) { return s_want || s_holding; }

// the game's read of a port: at rest while photo mode runs, and after it until let go
void host_photo_filter(DWORD port, PXINPUT_STATE state) {
	if (port >= 4) return;
	XINPUT_GAMEPAD *g = &state->Gamepad;
	if (s_want || s_holding) {
		s_block[port] = 1;
		memset(g, 0, sizeof *g);
		return;
	}
	if (s_block[port]) {
		if (AnyDown(g)) memset(g, 0, sizeof *g);
		else s_block[port] = 0;
	}
}

// the renderer's (render.c): 1 once for each photo asked for
int xbox_PhotoShotTake(void) { return (int)InterlockedExchange(&s_shot, 0); }

// the game's side (PortPhoto.cpp) -----------------------------------------------------------------

int __cdecl port_photo_want(void) { return s_want != 0; }

// it holds the world (1) or could not (0: not while the player can't be followed)
void __cdecl port_photo_started(int ok) {
	if (!ok) {
		Leave("not now (the camera isn't following the player)");
		return;
	}
	InterlockedExchange(&s_holding, 1);
	Legend(1);
	port_log("photo mode: the world held (left stick move, right stick look, A photo, B leave)\n");
}

void __cdecl port_photo_stopped(void) {
	InterlockedExchange(&s_holding, 0);
	Legend(0);
	port_log("photo mode: the world goes on\n");
}

int __cdecl port_photo_holding(void) { return s_holding != 0; }

// the controls of this frame: the sticks (-1..1, up and right positive), up / down (-1..1), the
// speed's factor and Y's reset; a photo or leaving is taken here
void __cdecl port_photo_input(float *lx, float *ly, float *rx, float *ry, float *up, float *speed, int *reset) {
	XINPUT_GAMEPAD m;
	XINPUT_STATE st;
	memset(&m, 0, sizeof m);
	for (DWORD p = 0; p < 4; p++) {   // every controller: the buttons together, the stick pushed furthest
		if (!host_pad_connected(p) || host_pad_read(p, &st) != 0) continue;
		const XINPUT_GAMEPAD *g = &st.Gamepad;
		m.wButtons |= g->wButtons;
		for (int i = 0; i < 8; i++)
			if (g->bAnalogButtons[i] > m.bAnalogButtons[i]) m.bAnalogButtons[i] = g->bAnalogButtons[i];
		if (abs(g->sThumbLX) > abs(m.sThumbLX)) m.sThumbLX = g->sThumbLX;
		if (abs(g->sThumbLY) > abs(m.sThumbLY)) m.sThumbLY = g->sThumbLY;
		if (abs(g->sThumbRX) > abs(m.sThumbRX)) m.sThumbRX = g->sThumbRX;
		if (abs(g->sThumbRY) > abs(m.sThumbRY)) m.sThumbRY = g->sThumbRY;
	}
	*lx = *ly = *rx = *ry = *up = 0.0f;
	*speed = 1.0f;
	*reset = 0;
	const BYTE *an = m.bAnalogButtons;
	BYTE ab = (BYTE)((an[XINPUT_GAMEPAD_A] > 30 ? 1 : 0) | (an[XINPUT_GAMEPAD_B] > 30 ? 2 : 0) | (an[XINPUT_GAMEPAD_Y] > 30 ? 4 : 0));
	WORD b = m.wButtons, pb = s_prevButtons;
	BYTE pab = s_prevAB;
	s_prevButtons = b;
	s_prevAB = ab;
	if (!s_armed) {   // the press that chose it: nothing until let go
		if (!AnyDown(&m)) s_armed = 1;
		return;
	}
	*lx = Axis(m.sThumbLX);
	*ly = Axis(m.sThumbLY);
	*rx = Axis(m.sThumbRX);
	*ry = Axis(m.sThumbRY);
	*up = (an[XINPUT_GAMEPAD_RIGHT_TRIGGER] - an[XINPUT_GAMEPAD_LEFT_TRIGGER]) / 255.0f;
	if (an[XINPUT_GAMEPAD_BLACK] > 30) *speed *= 4.0f;    // RB
	if (an[XINPUT_GAMEPAD_WHITE] > 30) *speed *= 0.25f;   // LB
	if ((ab & 4) && !(pab & 4)) *reset = 1;
	if ((ab & 1) && !(pab & 1)) {
		InterlockedExchange(&s_shot, 1);
		port_log("photo mode: a photo\n");
	}
	if (((ab & 2) && !(pab & 2)) || ((b & XINPUT_GAMEPAD_BACK) && !(pb & XINPUT_GAMEPAD_BACK)))
		Leave("left");
}

}
