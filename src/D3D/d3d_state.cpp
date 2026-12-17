/* port/src/D3D/d3d_state.cpp -- the port's Direct3D (Xbox): the render and texture stage states.

   The states are two arrays the game writes into itself (the header's inline setters: the simple
   and the deferred render states, the deferred texture stage states) and the drawing path reads at
   each draw (host/d3d_state.c). The other states have a function each, which stores the value; a
   few also set states derived from it (ZBias: the polygon offsets). What the library also did at
   these calls was send the value to the GPU, and that the drawing path now takes from the arrays.

   D3DSIMPLERENDERSTATEENCODE gives the game the word it passes to SetRenderState_Simple for a
   simple state (and stores the state itself after); the dirty flags the game sets by
   D3DDIRTYFROMRENDERSTATE / TEXTURESTATE are kept, unread: nothing is deferred here. */
#include "d3d_device.h"
#include <string.h>

extern "C" {
DWORD D3D__RenderState[D3DRS_MAX];
DWORD D3D__TextureState[4][32];
DWORD D3D__DirtyFlags;
WORD * D3D__IndexData;

// the word for simple state i: the state's own number (the game hands it back as it is)
#define S8(i) (i), (i) + 1, (i) + 2, (i) + 3, (i) + 4, (i) + 5, (i) + 6, (i) + 7
const DWORD D3DSIMPLERENDERSTATEENCODE[82] = { S8(0), S8(8), S8(16), S8(24), S8(32), S8(40), S8(48), S8(56), S8(64), S8(72), 80, 81 };
#undef S8
const DWORD D3DDIRTYFROMRENDERSTATE[36] = { 0 };
const DWORD D3DDIRTYFROMTEXTURESTATE[22] = { 0 };
}

using namespace PortD3D;

namespace {

void Store(DWORD state, DWORD value) {
	if (state < D3DRS_MAX) D3D__RenderState[state] = value;
}

DWORD Dword(float f) {
	DWORD d;
	memcpy(&d, &f, 4);
	return d;
}

} // namespace

// The simple states: the game stores the value itself after this
extern "C" void D3DFASTCALL D3DDevice_SetRenderState_Simple(DWORD Method, DWORD Value) {
	(void)Method;
	(void)Value;
}

#define STORE(name, state) \
	extern "C" void WINAPI D3DDevice_SetRenderState_##name(DWORD Value) { Store(state, Value); }
STORE(VertexBlend, D3DRS_VERTEXBLEND)
STORE(FogColor, D3DRS_FOGCOLOR)
STORE(FillMode, D3DRS_FILLMODE)
STORE(BackFillMode, D3DRS_BACKFILLMODE)
STORE(TwoSidedLighting, D3DRS_TWOSIDEDLIGHTING)
STORE(NormalizeNormals, D3DRS_NORMALIZENORMALS)
STORE(ZEnable, D3DRS_ZENABLE)              // w-buffering: the projection's scale takes it at the draw
STORE(StencilEnable, D3DRS_STENCILENABLE)
STORE(StencilFail, D3DRS_STENCILFAIL)
STORE(FrontFace, D3DRS_FRONTFACE)
STORE(CullMode, D3DRS_CULLMODE)
STORE(TextureFactor, D3DRS_TEXTUREFACTOR)  // fixed function's combiner factors take it at the draw
STORE(LogicOp, D3DRS_LOGICOP)
STORE(EdgeAntiAlias, D3DRS_EDGEANTIALIAS)
STORE(MultiSampleAntiAlias, D3DRS_MULTISAMPLEANTIALIAS)
STORE(MultiSampleMask, D3DRS_MULTISAMPLEMASK)
STORE(ShadowFunc, D3DRS_SHADOWFUNC)
STORE(LineWidth, D3DRS_LINEWIDTH)
STORE(Dxt1NoiseEnable, D3DRS_DXT1NOISEENABLE)
STORE(YuvEnable, D3DRS_YUVENABLE)
STORE(OcclusionCullEnable, D3DRS_OCCLUSIONCULLENABLE)
STORE(StencilCullEnable, D3DRS_STENCILCULLENABLE)
STORE(RopZCmpAlwaysRead, D3DRS_ROPZCMPALWAYSREAD)
STORE(RopZRead, D3DRS_ROPZREAD)
STORE(DoNotCullUncompressed, D3DRS_DONOTCULLUNCOMPRESSED)
#undef STORE

// A depth bias of n: polygons offset by -n units and -n / 4 of their slope
extern "C" void WINAPI D3DDevice_SetRenderState_ZBias(DWORD Value) {
	float bias = -(float)Value;
	BOOL on = Value != 0;
	Store(D3DRS_POLYGONOFFSETZSLOPESCALE, Dword(0.25f * bias));
	Store(D3DRS_POLYGONOFFSETZOFFSET, Dword(bias));
	Store(D3DRS_POINTOFFSETENABLE, on);
	Store(D3DRS_WIREFRAMEOFFSETENABLE, on);
	Store(D3DRS_SOLIDOFFSETENABLE, on);
	Store(D3DRS_ZBIAS, Value);
}

// A pixel shader's texture modes, changed without changing the shader (d3d_pixel.cpp)
extern "C" void WINAPI D3DDevice_SetRenderState_PSTextureModes(DWORD Value) {
	Store(D3DRS_PSTEXTUREMODES, Value);
	PixelTextureModes(Value);
}

extern "C" void WINAPI D3DDevice_SetTextureState_BumpEnv(DWORD Stage, DWORD Type, DWORD Value) {
	if (Stage < 4 && Type < 32) D3D__TextureState[Stage][Type] = Value;
}

extern "C" void WINAPI D3DDevice_SetTextureState_BorderColor(DWORD Stage, DWORD Value) {
	if (Stage < 4) D3D__TextureState[Stage][D3DTSS_BORDERCOLOR] = Value;
}

extern "C" void WINAPI D3DDevice_SetTextureState_ColorKeyColor(DWORD Stage, DWORD Value) {
	if (Stage < 4) D3D__TextureState[Stage][D3DTSS_COLORKEYCOLOR] = Value;
}

// Any state by number: the simple and deferred ones stored, the others through their functions
extern "C" void WINAPI D3DDevice_SetRenderStateNotInline(DWORD State, DWORD Value) {
	switch (State) {
	case D3DRS_PSTEXTUREMODES: D3DDevice_SetRenderState_PSTextureModes(Value); break;
	case D3DRS_ZBIAS: D3DDevice_SetRenderState_ZBias(Value); break;
	case D3DRS_MULTISAMPLEMODE: D3DDevice_SetRenderState_MultiSampleMode(Value); break;
	case D3DRS_MULTISAMPLERENDERTARGETMODE: D3DDevice_SetRenderState_MultiSampleRenderTargetMode(Value); break;
	default: Store(State, Value); break;
	}
}

extern "C" void WINAPI D3DDevice_SetTextureStageStateNotInline(DWORD Stage, DWORD Type, DWORD Value) {
	if (Stage >= 4 || Type >= 32) return;
	if (Type == D3DTSS_TEXCOORDINDEX) D3DDevice_SetTextureState_TexCoordIndex(Stage, Value);
	else D3D__TextureState[Stage][Type] = Value;
}

namespace PortD3D {

// A new device's states, as Direct3D starts it: the render states from the depth test on (57),
// the texture stages modulating texture 0 and the diffuse colour in stage 0 and doing nothing after
void StateReset(BOOL depthBuffer) {
	static const DWORD render[89] = {
		0x00000203, 0x00000207, 0x00000000, 0x00000000, 0x00000000, 0x00000001, 0x00000000, 0x00000001,   // 57: depth test, alpha test, blending
		0x00000000, 0x00001d01, 0x01010101, 0x00001e00, 0x00001e00, 0x00000207, 0x00000000, 0xffffffff,   // 65: shading, colour writes, stencil
		0xffffffff, 0x00008006, 0x00000000, 0x00000004, 0x00000000, 0x00000000, 0x00000000, 0x00000000,   // 73: blend op and colour, swath, offsets
		0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x3f800000, 0x3f800000, 0x00000000, 0x00000000,   // 81: fog, wraps
		0x00000000, 0x00000000, 0x00000000, 0x00000001, 0x00000000, 0x00000001, 0x00000001, 0x00000002,   // 89: lighting, material sources
		0x00000001, 0x00000000, 0x00000000, 0x00000002, 0x00000001, 0x00000000, 0x00000000, 0x00000000,   // 97
		0x00000000, 0x3f800000, 0x00000000, 0x00000000, 0x00000000, 0x3f800000, 0x00000000, 0x00000000,   // 105: points
		0x42800000, 0x00000000, 0x3f800000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00001b02,   // 113: patches, texture modes, blend, fog colour, fill
		0x00001b02, 0x00000000, 0x00000000, 0x00000002, 0x00000000, 0x00001e00, 0x00000900, 0x00000901,   // 121: back fill, lighting, depth, stencil, faces
		0xffffffff, 0x00000000, 0x00000000, 0x00000000, 0x00000001, 0xffffffff, 0x00000000, 0x00000000,   // 129: factor, bias, logic op, multisampling
		0x00000200, 0x3f800000, 0x00000001, 0x00000000, 0x00000001, 0x00000001, 0x00000000, 0x00000000,   // 137: shadows, line width, DXT1 noise ...
		0x00000000,
	};
	static const BYTE texture[32] = {
		0x01, 0x01, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x01, 0x02, 0x01,
		0x01, 0x01, 0x02, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	};
	DWORD mode = D3D__RenderState[D3DRS_MULTISAMPLEMODE];   // the presentation's (d3d_device.cpp)
	memset(D3D__RenderState, 0, sizeof D3D__RenderState);
	for (DWORD i = 57; i < 57 + 89; i++)
		if (i != D3DRS_MULTISAMPLEMODE && i != 116) D3DDevice_SetRenderStateNotInline(i, render[i - 57]);
	D3D__RenderState[D3DRS_MULTISAMPLEMODE] = mode;
	Store(D3DRS_ZENABLE, depthBuffer);
	for (DWORD stage = 0; stage < 4; stage++) {
		for (DWORD i = 0; i < 32; i++) D3DDevice_SetTextureStageStateNotInline(stage, i, texture[i]);
		D3DDevice_SetTextureStageStateNotInline(stage, D3DTSS_TEXCOORDINDEX, stage);
	}
	D3D__TextureState[0][D3DTSS_COLOROP] = D3DTOP_MODULATE;
	D3D__TextureState[0][D3DTSS_ALPHAOP] = D3DTOP_SELECTARG1;
	D3D__DirtyFlags = 0;
}

} // namespace PortD3D
