/* JSRF Rewired (port only, not part of the original game): the debug menu's collision view. While
it is on, the stage's own models are left out (StageBin::DrawStatic, CStage::DrawListDefault) and
the triangles the game collides with are drawn in their place, each covered in tiles of its kind of
surface: the kind's colour with its name (host/collision_view.c). The backdrop, the objects and the
characters keep their own look.

The triangles are the collision manager's list of stage collisions, as RunQueries reads it, taken
anew each frame: nothing is kept of a stage, so nothing has to follow a stage's change. Both sides
are drawn. The tiles lie on the world's grid: over floors and ceilings by x and z, upright on
everything steeper, and always turned so the name reads from the camera's side. */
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
Vertex s_batch[PORT_COLLISION_KINDS][kBatch];
UINT   s_count[PORT_COLLISION_KINDS];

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
		D3DDevice_SetTexture(0, Tile(kind));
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

} // namespace

// Called with the view as the current matrix (StageBin::DrawStatic)
void PortDrawCollisionView() {
	float m[16];
	StoreMatrix(m);
	D3DVECTOR eye;                     // the camera, from its view
	eye.x = -(m[12] * m[0] + m[13] * m[1] + m[14] * m[2]);
	eye.y = -(m[12] * m[4] + m[13] * m[5] + m[14] * m[6]);
	eye.z = -(m[12] * m[8] + m[13] * m[9] + m[14] * m[10]);

	KeptState kept;
	SetStates();
	g_pMGameGLInterface->setWorldTransform(0, (D3DMATRIX *)-1);
	g_pMGameGLInterface->SetVertexShader(0x142, sizeof(Vertex));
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
#endif
