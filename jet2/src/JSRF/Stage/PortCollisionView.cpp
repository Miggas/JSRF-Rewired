/* JSRF Rewired (port only, not part of the original game): the debug menu's collision view. While
it is on, the stage's own models are left out (StageBin::DrawStatic, CStage::DrawListDefault) and
the triangles the game collides with are drawn in their place, each covered in tiles of its kind of
surface: the kind's colour with its name (host/collision_view.c). The backdrop, the objects and the
characters keep their own look.

The triangles are the collision manager's list of stage collisions, as RunQueries reads it, taken
anew each frame: nothing is kept of a stage, so nothing has to follow a stage's change. Both sides
are drawn. The tiles lie on the world's grid: over floors and ceilings by x and z, upright on
everything steeper, and always turned so the name reads from the camera's side.

The rails (PortDrawRails), on their own switch, over the stage or the collision view: a line along
each grind path as its flags say (AddRail), as wide on the screen near or far, drawn a little nearer
than it is, as the mod tool does, since a rail lies on the edge of what it belongs to. */
#ifdef JSRF_PORT
#include "CSysColiManager.hpp"
#include "PortDebugDraw.hpp"
#include <math.h>
#include <string.h>

using namespace PortDebug;

namespace {

const float kTile = 32.0f;         // a tile's side in the world: a character is about 18 high

D3DVECTOR Place(const float * m, const D3DVECTOR4 & p) {
	D3DVECTOR out;
	out.x = p.x * m[0] + p.y * m[4] + p.z * m[8] + m[12];
	out.y = p.x * m[1] + p.y * m[5] + p.z * m[9] + m[13];
	out.z = p.x * m[2] + p.y * m[6] + p.z * m[10] + m[14];
	return out;
}

void AddModel(const CollisionModel * model, const D3DVECTOR & eye) {
	static D3DVECTOR placed[1024];     // a triangle's indices are of 10 bits
	UINT count = model->vertexCnt < 1024 ? model->vertexCnt : 1024;
	const D3DVECTOR4 * vertices = (const D3DVECTOR4 *)model->vertices;   // 16 bytes apart, as RunQueries steps
	for (UINT i = 0; i < count; i++) {
		placed[i] = Place(model->transform, vertices[i]);
	}
	for (UINT t = 0; t < model->triangleCnt; t++) {
		const CollisionTriangle * triangle = &model->triangles[t];
		D3DVECTOR p[3];
		UINT i;
		for (i = 0; i < 3; i++) {
			UINT index = triangle->vertexIndices >> (i * 10) & 0x3FF;
			if (index >= count) {
				break;
			}
			p[i] = placed[index];
		}
		if (i == 3) {
			AddTriangle(p, port_collision_kind(triangle->flags & 0xFFFF), eye, kTile, 255);
		}
	}
}

// A rail by its flags: its material's colour (the top half); one worth 500 points (bit 0) twice as
// wide with a white middle; one with the half-pipe edge's flag (bit 1; some plain railings have it
// too, where it does nothing) in dashes, light and dark
void AddRail(const GrindPathNode * nodes, UINT count, UINT flags, const D3DVECTOR & eye) {
	const float kDash = 8.0f;
	const DWORD colour = port_rail_colour(flags);
	const DWORD dark = 0xFF000000 | (colour >> 2 & 0x3F3F3F);
	const BOOL  bonus = flags & 1, edge = flags & 2;
	float run = 0.0f;                  // how far along the rail, for the dashes
	for (UINT i = 0; i + 1 < count; i++) {
		const D3DVECTOR & a = nodes[i].pos;
		const D3DVECTOR & b = nodes[i + 1].pos;
		float length = vDist((D3DVECTOR *)&a, (D3DVECTOR *)&b);
		if (!(length > 0.0f)) {
			continue;
		}
		D3DVECTOR from = a;
		float done = 0.0f;
		do {
			UINT  dash = (UINT)(run / kDash);
			float next = edge ? done + (float)(dash + 1) * kDash - run : length;
			if (next > length || next <= done) {
				next = length;
			}
			D3DVECTOR to = b;
			if (next < length) {
				vSubScaleAdd(&to, (D3DVECTOR *)&a, (D3DVECTOR *)&b, next / length);
			}
			AddStrip(from, to, eye, edge && (dash & 1) ? dark : colour, bonus ? 2.0f : 1.0f, 0.97f);
			run = next < length ? (float)(dash + 1) * kDash : run + next - done;
			done = next;
			from = to;
		} while (done < length);
		if (bonus) {
			AddStrip(a, b, eye, 0xFFFFFFFF, 0.6f, 0.965f);
		}
	}
}

// Whether a rail comes for the first time this frame: the game lists it in each square of its grid
// it passes. A hash set, half full at most; past that a rail is only drawn over itself
const GrindPath * s_seen[4096];
UINT s_seenCount;
BOOL FirstTime(const GrindPath * path) {
	UINT at = ((UINT)path >> 2) * 2654435761u >> 20;
	while (s_seen[at] != NULL) {
		if (s_seen[at] == path) {
			return FALSE;
		}
		at = (at + 1) & 4095;
	}
	if (s_seenCount < 2048) {
		s_seen[at] = path;
		s_seenCount++;
	}
	return TRUE;
}

} // namespace

// Called with the view as the current matrix (StageBin::DrawStatic)
void PortDrawCollisionView() {
	D3DVECTOR eye = CameraPlace();
	KeptState kept;
	SetStates();
	SetWorldVertices();
	for (CollisionsEntry * entry = g_collisionManager.collisionsEntries; entry != NULL; entry = entry->next) {
		for (UINT g = 0; g < entry->header->groupCnt; g++) {
			CollisionModelGroup * group = &entry->header->groups[g];
			for (UINT i = 0; i < group->modelCnt; i++) {
				AddModel(&group->models[i], eye);
			}
		}
	}
	for (int kind = 0; kind < PORT_COLLISION_KINDS; kind++) {
		Flush(kind);
	}
}

// Called with the view as the current matrix (CStage::DrawListDefault): the stage's rails, then the
// moving objects' as they are now
void PortDrawRails() {
	D3DVECTOR eye = CameraPlace();
	KeptState kept;
	SetStates();
	SetLineStates();
	SetWorldVertices();
	memset(s_seen, 0, sizeof s_seen);
	s_seenCount = 0;
	for (GrindPathEntry * entry = g_collisionManager.grindPathEntries; entry != NULL; entry = entry->next) {
		for (UINT cell = 0; cell < 32 * 32; cell++) {
			GrindPathGroup * group = &(*entry->header)[cell];
			if (group->grindPaths == NULL) {
				continue;
			}
			for (UINT i = 0; i < group->cnt; i++) {
				const GrindPath * path = group->grindPaths[i];
				if (FirstTime(path)) {
					AddRail(path->nodes, path->nodeCnt, path->flags, eye);
				}
			}
		}
	}
	for (ObjectGrindPathNode * rail = g_collisionManager.objectGrindPaths; rail != NULL; rail = rail->next) {
		if (rail->active != 0) {
			AddRail(rail->nodes[rail->nodeSet], rail->nodeCnt, rail->flags, eye);
		}
	}
	Flush(kLines);
}
#endif
