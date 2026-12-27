/* port/host/draw_distance.cpp -- how far away the street's objects are drawn (JSRF-Recomp's v233
   and v312l; the gates of the pickups, checkpoints, props and police parts were found by JSRF-PC,
   github.com/spriteice/JSRF-PC, its findings only, no code taken).

   The game decides whether to draw an object, and how faded, by comparing its depth in front of
   the eye with distances of its own: CMissionGeometry::GetVisibility (the tanks, police, vehicles
   and other street actors: their fade's start and end), CActBase::GetFadeInView (spray cans),
   CFlagListAllocated::GetFlagFade (race checkpoints), TestModelVisible and DepthFade (props),
   CPathThrower_MAYBE's draw (a part fixed to a police or a tank) and CScatterEffect_MAYBE::
   GetVisibility with the crowd's fade and updates (CEffectList). Each of those distances is
   multiplied by this factor, a fade's 1 / length divided by it.
     RECOMP_OBJ_DRAW_DIST  1 (as on the Xbox) - 20, default 2     [draw distance] objects

   The stage's pop-in (the recomp's RECOMP_DRAW_AREAS=hops, v201c-e). A stage is split into regions;
   each frame the game marks the regions visible from the camera's one (CStageRegions::
   UpdateVisibleRegions, its own list for that region) and its map passes draw only those, so
   buildings appear as you cross into a region that lists them, on the Xbox too. On the stages of
   kWidened the set the map's passes draw is widened twice by the lists of the regions in it
   (CStage::DrawListDefault); collision and objects keep the game's set.
   Steps through the lists reach far without drawing every region of a stage. The map's backdrop
   layers are drawn at the far plane on every stage (StageBin::DrawStatic), so they don't cover
   the buildings or objects now drawn beyond them.
   An object placed in a region is drawn only where the camera's region lists that one
   (CStageRegions::IsRegionMarked). At the Future Site the open middle of the stadium (regions 0-3,
   with no map piece of their own) is listed only by itself and two others, so what stands in it, the
   lamps' light among them, went on and off all at once: its objects are drawn from everywhere there,
   whatever the pop-in fix's setting.
     RECOMP_DRAW_AREAS  game: the game's own regions everywhere     [draw distance] stage=0 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdlib.h>
#include <string.h>
#include "port_log.h"

static float g_objDist = -1.0f;

extern "C" float __cdecl port_obj_dist(void) {
	if (g_objDist < 0.0f) {
		const char *e = getenv("RECOMP_OBJ_DRAW_DIST");
		g_objDist = e && *e ? (float)atof(e) : 2.0f;
		if (!(g_objDist >= 1.0f && g_objDist <= 20.0f))
			g_objDist = 1.0f;
		port_log("draw distance: objects, crowds, spray cans, props and checkpoints drawn up to %g x the game's distance "
		         "(RECOMP_OBJ_DRAW_DIST)\n", g_objDist);
	}
	return g_objDist;
}

// the settings menu's (settings_menu.cpp): taken by the next frame's tests
extern "C" void __cdecl port_obj_dist_set(float k) {
	g_objDist = k >= 1.0f && k <= 20.0f ? k : 1.0f;
}

// The stages with the pop-in fix, by their index (CMission::TearDown tells which one a mission makes)
static const int kWidened[] = {
	1,    // Chuo Street
	9,    // 99th Street
	12,   // Highway Zero
	13,   // the Skyscraper District and Pharaoh Park
};
static int g_stageHops, g_stageOff = -1, g_stageIndex = -1;

static void StageHops() {
	if (g_stageOff < 0) {
		const char *e = getenv("RECOMP_DRAW_AREAS");
		g_stageOff = e && (!_stricmp(e, "game") || !_stricmp(e, "off") || !strcmp(e, "0"));
	}
	g_stageHops = 0;
	for (size_t i = 0; i < sizeof kWidened / sizeof *kWidened; i++)
		if (!g_stageOff && kWidened[i] == g_stageIndex) g_stageHops = 2;
}

extern "C" void __cdecl port_stage_made(unsigned index) {
	g_stageIndex = (int)index;
	StageHops();
	port_log("draw distance: stage %u, %s\n", index,
	         g_stageHops ? "regions widened twice by their lists (the pop-in fix)" : "the game's regions");
}

// the settings menu's: the pop-in fix on or off, on the stage running too
extern "C" void __cdecl port_stage_fix_set(int on) {
	g_stageOff = !on;
	StageHops();
}

extern "C" int host_stage_index(void) { return g_stageIndex; }

extern "C" int __cdecl port_stage_hops(void) {
	return g_stageHops;
}

extern "C" int __cdecl port_stage_object_region(int region) {
	static int s_said;
	if (g_stageIndex != 11 || region < 0 || region > 3) return 0;   // (11: the Future Site)
	if (!(s_said >> region & 1)) {
		s_said |= 1 << region;
		port_log("draw distance: stage 11, an object in region %d, drawn from everywhere\n", region);
	}
	return 1;
}
