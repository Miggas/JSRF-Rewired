/* port/src/D3D/d3d_pixel.cpp -- the port's Direct3D (Xbox): pixel shaders, and what the GPU's texture
   stages and the passthrough vertex program are set to at a draw.

   A pixel shader is the register combiners' settings (D3DPIXELSHADERDEF), which go to render states
   0 to 56 when it is set, and its texture modes (the stage program). Without one, the combiners come
   from the texture stage states (the drawing path builds them) and the stage program from the
   textures: none, 2D, 3D or cube, or bump mapping when the stage before bumps.

   The bump environment (each stage's 2x2 matrix, luminance scale and offset) belongs to the GPU's
   texture unit after the bump stage: unit = stage + 1 without a pixel shader, = stage with one.

   The passthrough program draws pre-transformed (XYZRHW) vertices: the position scaled to the
   render target (c[0]) and offset (c[1]), w made 1 / w, colours and texture coordinates passed on,
   fog from the specular's alpha (no fog table), from z (an orthographic projection) or 1 / w. The
   port's own three, written here in the GPU's encoding (render/vertex_program.c has the fields). */
#include "d3d_device.h"
#include "port_d3d.h"
#include <string.h>

extern "C" {
void * __stdcall GlobalAlloc(UINT flags, SIZE_T bytes);
void * __stdcall LocalFree(void * p);
}

using namespace PortD3D;

namespace {

struct PixelShader {
	DWORD             refCount;
	D3DPIXELSHADERDEF def;
};

PixelShader * s_pixel;
DWORD s_textureModes;   // the stage program a shader sets (its own, or SetRenderState_PSTextureModes')

// the stage program's modes (5 bits a stage)
enum { MODE_NONE, MODE_2D, MODE_3D, MODE_CUBE, MODE_PASSTHRU, MODE_CLIPPLANE, MODE_BUMP, MODE_BUMP_LUMINANCE,
       MODE_DOT_ZW = 0x0A, MODE_DOT_STR_3D = 0x0D, MODE_DOT_STR_CUBE = 0x0E, MODE_DOTPRODUCT = 0x11 };
const DWORD FORMAT_CUBEMAP = 4, TEXMODE_ADJUST = 0x100;

BOOL Cube(const D3DBaseTexture * t) { return (t->Format & FORMAT_CUBEMAP) != 0; }
BOOL Volume(const D3DBaseTexture * t) { return (t->Format & 0xF0) == 0x30; }
BOOL DepthFormat(const D3DBaseTexture * t) {
	DWORD f = (t->Format >> 8) & 0xFF;
	return f >= 0x2A && f <= 0x31;
}

// ---- the passthrough programs, in the GPU's encoding ----

enum { MAC_MOV = 1, MAC_MUL = 2, MAC_ADD = 3 };
enum { ILU_MOV = 1, ILU_RCP = 2 };
enum { MUX_TEMP = 1, MUX_INPUT = 2, MUX_CONST = 3 };
enum { O_POS = 0, O_D0 = 3, O_D1 = 4, O_FOG = 5, O_PTS = 6, O_B0 = 7, O_B1 = 8, O_T0 = 9 };
const DWORD XYZW = 0x1B, XXXX = 0x00, ZZZZ = 0xAA, WWWW = 0xFF;

struct Src { DWORD mux, reg, swizzle; };
const Src NONE = { MUX_TEMP, 0, XYZW };   // a source the operation doesn't read

Src Input(DWORD v, DWORD sw = XYZW) { Src s = { MUX_INPUT, v, sw }; return s; }
Src Temp(DWORD r, DWORD sw = XYZW) { Src s = { MUX_TEMP, r, sw }; return s; }
Src Const(DWORD c, DWORD sw = XYZW) { Src s = { MUX_CONST, c, sw }; return s; }

// One instruction: the MAC's or the ILU's operation (sources A, B, C: A and B for the MAC, C for
// the ILU and for ADD), written to a temp (mask) and/or an output (mask, from the ILU or the MAC)
void Encode(DWORD * w, DWORD mac, DWORD ilu, Src a, Src b, Src c, DWORD temp, DWORD tempMask, DWORD out, DWORD outMask, BOOL last) {
	DWORD input = 0, cnst = 0;
	const Src * s[3] = { &a, &b, &c };
	for (int i = 0; i < 3; i++) {   // one input and one constant an instruction, shared
		if (s[i]->mux == MUX_INPUT) input = s[i]->reg;
		if (s[i]->mux == MUX_CONST) cnst = s[i]->reg;
	}
	w[0] = 0;
	w[1] = ilu << 25 | mac << 21 | cnst << 13 | input << 9 | a.swizzle;
	w[2] = a.reg << 28 | a.mux << 26 | b.swizzle << 17 | b.reg << 13 | b.mux << 11 | c.swizzle << 2 | (c.reg >> 2);
	w[3] = (c.reg & 3) << 30 | c.mux << 28 | (mac ? tempMask : 0) << 24 | temp << 20 | (mac ? 0 : tempMask) << 16
	     | outMask << 12 | (outMask ? 1u << 11 : 0) | out << 3 | (ilu && !mac && outMask ? 1u << 2 : 0) | (last ? 1u : 0);
}

enum { FOG_SPECULAR, FOG_Z, FOG_W };
DWORD s_passthrough[3][14][4];
DWORD s_passthroughCount[3];
int   s_passthroughVsh[3];                  // the renderer's handles, made at first use
DWORD s_passthroughLength[3], s_passthroughInputs[3];

void BuildPassthrough(int fog) {
	DWORD (*p)[4] = s_passthrough[fog];
	int n = 0;
	Encode(p[n++], MAC_MOV, 0, Input(3), NONE, NONE, 0, 0, O_D0, 0xF, FALSE);           // colours
	Encode(p[n++], MAC_MOV, 0, Input(4), NONE, NONE, 0, 0, O_D1, 0xF, FALSE);
	Encode(p[n++], MAC_MOV, 0, Input(7), NONE, NONE, 0, 0, O_B0, 0xF, FALSE);
	Encode(p[n++], MAC_MOV, 0, Input(8), NONE, NONE, 0, 0, O_B1, 0xF, FALSE);
	for (DWORD t = 0; t < 4; t++)                                                              // texture coordinates
		Encode(p[n++], MAC_MOV, 0, Input(9 + t), NONE, NONE, 0, 0, O_T0 + t, 0xF, FALSE);
	Encode(p[n++], MAC_MOV, 0, Input(1, XXXX), NONE, NONE, 0, 0, O_PTS, 0xF, FALSE);     // point size
	if (fog == FOG_SPECULAR)
		Encode(p[n++], MAC_MOV, 0, Input(4, WWWW), NONE, NONE, 0, 0, O_FOG, 0xF, FALSE);
	else if (fog == FOG_Z)
		Encode(p[n++], MAC_MOV, 0, Input(0, ZZZZ), NONE, NONE, 0, 0, O_FOG, 0xF, FALSE);
	else
		Encode(p[n++], 0, ILU_RCP, NONE, NONE, Input(0, WWWW), 0, 0, O_FOG, 0xF, FALSE);
	// the position: (x, y, z, 1 / w) scaled by c[0], plus c[1]
	Encode(p[n++], MAC_MOV, 0, Input(0), NONE, NONE, 1, 0xF, 0, 0, FALSE);                // r1 = v0
	Encode(p[n++], 0, ILU_RCP, NONE, NONE, Input(0, WWWW), 1, 0x1, 0, 0, FALSE);          // r1.w = 1 / v0.w
	Encode(p[n++], MAC_MUL, 0, Temp(1), Const(0), NONE, 2, 0xF, 0, 0, FALSE);             // r2 = r1 c[0]
	Encode(p[n++], MAC_ADD, 0, Temp(2), NONE, Const(1), 0, 0, O_POS, 0xF, TRUE);         // oPos = r2 + c[1]
	s_passthroughCount[fog] = (DWORD)n;
}

} // namespace

// ---- pixel shaders ----

extern "C" HRESULT WINAPI D3DDevice_CreatePixelShader(const D3DPIXELSHADERDEF * pPSDef, DWORD * pHandle) {
	PixelShader * p = (PixelShader *)GlobalAlloc(0, sizeof(PixelShader));
	if (p == NULL) return E_OUTOFMEMORY;
	p->refCount = 1;
	p->def = *pPSDef;
	*pHandle = (DWORD)(size_t)p;
	return S_OK;
}

extern "C" void WINAPI D3DDevice_DeletePixelShader(DWORD Handle) {
	PixelShader * p = (PixelShader *)(size_t)Handle;
	if (--p->refCount == 0) {
		if (s_pixel == p) s_pixel = NULL;
		LocalFree(p);
	}
}

extern "C" void WINAPI D3DDevice_SetPixelShader(DWORD Handle) {
	PixelShader * p = (PixelShader *)(size_t)Handle;
	s_pixel = p;
	if (p == NULL) return;
	// the combiners' settings are render states 0-56, the definition's words in order up to its
	// last three (the texture modes, kept apart, and what follows)
	memcpy(D3D__RenderState, &p->def, (sizeof p->def / 4 - 3) * 4);
	D3D__RenderState[D3DRS_PSTEXTUREMODES] = p->def.PSTextureModes;
	s_textureModes = p->def.PSTextureModes;
}

namespace {
BYTE Unit(float f) {   // 0 to 1 as a byte, rounded
	if (f > 1.0f) f = 1.0f;
	else if (f < 0.0f) f = 0.0f;
	return (BYTE)(f * 255.0f + 0.5f);
}
}

// A constant (four floats) as the combiners take it, an ARGB colour, into every register of the
// shader's that names it: its c0 and c1 per combiner stage, the final combiner's two
extern "C" void WINAPI D3DDevice_SetPixelShaderConstant(DWORD Register, const void * pConstantData, DWORD ConstantCount) {
	const PixelShader * p = s_pixel;
	const float * f = (const float *)pConstantData;
	if (p == NULL) return;
	for (DWORD i = 0; i < ConstantCount; i++, Register++, f += 4) {
		DWORD c = (DWORD)Unit(f[3]) << 24 | (DWORD)Unit(f[0]) << 16 | (DWORD)Unit(f[1]) << 8 | Unit(f[2]);
		for (DWORD r = 0; r < 8; r++) {
			if (((p->def.PSC0Mapping >> (4 * r)) & 0xF) == Register) D3D__RenderState[D3DRS_PSCONSTANT0_0 + r] = c;
			if (((p->def.PSC1Mapping >> (4 * r)) & 0xF) == Register) D3D__RenderState[D3DRS_PSCONSTANT1_0 + r] = c;
		}
		for (DWORD r = 0; r < 2; r++)
			if (((p->def.PSFinalCombinerConstants >> (4 * r)) & 0xF) == Register) D3D__RenderState[D3DRS_PSFINALCOMBINERCONSTANT0 + r] = c;
	}
}

namespace PortD3D {

void PixelTextureModes(DWORD modes) { s_textureModes = modes; }

void PixelReset() {
	s_pixel = NULL;
	s_textureModes = 0;
	BuildPassthrough(FOG_SPECULAR);
	BuildPassthrough(FOG_Z);
	BuildPassthrough(FOG_W);
}

// The stage program for the next draw
DWORD StageProgram() {
	const Device & d = g_device;
	DWORD program = 0;
	if (s_pixel == NULL) {
		for (int stage = 3; stage >= 0; stage--) {
			const D3DBaseTexture * t = d.texture[stage];
			DWORD mode = MODE_2D;
			if (t == NULL) mode = MODE_NONE;
			else if (stage && D3D__TextureState[stage - 1][D3DTSS_COLOROP] == D3DTOP_BUMPENVMAP) mode = MODE_BUMP;
			else if (stage && D3D__TextureState[stage - 1][D3DTSS_COLOROP] == D3DTOP_BUMPENVMAPLUMINANCE) mode = MODE_BUMP_LUMINANCE;
			else if (Cube(t)) mode = MODE_CUBE;
			else if (Volume(t)) mode = MODE_3D;
			program = program << 5 | mode;
		}
		return program;
	}
	DWORD modes = s_textureModes;
	if (!(s_pixel->def.PSFinalCombinerConstants & TEXMODE_ADJUST)) return modes;
	// the shader's modes fitted to the textures set
	for (int stage = 3; stage >= 0; stage--) {
		DWORD mode = (modes >> (stage * 5)) & 0x1F;
		const D3DBaseTexture * t = d.texture[stage];
		if (t == NULL && mode != MODE_PASSTHRU && mode != MODE_CLIPPLANE && mode != MODE_DOT_ZW && mode != MODE_DOTPRODUCT)
			mode = MODE_NONE;
		else if (mode >= MODE_2D && mode <= MODE_CUBE)
			mode = Cube(t) ? MODE_CUBE : (Volume(t) || DepthFormat(t)) ? MODE_3D : MODE_2D;
		else if (mode == MODE_DOT_STR_3D || mode == MODE_DOT_STR_CUBE)
			mode = Cube(t) ? MODE_DOT_STR_CUBE : MODE_DOT_STR_3D;
		program = program << 5 | mode;
	}
	return program;
}

} // namespace PortD3D

// The pixel shader's part of the device view
extern "C" void __cdecl port_d3d_pixel_view(PortD3DView * v) {
	v->pixel_shader = s_pixel;
	v->shader_spec_fog = s_pixel != NULL && (s_pixel->def.PSFinalCombinerInputsABCD | s_pixel->def.PSFinalCombinerInputsEFG) != 0;
	v->stage_program = StageProgram();
	memset(v->bump, 0, sizeof v->bump);
	for (int unit = 1; unit <= 3; unit++) {
		int stage = s_pixel != NULL ? unit : unit - 1;
		memcpy(v->bump[unit], &D3D__TextureState[stage][D3DTSS_BUMPENVMAT00], 6 * sizeof(DWORD));
	}
}

// The passthrough program for the next draw, by the fog in use
extern "C" int __cdecl port_d3d_passthrough(uint32_t * length, uint32_t * inputs) {
	const D3DMATRIX & p = g_device.transform[D3DTS_PROJECTION];
	int fog = FOG_W;
	if (D3D__RenderState[D3DRS_FOGTABLEMODE] == 0) fog = FOG_SPECULAR;
	else if (p._14 == 0.0f && p._24 == 0.0f && p._34 == 0.0f && p._44 == 1.0f) fog = FOG_Z;   // orthographic
	if (!s_passthroughVsh[fog] && s_passthroughCount[fog])
		s_passthroughVsh[fog] = TranslateProgram((const DWORD (*)[4])s_passthrough[fog], s_passthroughCount[fog],
		                                         &s_passthroughLength[fog], &s_passthroughInputs[fog]);
	*length = s_passthroughLength[fog];
	*inputs = s_passthroughInputs[fog];
	return s_passthroughVsh[fog];
}
