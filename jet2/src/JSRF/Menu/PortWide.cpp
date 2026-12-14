/* JSRF Rewired (port only, not part of the original game): menus laid out for a wide screen.

A menu's framing animation (the background, its panels and the bars that sweep along the top and
bottom) is laid out for the 640 x 480 screen: on a wider one it ended short of the sides. Its large
parts are drawn with their view x spread about the screen's middle by W / 640, so they span the
whole width; the small ones (and everything the menu draws apart from the animation: its buttons,
slots and text) keep their shape in the middle. As the title screen's bars (CTitleScreen.cpp),
whose parts likewise all hang from the layout's corner, so only their size tells them apart. */
#ifdef JSRF_PORT
#include "../Effect/CLensFlare.hpp" // Progress
#include "../Player/Motion.hpp"
#include "../Core/KeyframeAnimation.hpp"
#include "../Hud/PortHud.hpp"
#include "port_screen.h"
#include <stdio.h>

extern "C" void port_log(const char * fmt, ...);

// a part is large from this share of the largest part's bounding radius
#define PORT_WIDE_SHARE 0.5f

struct PortWideSet {
	ProgressMesh * of;           // the animation's meshes the parts were found in
	ProgressMesh * parts[96];    // the large parts
	int count;
};
static PortWideSet g_sets[16];
static int g_setNext;
static PortWideSet * g_cur;
static float g_wide = 1.0f;

static ProgressMesh * g_found[256];
static float g_foundRadius[256];
static int g_foundCount;

static void Collect(ProgressMesh * mesh, void *) {
	if (mesh->entry != NULL && mesh->child == NULL && g_foundCount < 256) {
		g_found[g_foundCount] = mesh;
		g_foundRadius[g_foundCount++] = mesh->sphere.w;
	}
}

static void Spread(ProgressMesh * mesh) {
	for (int i = 0; i < g_cur->count; i++) {
		if (g_cur->parts[i] == mesh) {
			float m[16];
			StoreMatrix(m);
			m[0] *= g_wide;   // view x, about the screen's middle
			m[4] *= g_wide;
			m[8] *= g_wide;
			m[12] *= g_wide;
			LoadMatrix(m);
			return;
		}
	}
}

void PortDrawWide(Progress * sprite, Motion * anim, float frame, const char * what) {
	PortWideSet * set = NULL;
	if (sprite == NULL)
		return;
	g_wide = (float)port_screen_width() / 640.0f;
	if (g_wide == 1.0f || sprite->meshes == NULL) {
		sprite->Draw(anim, frame);
		return;
	}
	for (int i = 0; i < 16; i++)
		if (g_sets[i].of == sprite->meshes)
			set = &g_sets[i];
	if (set == NULL) {
		// (found again whenever the menu's file is loaded again, at other addresses)
		float largest = 0.0f;
		char radii[512];
		int n = 0;
		set = &g_sets[g_setNext];
		g_setNext = (g_setNext + 1) % 16;
		set->of = sprite->meshes;
		set->count = 0;
		g_foundCount = 0;
		PortVisitAnimated(sprite->meshes, anim, 0.0f, Collect, NULL);
		for (int i = 0; i < g_foundCount; i++)
			if (g_foundRadius[i] > largest) largest = g_foundRadius[i];
		radii[0] = 0;
		for (int i = 0; i < g_foundCount; i++) {
			int big = g_foundRadius[i] >= PORT_WIDE_SHARE * largest;
			if (big && set->count < 96)
				set->parts[set->count++] = g_found[i];
			if (n < (int)sizeof radii - 16)
				n += snprintf(radii + n, sizeof radii - n, " %.1f%s", g_foundRadius[i], big ? "*" : "");
		}
		port_log("wide menu: %s, %d of %d parts spread across the screen (* , radius):%s\n",
		         what, set->count, g_foundCount, radii);
	}
	g_cur = set;
	g_portMeshAdjust = Spread;
	sprite->Draw(anim, frame);
	g_portMeshAdjust = NULL;
}
#endif
