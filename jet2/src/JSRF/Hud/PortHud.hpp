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
#include "../../MUSASHI/MMatrix.hpp"

// For the rest of the scope it is made in: -1 the left edge, +1 the right
// (scaled: at Settings' HUD Scale, about the corner the piece sits in; not the path sign)
struct PortHudAnchor {
	explicit PortHudAnchor(int side, bool scaled = true) {
		port_hud_scaled(scaled);
		port_hud_anchor(g_lpActMan->GetGlobal(eGLOBAL_NUMBEROFPLAYERCAMERASALLOCATED) <= 1 ? side : 0);
	}
	~PortHudAnchor() { port_hud_anchor(0); port_hud_scaled(1); }
};

// A menu made for 4:3, its sides filled from the 4:3 edge: its framing animation drawn with only
// its background layers giving the fill its colours; and a sprite kept off the fill's columns
// whole (the save menu's scanning stripes) (JSRF/Menu/PortWide.cpp)
struct Progress;
struct Motion;
// (with: another sprite of the menu, whose largest part the background layers are told by)
void PortDrawFilled(Progress * sprite, Motion * anim, float frame, const char * what, Progress * with = NULL);
void PortDrawCut(Progress * sprite, Motion * anim, float frame);

// For the rest of the scope: moved down by dy pixels of the 480 layout (not in split screen)
struct PortHudShiftY {
	explicit PortHudShiftY(float dy) {
		port_hud_shift_y(g_lpActMan->GetGlobal(eGLOBAL_NUMBEROFPLAYERCAMERASALLOCATED) <= 1 ? dy : 0.0f);
	}
	~PortHudShiftY() { port_hud_shift_y(0.0f); }
};

// For the rest of the scope: a model drawn over the scene whose parts hide each other only by depth
// and which fades as a whole (alphaOverride): the race's FINAL LAP banner (CEffectModel::DrawType2),
// the arrow to a stage's entry (CFlagMarker). Below alpha 0.95 the renderer's see-through fix took
// every pixel for glass and drew it without depth, so the parts were drawn over one another in
// order (the banner's black outline shell over its letters, the arrow fading to black). Its draws
// keep the title's exact depth and are left as the game makes them (bg_far 2, render.c).
struct PortExactDepth {
	PortExactDepth() { port_depth_title_z(1); }
	~PortExactDepth() { port_depth_title_z(0); }
};

// The menus JSRF-Recomp laid out for a wide screen part by part (v209-v235: the map, the GG notebook,
// the start menu's character select and the start menu in battles). Each part of such a menu, for
// the rest of the scope: moved to the left (-1) or right (+1) edge as the HUD's pieces (not at the HUD's size); stretched
// across the whole width (2: the background grid and the bars); or moved with the left edge of a
// column whose rows are stretched across (4: the notebook's headings, the column's 4:3 left edge
// at `col`). Not in split screen. The menu reports its sides as its own (port_screen_row_fill(0)).
enum { PORT_MENU_LEFT = -1, PORT_MENU_RIGHT = 1, PORT_MENU_ACROSS = 2, PORT_MENU_SPREAD = 3,
       PORT_MENU_COLUMN = 4 };
static inline float PortMenuWide() { return (float)port_screen_width() / 640.0f; }
struct PortMenuPart {
	int where;
	PortMenuPart(int w, float col = 0.0f) : where(w) {
		if (PortMenuWide() == 1.0f || g_lpActMan->GetGlobal(eGLOBAL_NUMBEROFPLAYERCAMERASALLOCATED) > 1) {
			where = 0;
			return;
		}
		if (where == PORT_MENU_LEFT || where == PORT_MENU_RIGHT) {
			port_hud_scaled(0);   // a menu's: the HUD Scale isn't for it
			port_hud_anchor(where);
		} else if (where == PORT_MENU_ACROSS) {
			float m[16];
			PushMatrix();
			StoreMatrix(m);
			m[0] *= PortMenuWide();   // view x, about the screen's middle
			m[4] *= PortMenuWide();
			m[8] *= PortMenuWide();
			m[12] *= PortMenuWide();
			LoadMatrix(m);
		} else if (where == PORT_MENU_COLUMN) {
			port_hud_shift((col - 320.0f) * (PortMenuWide() - 1.0f));
		}
	}
	~PortMenuPart() {
		if (where == PORT_MENU_LEFT || where == PORT_MENU_RIGHT) { port_hud_anchor(0); port_hud_scaled(1); }
		else if (where == PORT_MENU_ACROSS) PopMatrix();
		else if (where == PORT_MENU_COLUMN) port_hud_shift(0.0f);
	}
};
// A string of such a menu, at x in the 640 layout: moved as a part placed `where` would be (3: about
// the middle, with the rows it is written on)
static inline float PortMenuTextX(float x, int where, float col = 0.0f) {
	float k = PortMenuWide();
	if (k == 1.0f || g_lpActMan->GetGlobal(eGLOBAL_NUMBEROFPLAYERCAMERASALLOCATED) > 1) return x;
	switch (where) {
	case PORT_MENU_LEFT: case PORT_MENU_RIGHT: return x + (float)where * 320.0f * (k - 1.0f);
	case PORT_MENU_SPREAD: return 320.0f + (x - 320.0f) * k;
	case PORT_MENU_COLUMN: return x + (col - 320.0f) * (k - 1.0f);
	}
	return x;
}
#endif
#endif
