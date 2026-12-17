/* port/src/D3D/d3d_ff.cpp -- the port's Direct3D (Xbox): the fixed-function vertex state at a draw, from
   the transforms, viewport, material and lights the port keeps (d3d_transform.cpp) and the render and
   texture stage states, as the drawing path takes it (include/port_ff.h): the model-view matrices,
   the composite one to the screen, the inverse for normals, the texture coordinate generation and
   matrices, and the lights in eye space with the material folded in. Direct3D's fixed-function
   pipeline as the Xbox's GPU runs it: positions go to screen coordinates (x and y in pixels, z
   scaled to the depth buffer's range), not clip space.

   The vertex shader's inputs (which colours it has, the texture coordinates' sizes) are still the
   library's (the drawing path passes them) until the port makes its own vertex shaders. */
#include "d3d_device.h"
#include "port_ff.h"
#include <math.h>
#include <string.h>

namespace {

using namespace PortD3D;

// the vertex shader's flags: which colours its vertices carry
const DWORD HAS_DIFFUSE = 0x400, HAS_SPECULAR = 0x800, HAS_BACKDIFFUSE = 0x1000, HAS_BACKSPECULAR = 0x2000;
// the colour material word: two bits per source, front emissive in the lowest
const DWORD CM_EMISSIVE = 0x03, CM_AMBIENT = 0x0C, CM_DIFFUSE = 0x30, CM_SPECULAR = 0xC0;
// the light kinds in the enable mask, two bits per light
const DWORD LIGHT_INFINITE = 1, LIGHT_LOCAL = 2, LIGHT_SPOT = 3;
const DWORD ZB_USEW = 2;

// a = a b (row vectors, as Direct3D)
void Multiply(D3DMATRIX * out, const D3DMATRIX * a, const D3DMATRIX * b) {
	D3DMATRIX r;
	for (int i = 0; i < 4; i++)
		for (int j = 0; j < 4; j++)
			r.m[i][j] = a->m[i][0] * b->m[0][j] + a->m[i][1] * b->m[1][j] + a->m[i][2] * b->m[2][j] + a->m[i][3] * b->m[3][j];
	*out = r;
}

// transposed into 16 floats: the GPU's column order
void Transposed(float * out, const D3DMATRIX * m) {
	for (int i = 0; i < 4; i++)
		for (int j = 0; j < 4; j++) out[i * 4 + j] = m->m[j][i];
}

// The inverse (scale 1 / the determinant), or with normalize off only the adjugate with the
// determinant's sign: the normals are normalised after, so only the direction matters.
// FALSE when singular.
BOOL Inverse(D3DMATRIX * out, const D3DMATRIX * m, BOOL scaled) {
	float a[4][4], inv[4][4];
	memcpy(a, m->m, sizeof a);
	// cofactors by 2x2 sub-determinants of the lower and upper row pairs
	float s0 = a[0][0] * a[1][1] - a[1][0] * a[0][1], s1 = a[0][0] * a[1][2] - a[1][0] * a[0][2];
	float s2 = a[0][0] * a[1][3] - a[1][0] * a[0][3], s3 = a[0][1] * a[1][2] - a[1][1] * a[0][2];
	float s4 = a[0][1] * a[1][3] - a[1][1] * a[0][3], s5 = a[0][2] * a[1][3] - a[1][2] * a[0][3];
	float c5 = a[2][2] * a[3][3] - a[3][2] * a[2][3], c4 = a[2][1] * a[3][3] - a[3][1] * a[2][3];
	float c3 = a[2][1] * a[3][2] - a[3][1] * a[2][2], c2 = a[2][0] * a[3][3] - a[3][0] * a[2][3];
	float c1 = a[2][0] * a[3][2] - a[3][0] * a[2][2], c0 = a[2][0] * a[3][1] - a[3][0] * a[2][1];
	float det = s0 * c5 - s1 * c4 + s2 * c3 + s3 * c2 - s4 * c1 + s5 * c0;
	if (det == 0.0f) return FALSE;
	inv[0][0] = a[1][1] * c5 - a[1][2] * c4 + a[1][3] * c3;
	inv[0][1] = -a[0][1] * c5 + a[0][2] * c4 - a[0][3] * c3;
	inv[0][2] = a[3][1] * s5 - a[3][2] * s4 + a[3][3] * s3;
	inv[0][3] = -a[2][1] * s5 + a[2][2] * s4 - a[2][3] * s3;
	inv[1][0] = -a[1][0] * c5 + a[1][2] * c2 - a[1][3] * c1;
	inv[1][1] = a[0][0] * c5 - a[0][2] * c2 + a[0][3] * c1;
	inv[1][2] = -a[3][0] * s5 + a[3][2] * s2 - a[3][3] * s1;
	inv[1][3] = a[2][0] * s5 - a[2][2] * s2 + a[2][3] * s1;
	inv[2][0] = a[1][0] * c4 - a[1][1] * c2 + a[1][3] * c0;
	inv[2][1] = -a[0][0] * c4 + a[0][1] * c2 - a[0][3] * c0;
	inv[2][2] = a[3][0] * s4 - a[3][1] * s2 + a[3][3] * s0;
	inv[2][3] = -a[2][0] * s4 + a[2][1] * s2 - a[2][3] * s0;
	inv[3][0] = -a[1][0] * c3 + a[1][1] * c1 - a[1][2] * c0;
	inv[3][1] = a[0][0] * c3 - a[0][1] * c1 + a[0][2] * c0;
	inv[3][2] = -a[3][0] * s3 + a[3][1] * s1 - a[3][2] * s0;
	inv[3][3] = a[2][0] * s3 - a[2][1] * s1 + a[2][2] * s0;
	float k = scaled ? 1.0f / det : (det < 0.0f ? -1.0f : 1.0f);
	for (int i = 0; i < 4; i++)
		for (int j = 0; j < 4; j++) out->m[i][j] = inv[i][j] * k;
	return TRUE;
}

// v (with w) by the upper 4x3 of m
void Transform(float * out, const D3DVECTOR * v, float w, const D3DMATRIX * m) {
	for (int j = 0; j < 3; j++) out[j] = v->x * m->m[0][j] + v->y * m->m[1][j] + v->z * m->m[2][j] + w * m->m[3][j];
}

void Normalize(float * v) {
	float len = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
	if (len > 0.0f) {
		v[0] /= len;
		v[1] /= len;
		v[2] /= len;
	}
}

// projection, then the viewport (screen pixels, the anti-aliasing scale, z to the depth range)
void ProjectionViewport(D3DMATRIX * out) {
	const Device & d = g_device;
	D3DMATRIX vp;
	memset(&vp, 0, sizeof vp);
	float sx = 0.5f * d.superSampleX * (float)d.viewport.Width;
	float sy = -0.5f * d.superSampleY * (float)d.viewport.Height;
	float sz = d.depthScale * (d.viewport.MaxZ - d.viewport.MinZ), oz = d.depthScale * d.viewport.MinZ, w = 1.0f;
	if (D3D__RenderState[D3DRS_ZENABLE] == ZB_USEW) {
		// w-buffering: w scaled to the buffer's range, and x, y and z with it, so their division by
		// w is unchanged
		w = d.depthScale / d.wFar;
		sx *= w;
		sy *= w;
		sz *= w;
		oz *= w;
	}
	vp._11 = sx;
	vp._41 = sx;
	vp._22 = sy;
	vp._42 = -sy;
	vp._33 = sz;
	vp._43 = oz;
	vp._44 = w;
	Multiply(out, &d.transform[D3DTS_PROJECTION], &vp);
}

// The texture matrix for a stage, as the GPU takes it (rows of four: s, t, r, q out of the
// coordinate's own components and 1), by how many components come in and go out; 0 if none fits
DWORD TextureMatrix(float * o, const D3DMATRIX * m, DWORD in, DWORD outCount, BOOL projected) {
	memset(o, 0, 16 * sizeof(float));
	// in 2: (s, t, 1), the third row of m is the constant; in 3: (s, t, r, 1), the fourth
	const int c = in == 2 ? 2 : 3;
	if (in != 2 && in != 3) return 0;
	const DWORD type = outCount << 4 | (projected ? 1 : 0);
	if (type != 0x20 && type != 0x30 && type != 0x31 && type != 0x41) return 0;
	for (int row = 0; row < 4; row++) {
		int col;   // which column of m makes this output row, -1 none (zero), -2 the constant 1
		if (row < 2) col = row;
		else if (row == 2) col = type == 0x30 || type == 0x41 ? 2 : -1;
		else col = type == 0x31 ? 2 : type == 0x41 ? 3 : -2;
		if (col == -2) {
			o[12 + 3] = 1.0f;
			continue;
		}
		if (col == -1) continue;
		o[row * 4 + 0] = m->m[0][col];
		o[row * 4 + 1] = m->m[1][col];
		if (c == 3) o[row * 4 + 2] = m->m[2][col];
		o[row * 4 + 3] = m->m[c][col];
	}
	return 1;
}

} // namespace

// The fixed-function vertex state for the next draw. vsFlags and vsDimensions: the current vertex
// shader's (its colours, its texture coordinates' sizes).
extern "C" void __cdecl port_ff_build(PortFF * o, unsigned int vsFlags, unsigned int vsDimensions) {
	const Device & d = g_device;
	D3DMATRIX modelView, m;

	// transforms: model-view per blend matrix, its inverse for normals, model-view-projection to the screen
	o->skin = D3D__RenderState[D3DRS_VERTEXBLEND];
	o->matrices = 1;
	o->inverse = 0;
	BOOL texgenNeedsInverse = FALSE;
	for (int s = 0; s < 4; s++) {
		DWORD g = D3D__TextureState[s][D3DTSS_TEXCOORDINDEX] & 0xFFFF0000;
		if (g == 0x10000 || g == 0x30000 || g == 0x50000) texgenNeedsInverse = TRUE;   // normal, reflection, sphere
	}
	for (DWORD i = 0; i < (o->skin ? 4u : 1u); i++) {
		Multiply(&modelView, &d.transform[D3DTS_WORLD + i], &d.transform[D3DTS_VIEW]);
		Transposed(o->mv[i], &modelView);
		if (i != 0) continue;
		if (texgenNeedsInverse || D3D__RenderState[D3DRS_LIGHTING]) {
			if (Inverse(&m, &modelView, !D3D__RenderState[D3DRS_NORMALIZENORMALS])) {
				memcpy(o->inv_mv0, &m, 12 * sizeof(float));
				o->inverse = 1;
			} else {
				o->inverse = 2;
			}
		}
		ProjectionViewport(&m);
		if (!o->skin) Multiply(&m, &modelView, &m);   // skinned: the blend is done in eye space
		Transposed(o->composite, &m);
	}

	// texture coordinates: generation (the GPU's modes) and matrices
	for (int s = 0; s < 4; s++) {
		DWORD index = D3D__TextureState[s][D3DTSS_TEXCOORDINDEX], flags = D3D__TextureState[s][D3DTSS_TEXTURETRANSFORMFLAGS];
		DWORD mode = 0;
		switch (index & 0xFFFF0000) {
		case 0x10000: mode = 0x8511; break;   // camera space normal
		case 0x20000: mode = 0x2400; break;   // camera space position (eye linear)
		case 0x30000: mode = 0x8512; break;   // reflection vector
		case 0x40000: mode = 0x2401; break;   // object linear
		case 0x50000: mode = 0x2402; break;   // sphere map
		}
		o->texgen[s][0] = o->texgen[s][1] = o->texgen[s][2] = mode;
		o->texmat_on[s] = flags != 0;
		if (flags) {
			DWORD in = 3;
			if (!(index & 0xFFFF0000)) {   // the vertex's own coordinate: its size
				in = (vsDimensions >> (8 * (index & 0xFFFF))) & 0xFF;
				if (in == 0) in = 2;
			}
			if (!TextureMatrix(o->texmat[s], &d.transform[D3DTS_TEXTURE0 + s], in, flags & 0xFF, (flags & 0x100) != 0))
				o->texmat_on[s] = 2;
		}
	}

	// lights
	o->lighting = D3D__RenderState[D3DRS_LIGHTING] != 0;
	o->nlights = 0;
	o->enable_mask = 0;
	if (!o->lighting) return;
	o->specular_on = TRUE;
	DWORD cm = 0;   // which of the material's colours come from the vertex
	if (D3D__RenderState[D3DRS_COLORVERTEX]) {
		for (int i = 0; i < 8; i++) cm = cm << 2 | D3D__RenderState[D3DRS_BACKSPECULARMATERIALSOURCE + i];
		if (!(vsFlags & HAS_DIFFUSE)) cm &= ~0x0055u;
		if (!(vsFlags & HAS_SPECULAR)) cm &= ~0x00AAu;
		if (!(vsFlags & HAS_BACKDIFFUSE)) cm &= ~0x5500u;
		if (!(vsFlags & HAS_BACKSPECULAR)) cm &= ~0xAA00u;
	}
	o->color_material = cm;

	// the scene's ambient and the material's emission; with the ambient from the vertex the GPU takes
	// them the other way round (the scene's ambient as the emission's factor)
	const D3DMATERIAL8 & mat = d.material;
	DWORD amb = D3D__RenderState[D3DRS_AMBIENT];
	float ar = (float)((amb >> 16) & 0xFF) / 255.0f, ag = (float)((amb >> 8) & 0xFF) / 255.0f, ab = (float)(amb & 0xFF) / 255.0f;
	if (cm & CM_AMBIENT) {
		o->emission[0] = ar; o->emission[1] = ag; o->emission[2] = ab;
		o->scene_ambient[0] = mat.Emissive.r; o->scene_ambient[1] = mat.Emissive.g; o->scene_ambient[2] = mat.Emissive.b;
	} else if (cm & CM_EMISSIVE) {
		o->scene_ambient[0] = ar * mat.Ambient.r; o->scene_ambient[1] = ag * mat.Ambient.g; o->scene_ambient[2] = ab * mat.Ambient.b;
		o->emission[0] = o->emission[1] = o->emission[2] = 1.0f;
	} else {
		o->scene_ambient[0] = ar * mat.Ambient.r + mat.Emissive.r;
		o->scene_ambient[1] = ag * mat.Ambient.g + mat.Emissive.g;
		o->scene_ambient[2] = ab * mat.Ambient.b + mat.Emissive.b;
		o->emission[0] = o->emission[1] = o->emission[2] = 0.0f;
	}
	o->mat_alpha = mat.Diffuse.a;

	DWORD n = 0;
	for (const Light * L = d.enabled; L != NULL && n < 8; L = L->next, n++) {
		const D3DLIGHT8 & l = L->light;
		// the light's colours, times the material's unless the vertex gives that colour
		const BOOL va = (cm & CM_AMBIENT) != 0, vd = (cm & CM_DIFFUSE) != 0, vs = (cm & CM_SPECULAR) != 0;
		o->l_amb[n][0] = va ? l.Ambient.r : mat.Ambient.r * l.Ambient.r;
		o->l_amb[n][1] = va ? l.Ambient.g : mat.Ambient.g * l.Ambient.g;
		o->l_amb[n][2] = va ? l.Ambient.b : mat.Ambient.b * l.Ambient.b;
		o->l_dif[n][0] = vd ? l.Diffuse.r : mat.Diffuse.r * l.Diffuse.r;
		o->l_dif[n][1] = vd ? l.Diffuse.g : mat.Diffuse.g * l.Diffuse.g;
		o->l_dif[n][2] = vd ? l.Diffuse.b : mat.Diffuse.b * l.Diffuse.b;
		o->l_spc[n][0] = vs ? l.Specular.r : mat.Specular.r * l.Specular.r;
		o->l_spc[n][1] = vs ? l.Specular.g : mat.Specular.g * l.Specular.g;
		o->l_spc[n][2] = vs ? l.Specular.b : mat.Specular.b * l.Specular.b;
		if (l.Type == D3DLIGHT_DIRECTIONAL) {
			// toward the light in eye space, and the half vector with the eye's direction (0, 0, -1)
			float dir[3], half[3];
			Transform(dir, &L->toward, 0.0f, &d.transform[D3DTS_VIEW]);
			Normalize(dir);
			half[0] = dir[0];
			half[1] = dir[1];
			half[2] = dir[2] - 1.0f;
			Normalize(half);
			o->enable_mask |= LIGHT_INFINITE << (n * 2);
			o->l_range[n] = 1e30f;
			memcpy(o->l_dir[n], dir, sizeof dir);
			memcpy(o->l_half[n], half, sizeof half);
		} else {
			Transform(o->l_pos[n], &l.Position, 1.0f, &d.transform[D3DTS_VIEW]);
			o->l_range[n] = l.Range;
			o->l_att[n][0] = l.Attenuation0;
			o->l_att[n][1] = l.Attenuation1;
			o->l_att[n][2] = l.Attenuation2;
			o->enable_mask |= (l.Type == D3DLIGHT_POINT ? LIGHT_LOCAL : LIGHT_SPOT) << (n * 2);
		}
	}
	o->nlights = n;
}
