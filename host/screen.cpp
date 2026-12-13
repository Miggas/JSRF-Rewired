/* host/screen.cpp -- the game's screen at the shape it is shown at. The game was made for a 640x480
   screen; here it gets one as wide as the shape needs (W x 480: 864 at 16:9, 768 at 16:10, 1120 at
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

   W is a multiple of 32 pixels, so a row of the frame (16-bit) is a whole number of the GPU's
   64-byte pitch steps and the frame is exactly W wide; the window shows it at W:480. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "port_log.h"

static unsigned s_width = 640;
static volatile LONG s_full;   // nesting of "drawn across the whole screen"

// The setting ([video] widescreen: off, auto, or w:h; 16:9 is a w:h): the screen's width
extern "C" void window_SetFrameSize(unsigned w, unsigned h);   // render/window.c

extern "C" void host_screen_init(const char *setting) {
	double a = 4.0 / 3.0, x = 0, y = 0;
	if (setting && !_stricmp(setting, "auto")) {
		int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
		if (sw > 0 && sh > 0) a = (double)sw / sh;
	} else if (setting && sscanf(setting, "%lf%*[:x/]%lf", &x, &y) == 2 && x > 0 && y > 0)
		a = x / y;
	if (!(a > 4.0 / 3.0 + 1e-6)) a = 4.0 / 3.0;
	if (a > 3.0) a = 3.0;
	s_width = (unsigned)(480.0 * a / 32.0 + 0.5) * 32u;
	if (s_width < 640) s_width = 640;
	window_SetFrameSize(s_width, 480);   // the window takes frames of this size from the GPU
	if (s_width != 640) {
		char s[64];
		_snprintf(s, sizeof s, "RECOMP_ASPECT=%u:480", s_width);   // the window's shape (render/window.c)
		_putenv(s);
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

// The game draws across the whole wide screen (1) until it says it is done (0); the passthrough
// program's constants follow at once
extern "C" void __cdecl port_d3d_2d_refresh(void);   // XDK/D3D/vshader.cpp
extern "C" void __cdecl port_screen_2d_full(int on) {
	if (s_width == 640) return;
	if (on) InterlockedIncrement(&s_full);
	else if (s_full > 0) InterlockedDecrement(&s_full);
	port_d3d_2d_refresh();
}
