/* JSRF/Hud/PortHud.hpp -- port: the HUD at the edges of a wide screen (port/host/screen.cpp).
   The HUD is laid out for a 640-wide screen, which the port draws in the middle of a wider one;
   each HUD piece's draw anchors it to the side it sits on, moving what it draws (its quads, its 3D
   models and the text it adds) by half the width the screen gains, so it keeps its margin from the
   screen's edge. Not in split screen, where each view's HUD stays in its view. */
#ifndef PORT_HUD_HPP
#define PORT_HUD_HPP
#ifdef JSRF_PORT
#include "port_screen.h"
#include "port_menu.h"
#include "../Event/Action.hpp"

// For the rest of the scope it is made in: -1 the left edge, +1 the right
struct PortHudAnchor {
	explicit PortHudAnchor(int side) {
		port_hud_anchor(g_lpActMan->GetGlobal(eGLOBAL_NUMBEROFPLAYERCAMERASALLOCATED) <= 1 ? side : 0);
	}
	~PortHudAnchor() { port_hud_anchor(0); }
};

// For the rest of the scope: a model drawn over the scene whose parts hide each other only by depth
// and which fades as a whole (alphaOverride): the race's FINAL LAP banner (CEffectModel::DrawType2),
// the arrow to a stage's entry (CFlagMarker). Below alpha 0.95 the renderer's see-through fix took
// every pixel for glass and drew it without depth, so the parts were drawn over one another in
// order (the banner's black outline shell over its letters, the arrow fading to black). Its draws
// keep the title's exact depth and are left as the game makes them (bg_far 2, render.c).
// A menu made for 4:3, its sides filled from the 4:3 edge: its framing animation drawn with only
// its background layers giving the fill its colours; and a sprite kept off the fill's columns
// whole (the save menu's scanning stripes) (JSRF/Menu/PortWide.cpp)
struct Progress;
struct Motion;
void PortDrawFilled(Progress * sprite, Motion * anim, float frame, const char * what);
void PortDrawCut(Progress * sprite, Motion * anim, float frame);

struct PortExactDepth {
	PortExactDepth() { port_depth_title_z(1); }
	~PortExactDepth() { port_depth_title_z(0); }
};
#endif
#endif
