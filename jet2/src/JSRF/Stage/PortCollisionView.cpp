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
#include "../Musashi.hpp"
#include "port_collision.h"
#include <math.h>
#include <string.h>

namespace {

const float kTile = 32.0f;         // a tile's side in the world: a character is about 18 high
const int   kPixels = 256;         // and in its texture
const UINT  kBatch = 3 * 1024;     // vertices a draw

struct Vertex {                    // format 0x142: position, colour, one texture coordinate
	D3DVECTOR position;
	DWORD     colour;
	float     u, v;
};

D3DTexture * s_tiles[PORT_COLLISION_KINDS];
const int kRails = PORT_COLLISION_KINDS;   // the rails' batch, after the surfaces'
Vertex s_batch[PORT_COLLISION_KINDS + 1][kBatch];
UINT   s_count[PORT_COLLISION_KINDS + 1];

// A kind's tile as a texture, whose pixels the console keeps in Morton order; the mip levels are
// the renderer's
D3DTexture * Tile(int kind) {
	if (s_tiles[kind] == NULL) {
		static unsigned picture[kPixels * kPixels];
		D3DTexture * texture;
		if (D3DDevice_CreateTexture(kPixels, kPixels, 1, 0, D3DFMT_A8R8G8B8, (D3DPOOL)0, &texture) < 0) {
			return NULL;
		}
		port_collision_tile(kind, picture, kPixels);
		D3DLOCKED_RECT lock;
		D3DTexture_LockRect(texture, 0, &lock, NULL, 0);
		for (UINT y = 0; y < (UINT)kPixels; y++) {
			for (UINT x = 0; x < (UINT)kPixels; x++) {
				UINT at = 0;
				for (UINT bit = 0; bit < 8; bit++) {
					at |= (x >> bit & 1) << (bit * 2) | (y >> bit & 1) << (bit * 2 + 1);
				}
				((unsigned *)lock.pBits)[at] = picture[y * kPixels + x];
			}
		}
		s_tiles[kind] = texture;
	}
	return s_tiles[kind];
}

void Flush(int kind) {
	if (s_count[kind] != 0) {
		D3DDevice_SetTexture(0, kind == kRails ? NULL : Tile(kind));
		g_pMGameGLInterface->DrawTriangleList(s_batch[kind], s_count[kind]);
		s_count[kind] = 0;
	}
}

D3DVECTOR Place(const float * m, const D3DVECTOR4 & p) {
	D3DVECTOR out;
	out.x = p.x * m[0] + p.y * m[4] + p.z * m[8] + m[12];
	out.y = p.x * m[1] + p.y * m[5] + p.z * m[9] + m[13];
	out.z = p.x * m[2] + p.y * m[6] + p.z * m[10] + m[14];
	return out;
}

void AddTriangle(const D3DVECTOR * p, int kind, const D3DVECTOR & eye) {
	float ax = p[1].x - p[0].x, ay = p[1].y - p[0].y, az = p[1].z - p[0].z;
	float bx = p[2].x - p[0].x, by = p[2].y - p[0].y, bz = p[2].z - p[0].z;
	float nx = ay * bz - az * by, ny = az * bx - ax * bz, nz = ax * by - ay * bx;
	float length = sqrtf(nx * nx + ny * ny + nz * nz);
	if (!(length > 0.0f)) {
		return;
	}
	// the normal, toward the camera
	if (nx * (eye.x - p[0].x) + ny * (eye.y - p[0].y) + nz * (eye.z - p[0].z) < 0.0f) {
		length = -length;
	}
	nx /= length;
	ny /= length;
	nz /= length;
	// the tile's right (rx, rz) in the ground plane, as seen from that side (the world is left-handed)
	BOOL  flat = ny > 0.707f || ny < -0.707f;
	float rx, rz;
	if (flat) {
		rx = ny > 0.0f ? 1.0f : -1.0f;
		rz = 0.0f;
	} else {
		float across = 1.0f / sqrtf(nx * nx + nz * nz);
		rx = -nz * across;
		rz = nx * across;
	}
	// a little darker as it leans, and by the way it faces, so that shapes show without lighting
	float light = 0.80f + 0.20f * fabsf(ny) - 0.10f * fabsf(nx);
	DWORD grey = (DWORD)(light * 255.0f);
	DWORD colour = 0xFF000000 | grey << 16 | grey << 8 | grey;
	if (s_count[kind] == kBatch) {
		Flush(kind);
	}
	Vertex * vertex = &s_batch[kind][s_count[kind]];
	for (UINT i = 0; i < 3; i++) {
		vertex[i].position = p[i];
		vertex[i].colour = colour;
		vertex[i].u = (p[i].x * rx + p[i].z * rz) / kTile;
		vertex[i].v = (flat ? -p[i].z : -p[i].y) / kTile;
	}
	s_count[kind] += 3;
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
			AddTriangle(p, port_collision_kind(triangle->flags & 0xFFFF), eye);
		}
	}
}

// The states the view changes, put back as they were: the game keeps copies of some and sets them
// only when those change. The port's Direct3D reads its states from these arrays at each draw
class KeptState {
	DWORD            render[sizeof D3D__RenderState / 4];
	DWORD            stages[4][32];
	D3DBaseTexture * texture;
	D3DMATRIX        world;
public:
	KeptState() {
		memcpy(this->render, D3D__RenderState, sizeof this->render);
		memcpy(this->stages, D3D__TextureState, sizeof this->stages);
		D3DDevice_GetTexture2(0, &this->texture);
		D3DDevice_GetTransform(D3DTS_WORLD, &this->world);
	}
	~KeptState() {
		memcpy(D3D__RenderState, this->render, sizeof this->render);
		memcpy(D3D__TextureState, this->stages, sizeof this->stages);
		D3DDevice_SetTexture(0, this->texture);
		if (this->texture != NULL) {
			D3DResource_Release(this->texture);
		}
		D3DDevice_SetTransform(D3DTS_WORLD, &this->world);
	}
};

// Solid, unlit, without fog, both sides, the tile times the vertices' grey
void SetStates() {
	DWORD * render = D3D__RenderState;
	render[D3DRS_ZFUNC] = 0x203;               // less or equal
	render[D3DRS_ZWRITEENABLE] = TRUE;
	render[D3DRS_ALPHABLENDENABLE] = FALSE;
	render[D3DRS_ALPHATESTENABLE] = FALSE;
	render[D3DRS_STENCILENABLE] = FALSE;
	render[D3DRS_FOGENABLE] = FALSE;
	render[D3DRS_LIGHTING] = FALSE;
	render[D3DRS_SPECULARENABLE] = FALSE;
	render[D3DRS_VERTEXBLEND] = 0;
	render[D3DRS_CULLMODE] = 0;
	DWORD * stage = D3D__TextureState[0];
	stage[D3DTSS_ADDRESSU] = 1;                // repeated
	stage[D3DTSS_ADDRESSV] = 1;
	stage[D3DTSS_MAGFILTER] = D3DTEXF_LINEAR;
	stage[D3DTSS_MINFILTER] = D3DTEXF_LINEAR;
	stage[D3DTSS_MIPFILTER] = D3DTEXF_LINEAR;
	stage[D3DTSS_MIPMAPLODBIAS] = 0;
	stage[D3DTSS_MAXMIPLEVEL] = 0;
	stage[D3DTSS_COLORKEYOP] = 0;
	stage[D3DTSS_COLORSIGN] = 0;
	stage[D3DTSS_ALPHAKILL] = 0;
	stage[D3DTSS_COLOROP] = D3DTOP_MODULATE;
	stage[D3DTSS_COLORARG1] = D3DTA_TEXTURE;
	stage[D3DTSS_COLORARG2] = D3DTA_DIFFUSE;
	stage[D3DTSS_ALPHAOP] = D3DTOP_SELECTARG2;
	stage[D3DTSS_ALPHAARG2] = D3DTA_DIFFUSE;
	stage[D3DTSS_RESULTARG] = D3DTA_CURRENT;
	stage[D3DTSS_TEXTURETRANSFORMFLAGS] = 0;
	stage[D3DTSS_TEXCOORDINDEX] = 0;
	for (UINT i = 1; i < 4; i++) {
		D3D__TextureState[i][D3DTSS_COLOROP] = D3DTOP_DISABLE;
		D3D__TextureState[i][D3DTSS_ALPHAOP] = D3DTOP_DISABLE;
	}
}

// The camera's place, from the view: the current matrix
D3DVECTOR CameraPlace() {
	float m[16];
	StoreMatrix(m);
	D3DVECTOR eye;
	eye.x = -(m[12] * m[0] + m[13] * m[1] + m[14] * m[2]);
	eye.y = -(m[12] * m[4] + m[13] * m[5] + m[14] * m[6]);
	eye.z = -(m[12] * m[8] + m[13] * m[9] + m[14] * m[10]);
	return eye;
}

void SetWorldVertices() {
	g_pMGameGLInterface->setWorldTransform(0, (D3DMATRIX *)-1);
	g_pMGameGLInterface->SetVertexShader(0x142, sizeof(Vertex));
}

// A piece of a rail's line: two triangles facing the camera, `wide` times the line's width, at
// `nearer` of their distance
void AddStrip(const D3DVECTOR & from, const D3DVECTOR & to, const D3DVECTOR & eye, DWORD colour, float wide, float nearer) {
	const float kWidth = 0.002f;       // half the line's, by the distance; and at least, in the world
	const float kLeast = 0.25f;
	D3DVECTOR along, end[2], side;
	vDiff(&along, (D3DVECTOR *)&to, (D3DVECTOR *)&from);
	vDiff(&end[0], (D3DVECTOR *)&from, (D3DVECTOR *)&eye);
	vDiff(&end[1], (D3DVECTOR *)&to, (D3DVECTOR *)&eye);
	vVecProd(&side, &along, &end[0]);
	float length = sqrtf(vDot(&side, &side));
	if (!(length > 0.0f)) {
		return;                        // no length, or seen end on
	}
	if (s_count[kRails] == kBatch) {
		Flush(kRails);
	}
	Vertex corner[4];
	for (UINT c = 0; c < 4; c++) {
		const D3DVECTOR & at = end[c >> 1];
		float half = sqrtf(at.x * at.x + at.y * at.y + at.z * at.z) * kWidth;
		half = (half > kLeast ? half : kLeast) * wide / (c & 1 ? length : -length);
		corner[c].position.x = eye.x + (at.x + side.x * half) * nearer;
		corner[c].position.y = eye.y + (at.y + side.y * half) * nearer;
		corner[c].position.z = eye.z + (at.z + side.z * half) * nearer;
		corner[c].colour = colour;
		corner[c].u = 0.0f;
		corner[c].v = 0.0f;
	}
	static const BYTE order[6] = { 0, 1, 2, 2, 1, 3 };
	for (UINT v = 0; v < 6; v++) {
		s_batch[kRails][s_count[kRails]++] = corner[order[v]];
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
	D3D__TextureState[0][D3DTSS_COLOROP] = D3DTOP_SELECTARG2;   // the vertices' colour alone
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
	Flush(kRails);
}
#endif
