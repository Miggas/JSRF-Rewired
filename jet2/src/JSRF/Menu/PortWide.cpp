/* JSRF Rewired (port only, not part of the original game): menus made for 4:3 on a wide screen.

Such a menu is drawn as the game lays it out, in the middle, and the screen's sides are filled row
by row with the colour just inside the 4:3 edge (host/screen.cpp, as JSRF-Recomp did). Only the
menu's background layers may give that colour: the largest parts of its framing animation (the
backdrop, its panels and bands). Every other part (the console, the arrows, the scanning stripes)
is kept off the columns the fill takes, or it would be carried out to the screen's edge and flash
there as it moved. Its parts all hang from the layout's corner, as the title's do
(CTitleScreen.cpp), so only their size tells them apart. */
#ifdef JSRF_PORT
#include "../Effect/CLensFlare.hpp" // Progress
#include "../Player/Motion.hpp"
#include "../Core/KeyframeAnimation.hpp"
#include "../Hud/PortHud.hpp"
#include "port_screen.h"
#include <stdio.h>

extern "C" void port_log(const char * fmt, ...);

// a part is a background layer from this share of the largest part's bounding radius
#define PORT_WIDE_SHARE 0.5f

struct PortWideSet {
	ProgressMesh * of;           // the animation's meshes the parts were found in
	ProgressMesh * parts[96];    // the background layers
	int count;
};
static PortWideSet g_sets[16];
static int g_setNext;
static PortWideSet * g_cur;

static ProgressMesh * g_found[256];
static float g_foundRadius[256];
static int g_foundCount;

static void Collect(ProgressMesh * mesh, void *) {
	if (mesh->entry != NULL && mesh->child == NULL && g_foundCount < 256) {
		g_found[g_foundCount] = mesh;
		g_foundRadius[g_foundCount++] = mesh->sphere.w;
	}
}

static void MarkPart(ProgressMesh * mesh) {
	int layer = 0;
	for (int i = 0; i < g_cur->count; i++)
		if (g_cur->parts[i] == mesh)
			layer = 1;
	port_screen_fill_cut(!layer);
}

// Finds a sprite's parts (g_found); the radius of the largest
static float FindParts(Progress * sprite, Motion * anim) {
	float largest = 0.0f;
	g_foundCount = 0;
	if (anim != NULL) {
		PortVisitAnimated(sprite->meshes, anim, 0.0f, Collect, NULL);
	} else {
		for (UINT i = 0; i < sprite->matrixCount; i++)
			Collect(&sprite->meshes[i], NULL);
	}
	for (int i = 0; i < g_foundCount; i++)
		if (g_foundRadius[i] > largest) largest = g_foundRadius[i];
	return largest;
}

void PortDrawFilled(Progress * sprite, Motion * anim, float frame, const char * what, Progress * with, Motion * withAnim) {
	PortWideSet * set = NULL;
	if (sprite == NULL)
		return;
	if (port_screen_width() == 640u || sprite->meshes == NULL) {
		sprite->Draw(anim, frame);
		return;
	}
	for (int i = 0; i < 16; i++)
		if (g_sets[i].of == sprite->meshes)
			set = &g_sets[i];
	if (set == NULL) {
		// (found again whenever the menu's file is loaded again, at other addresses)
		float largest = with != NULL && with->meshes != NULL ? FindParts(with, withAnim) : 0.0f, own;
		char radii[512];
		int n = 0;
		set = &g_sets[g_setNext];
		g_setNext = (g_setNext + 1) % 16;
		set->of = sprite->meshes;
		set->count = 0;
		own = FindParts(sprite, anim);
		if (own > largest) largest = own;
		radii[0] = 0;
		for (int i = 0; i < g_foundCount; i++) {
			int big = g_foundRadius[i] >= PORT_WIDE_SHARE * largest;
			if (big && set->count < 96)
				set->parts[set->count++] = g_found[i];
			if (n < (int)sizeof radii - 16)
				n += snprintf(radii + n, sizeof radii - n, " %.1f%s", g_foundRadius[i], big ? "*" : "");
		}
		port_log("wide menu: %s, %d of %d parts are its background (*), radius:%s\n",
		         what, set->count, g_foundCount, radii);
	}
	g_cur = set;
	const int was = port_screen_fill_cut(1);
	g_portMeshAdjust = MarkPart;
	sprite->Draw(anim, frame);
	g_portMeshAdjust = NULL;
	port_screen_fill_cut(was);
}

void PortDrawCut(Progress * sprite, Motion * anim, float frame) {
	if (sprite == NULL)
		return;
	port_screen_fill_cut(1);
	sprite->Draw(anim, frame);
	port_screen_fill_cut(0);
}

#endif
