/* JSRF Rewired (port only, not part of the original game): the debug menu's views' drawing
(PortDebugDraw.hpp). */
#ifdef JSRF_PORT
#include "PortDebugDraw.hpp"
#include <math.h>
#include <string.h>

namespace PortDebug {

namespace {

const int   kPixels = 256;         // a tile's side in its texture
const UINT  kBatch = 3 * 1024;     // vertices a draw

struct Vertex {                    // format 0x142: position, colour, one texture coordinate
	D3DVECTOR position;
	DWORD     colour;
	float     u, v;
};

D3DTexture * s_tiles[PORT_TILES];
Vertex s_batch[PORT_TILES + 1][kBatch];
UINT   s_count[PORT_TILES + 1];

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

} // namespace

void Flush(int kind) {
	if (s_count[kind] != 0) {
		D3DDevice_SetTexture(0, kind == kLines ? NULL : Tile(kind));
		g_pMGameGLInterface->DrawTriangleList(s_batch[kind], s_count[kind]);
		s_count[kind] = 0;
	}
}

void AddTriangle(const D3DVECTOR * p, int kind, const D3DVECTOR & eye, float size, UINT alpha) {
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
	DWORD colour = alpha << 24 | grey << 16 | grey << 8 | grey;
	if (s_count[kind] == kBatch) {
		Flush(kind);
	}
	Vertex * vertex = &s_batch[kind][s_count[kind]];
	for (UINT i = 0; i < 3; i++) {
		vertex[i].position = p[i];
		vertex[i].colour = colour;
		vertex[i].u = (p[i].x * rx + p[i].z * rz) / size;
		vertex[i].v = (flat ? -p[i].z : -p[i].y) / size;
	}
	s_count[kind] += 3;
}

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
	if (s_count[kLines] == kBatch) {
		Flush(kLines);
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
		s_batch[kLines][s_count[kLines]++] = corner[order[v]];
	}
}

KeptState::KeptState() {
	memcpy(this->render, D3D__RenderState, sizeof this->render);
	memcpy(this->stages, D3D__TextureState, sizeof this->stages);
	D3DDevice_GetTexture2(0, &this->texture);
	D3DDevice_GetTransform(D3DTS_WORLD, &this->world);
}

KeptState::~KeptState() {
	memcpy(D3D__RenderState, this->render, sizeof this->render);
	memcpy(D3D__TextureState, this->stages, sizeof this->stages);
	D3DDevice_SetTexture(0, this->texture);
	if (this->texture != NULL) {
		D3DResource_Release(this->texture);
	}
	D3DDevice_SetTransform(D3DTS_WORLD, &this->world);
}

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

void SetClearStates() {
	DWORD * render = D3D__RenderState;
	render[D3DRS_ZWRITEENABLE] = FALSE;
	render[D3DRS_ALPHABLENDENABLE] = TRUE;
	render[D3DRS_SRCBLEND] = D3DBLEND_SRCALPHA;
	render[D3DRS_DESTBLEND] = D3DBLEND_INVSRCALPHA;
	render[D3DRS_BLENDOP] = 0x8006;             // add
}

void SetLineStates() {
	D3D__TextureState[0][D3DTSS_COLOROP] = D3DTOP_SELECTARG2;
}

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

} // namespace PortDebug
#endif
