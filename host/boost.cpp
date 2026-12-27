/* port/host/boost.cpp -- the new boost effect (JSRF-Recomp's v312c-v312g; the finding that the game
   draws its boost as a picture of the scene laid over the screen at 30 fps is ReJet's,
   github.com/Rossybergg/ReJet, no code taken).

   While boosting, the game draws the scene into two textures on alternate frames and lays them over
   the screen (PlayerCamera::DrawListDefault, phases 0x13 and 0x14): its trails, a picture that moves
   at 30 fps. With the new effect the game draws as when not boosting, at 60 fps, and where it would
   lay its trails the renderer runs a radial blur over the picture, clear around the player, with
   speed lines (render_boost_fx, render/render.c), fading in over 8 frames and out over 14.
     RECOMP_BOOST_EFFECT   new (the default), smooth (no effect: the plain picture at 60 fps),
                           original (the game's trails)    [game] boost_effect in jsrf_rewired.ini
     RECOMP_BOOST_STRENGTH 0.1-1, default 0.55              [game] boost_strength */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "port_log.h"
#include "port_play.h"

extern "C" void render_boost_fx(float strength);

static int mode = -1;          // 0 the game's own trails, 1 smooth, 2 the new effect
static float scale = -1.0f;    // the new effect's strength

// the settings menu's (host/settings_menu.cpp)
extern "C" void __cdecl port_boost_set(int m, float strength) {
	mode = m;
	scale = strength < 0.1f ? 0.1f : strength > 1.0f ? 1.0f : strength;
}

extern "C" int __cdecl port_boost_mode(void) {
	if (mode < 0) {
		const char *e = getenv("RECOMP_BOOST_EFFECT");
		mode = 2;
		if (e && (!_stricmp(e, "original") || !strcmp(e, "0"))) mode = 0;
		else if (e && !_stricmp(e, "smooth")) mode = 1;
		port_log("boost effect: %s (RECOMP_BOOST_EFFECT)\n", mode == 2 ? "new" : mode == 1 ? "smooth" : "original");
	}
	return mode;
}

// Once a frame where the game would lay its trails (phase 0x14): `on` while the player boosts
extern "C" void __cdecl port_boost_fx(int on) {
	static float level;
	if (port_boost_mode() != 2)
		return;
	if (port_photo_holding()) {   // photo mode (photo_mode.cpp): the picture without the effect
		level = 0.0f;
		return;
	}
	if (scale < 0.0f) {
		const char *e = getenv("RECOMP_BOOST_STRENGTH");
		scale = e && *e ? (float)atof(e) : 0.55f;
		if (scale < 0.1f) scale = 0.1f;
		if (scale > 1.0f) scale = 1.0f;
	}
	level += on ? 1.0f / 8.0f : -1.0f / 14.0f;
	if (level < 0.0f) level = 0.0f;
	if (level > 1.0f) level = 1.0f;
	if (level > 0.0f)
		render_boost_fx(level * level * (3.0f - 2.0f * level) * scale);
}
