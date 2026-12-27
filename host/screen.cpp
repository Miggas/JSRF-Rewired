/* host/screen.cpp -- the game's screen at the shape it is shown at. The game was made for a 640x480
   screen; here it gets one as wide as the shape needs (W x 480: 854 at 16:9, 768 at 16:10, 1120 at
   21:9), which it builds its device, viewport and projection from (JSRF/Musashi.cpp, CMusashi::Init;
   MUSASHI/DeviceLights.cpp, setViewport and SetProjection, under JSRF_PORT): the 3D is drawn wider,
   keeping the game's vertical view (more is seen at the sides), and its own culling follows.

   The 2D (the HUD, menus, text: drawn pre-transformed, in the 640-wide layout the game was made
   for) is placed in the middle of the wide screen: the passthrough program that draws
   pre-transformed vertices adds the offset when drawing into the screen (XDK/D3D/vshader.cpp,
   CommonSetPassthroughProgram, and the swap's copy takes it back: present.cpp), unless the game
   draws across the whole wide screen (port_screen_2d_full: CMGameGL::DrawScreenQuad, the shadows'
   darkening, and full-screen fades). Pieces of the HUD can move to the screen's edges from here
   (to come).

   W is the even width nearest 480 x the shape (854 at 16:9), and the window shows the frame at
   the shape itself (the difference is under a thousandth: no bars). */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "port_log.h"
#include "../os/os.h"

static unsigned s_width = 640;
static volatile LONG s_full;   // nesting of "drawn across the whole screen"

// The setting ([video] widescreen: off, auto, or w:h; 16:9 is a w:h): the screen's width
extern "C" void window_SetFrameSize(unsigned w, unsigned h);   // render/window.c

extern "C" void host_screen_init(const char *setting) {
	double a = 4.0 / 3.0, x = 0, y = 0;
	if (setting && !_stricmp(setting, "auto")) {
		int sw, sh;
		if (os_screen_size(&sw, &sh)) a = (double)sw / sh;
	} else if (setting && sscanf(setting, "%lf%*[:x/]%lf", &x, &y) == 2 && x > 0 && y > 0)
		a = x / y;
	if (!(a > 4.0 / 3.0 + 1e-6)) a = 4.0 / 3.0;
	if (a > 3.0) a = 3.0;
	s_width = (unsigned)(240.0 * a + 0.5) * 2u;
	if (s_width < 640) s_width = 640;
	window_SetFrameSize(s_width, 480);   // the window takes frames of this size from the GPU
	if (s_width != 640) {
		char s[64];
		_snprintf(s, sizeof s, "%.6f:1", a);   // the window's shape (render/window.c)
		os_setenv("RECOMP_ASPECT", s);
	}
	port_log("screen: %ux480 (%s)%s\n", s_width, setting ? setting : "off",
	         s_width != 640 ? ", the 2D in its middle" : "");
}

extern "C" unsigned __cdecl port_screen_width(void) { return s_width; }

// Where the 640-wide 2D layout starts in a surface of this size: the screen's middle, or 0 for any
// other surface (textures drawn into) and while the game draws across the whole screen
extern "C" float __cdecl port_screen_2d_x_for(unsigned long w, unsigned long h) {
	if (s_full || s_width == 640 || w != s_width || h != 480) return 0.0f;
	return (float)(s_width - 640u) * 0.5f;
}

// A HUD piece anchored to the left (-1) or right (+1) edge of the wide screen (JSRF/Hud/PortHud.hpp):
// what it draws now moves by half the width the screen gains (Direct3D's screen-space offset, which
// moves pre-transformed and 3D draws alike), and the text it adds, drawn later, by as much
extern "C" void __stdcall D3DDevice_SetScreenSpaceOffset(float x, float y);
static int s_hudSide;
static float s_hudDx, s_hudDy;
static void HudOffset() {
	D3DDevice_SetScreenSpaceOffset((float)s_hudSide * (float)(s_width - 640u) * 0.5f + s_hudDx, s_hudDy);
}
extern "C" void __cdecl port_hud_anchor(int side) {
	if (side == s_hudSide) return;
	s_hudSide = side;
	if (s_width != 640) HudOffset();
}

// The HUD's size (Settings' HUD Scale, [game] hud_scale: 0.5 - 1.5, 1 as the game has it): each
// anchored piece scaled about the screen corner it sits in, its margins too (JSRF-Recomp's v312k,
// after JSRF-PC's HUD scale). Left or right from its anchor; top or bottom by where each of its
// vertices is (the HUD sits in the corners: nothing straddles the middle). What it draws now, the
// renderer scales (d3d_state.c, the shaders' u_hud); the text it adds, drawn later, is scaled here
// (port_hud_text_scale). In split screen pieces aren't anchored, so not scaled.
static float s_hudScale = -1.0f;
static int s_hudScaled = 1;   // the anchored piece takes the HUD's size (not the path sign)
extern "C" void __cdecl port_hud_scaled(int on) { s_hudScaled = on; }
static float HudScale() {
	if (s_hudScale < 0.0f) {
		const char *e = getenv("RECOMP_HUD_SCALE");
		float k = e && *e ? (float)atof(e) : 1.0f;
		s_hudScale = k >= 0.5f && k <= 1.5f ? k : 1.0f;
		if (s_hudScale != 1.0f) port_log("HUD scaled by %.2f about its corners (RECOMP_HUD_SCALE)\n", s_hudScale);
	}
	return s_hudScale;
}
extern "C" void __cdecl port_hud_scale_set(float k) { s_hudScale = k >= 0.5f && k <= 1.5f ? k : 1.0f; }

// the renderer's: the corner (x: -1 / +1 in normalised coordinates; y 0: each vertex's own) and the
// scale while a piece is anchored; all 0 for none
extern "C" void port_hud_scale_state(float *hud) {
	float k = HudScale();
	hud[0] = hud[1] = hud[2] = 0.0f;
	if (s_hudSide == 0 || k == 1.0f || !s_hudScaled) return;
	hud[0] = (float)s_hudSide;
	hud[2] = k;
}

// a piece's text, in the 640 layout: its place and size scaled about the corner it sits in
extern "C" void __cdecl port_hud_text_scale(float *x, float *y, float *sx, float *sy) {
	float k = HudScale();
	if (s_hudSide == 0 || k == 1.0f || !s_hudScaled) return;
	float half = (float)(s_width - 640u) * 0.5f;
	float cx = s_hudSide < 0 ? -half : 640.0f + half, cy = *y < 240.0f ? 0.0f : 480.0f;
	*x = cx + (*x - cx) * k;
	*y = cy + (*y - cy) * k;
	*sx *= k;
	*sy *= k;
}

// A HUD piece moved sideways by dx pixels of the 640 layout while it draws (0: back), at any width
// (the race's FINAL LAP banner, centred: CEffectModel::DrawType2)
extern "C" void __cdecl port_hud_shift(float dx) {
	if (dx == s_hudDx) return;
	s_hudDx = dx;
	HudOffset();
}

// ...and down by dy (the sign naming where a path leads, clear of the trick counter at the left)
extern "C" void __cdecl port_hud_shift_y(float dy) {
	if (dy == s_hudDy) return;
	s_hudDy = dy;
	HudOffset();
}

// The race HUD (the lap count) drew lately: a banner drawn now is the race's
static volatile DWORD s_raceHudAt;
extern "C" void __cdecl port_race_hud_drawn(void) { s_raceHudAt = GetTickCount(); }
extern "C" int __cdecl port_race_hud_recent(void) { return s_raceHudAt && GetTickCount() - s_raceHudAt < 500; }
extern "C" float __cdecl port_hud_text_x(void) { return (float)s_hudSide * (float)(s_width - 640u) * 0.5f; }

// The game draws across the whole wide screen (1) until it says it is done (0); the passthrough
// program's constants follow at once
// Screens made for 4:3 (the menus of the save slots, Roboy's garage, the map...): drawn in the middle
// of the wide screen, with art that runs past the 4:3 edges or nothing there. While one is shown,
// the window fills the sides row by row with the colour just inside the 4:3 edge (the recomp's row
// fill, render/backend_gl.c rbg_row_fill). The game's code reports each such screen every frame it
// draws; the renderer takes the frame's answer at the flip (ws_fill_latch, render.c).
static volatile int s_rowFill, s_rowNoFill;
extern "C" void __cdecl port_screen_row_fill(int fill) {
	if (fill) s_rowFill = 1;
	else s_rowNoFill = 1;
}
// A draw on such a screen that is not one of its background layers (a part of the menu's animation,
// its header's scanning stripes) is kept off the columns the sides are filled from, so it is not
// carried out to the screen's edge (the recomp's v217c: the stripes along the top flashed the whole
// corner as they crossed the 4:3 edge). The renderer clips such a draw to the 4:3 middle (ws_cut).
static volatile int s_fillCut;
static float s_fillInset;     // more than the 2 of every menu
extern "C" int __cdecl port_screen_fill_cut(int on) { int was = s_fillCut; s_fillCut = on; return was; }
// ...and off 2 more pixels of the 640 layout at each side: these menus have a grey piece in the top left
// corner that a television's edge hid. In the graffiti menu it reaches further (2 more). No further than
// that: the black bars under the icons begin right after it.
extern "C" void __cdecl port_screen_fill_inset(float x) { s_fillInset = x; }
extern "C" float __cdecl port_screen_fill_cut_k(void) {
	return s_fillCut && s_width > 640u ? (640.0f - 2.0f * (2.0f + s_fillInset)) / (float)s_width : 0.0f;
}
extern "C" double ws_fill_latch(void) {
	double k = s_rowFill && !s_rowNoFill && s_width > 640u ? 640.0 / (double)s_width : 0.0;
	s_rowFill = s_rowNoFill = 0;
	return k;
}

// (the passthrough program's constants take it at the next draw: src/D3D/d3d_shader.cpp)
extern "C" void __cdecl port_screen_2d_full(int on) {
	if (s_width == 640) return;
	if (on) InterlockedIncrement(&s_full);
	else if (s_full > 0) InterlockedDecrement(&s_full);
}

// The cutscenes' and conversations' black bars (CScreenBars) drawn (1) or not (Settings' Black Bars,
// [game] letterbox, RECOMP_LETTERBOX=0: the recomp's v308); the bars move as before either way
static int s_letterbox = -1;
extern "C" int __cdecl port_letterbox_on(void) {
	if (s_letterbox < 0) {
		const char *e = getenv("RECOMP_LETTERBOX");
		s_letterbox = !(e && e[0] == '0');
	}
	return s_letterbox;
}
extern "C" void __cdecl port_letterbox_set(int on) { s_letterbox = on != 0; }
