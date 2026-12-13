/* JSRF/Hud/PortHud.hpp -- port: the HUD at the edges of a wide screen (port/host/screen.cpp).
   The HUD is laid out for a 640-wide screen, which the port draws in the middle of a wider one;
   each HUD piece's draw anchors it to the side it sits on, moving what it draws (its quads, its 3D
   models and the text it adds) by half the width the screen gains, so it keeps its margin from the
   screen's edge. Not in split screen, where each view's HUD stays in its view. */
#ifndef PORT_HUD_HPP
#define PORT_HUD_HPP
#ifdef JSRF_PORT
#include "port_screen.h"
#include "../Event/Action.hpp"

// For the rest of the scope it is made in: -1 the left edge, +1 the right
struct PortHudAnchor {
	explicit PortHudAnchor(int side) {
		port_hud_anchor(g_lpActMan->GetGlobal(eGLOBAL_NUMBEROFPLAYERCAMERASALLOCATED) <= 1 ? side : 0);
	}
	~PortHudAnchor() { port_hud_anchor(0); }
};
#endif
#endif
