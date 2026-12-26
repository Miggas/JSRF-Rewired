/* JSRF Rewired (port only, not part of the original game): what the debug menu's views draw with
(PortCollisionView.cpp: the collision and the rails; PortZones.cpp: the trigger zones): triangles in
the world covered in named tiles (host/collision_view.c), and lines. Drawn at once, in batches: one
a tile, and one for the lines. */
#ifndef PORTDEBUGDRAW_HPP
#define PORTDEBUGDRAW_HPP
#ifdef JSRF_PORT
#include "../Musashi.hpp"
#include "port_collision.h"

namespace PortDebug {

const int kLines = PORT_TILES;     // the lines' batch, after the tiles'

// The states a view changes, put back as they were: the game keeps copies of some and sets them
// only when those change. The port's Direct3D reads its states from these arrays at each draw
class KeptState {
	DWORD            render[sizeof D3D__RenderState / 4];
	DWORD            stages[4][32];
	D3DBaseTexture * texture;
	D3DMATRIX        world;
public:
	KeptState();
	~KeptState();
};

// Solid, unlit, without fog, both sides, the tile times the vertices' grey; then what differs for
// see-through ones, and for lines (the vertices' colour alone)
void SetStates();
void SetClearStates();
void SetLineStates();
void SetWorldVertices();   // the vertices are in the world; the current matrix is the view

D3DVECTOR CameraPlace();   // from the view: the current matrix

// A triangle in tiles of `size` a side, on the world's grid, turned to read from the camera's side
void AddTriangle(const D3DVECTOR * p, int tile, const D3DVECTOR & eye, float size, UINT alpha);
// A piece of a line: two triangles facing the camera, `wide` times a line's width, at `nearer` of
// their distance
void AddStrip(const D3DVECTOR & from, const D3DVECTOR & to, const D3DVECTOR & eye, DWORD colour, float wide, float nearer);
void Flush(int batch);

} // namespace PortDebug
#endif
#endif
