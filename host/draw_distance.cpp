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
     RECOMP_OBJ_DRAW_DIST  1 (as on the Xbox) - 20, default 2     [draw distance] objects */
#include <stdlib.h>
#include "port_log.h"

extern "C" float __cdecl port_obj_dist(void) {
	static float k = -1.0f;
	if (k < 0.0f) {
		const char *e = getenv("RECOMP_OBJ_DRAW_DIST");
		k = e && *e ? (float)atof(e) : 2.0f;
		if (!(k >= 1.0f && k <= 20.0f))
			k = 1.0f;
		port_log("draw distance: objects, crowds, spray cans, props and checkpoints drawn up to %g x the game's distance "
		         "(RECOMP_OBJ_DRAW_DIST)\n", k);
	}
	return k;
}
