/* port/src/D3D/d3d_shader.cpp -- the port's Direct3D (Xbox): vertex shaders, the vertex streams and
   indices, the vertex constants and the attributes' current values.

   A vertex shader is the vertex layout (16 slots: which stream, the offset in a vertex, the GPU's
   size-and-type byte) and, for a programmable one, its program (instructions of four dwords) and the
   constants its declaration sets. A fixed-function shader can also be an FVF code. A shader with
   pre-transformed positions (XYZRHW) is drawn by the passthrough program.

   The constants: 192 of four floats as the GPU numbers them (Direct3D's c[-96] to c[95] plus 96),
   then the 16 attributes' current values (what a vertex lacking an input reads). Besides the game's
   own, Direct3D keeps some for itself, worked out here at the draw from the state they depend on:
   the viewport's scale and offset (c[58], c[59]) and the passthrough program's c[0] and c[1].

   What the drawing path reads for a draw: port_d3d_vertex_view. */
#include "d3d_device.h"
#include "port_d3d.h"
#include <string.h>

extern "C" {
void * __stdcall GlobalAlloc(UINT flags, SIZE_T bytes);
void * __stdcall LocalFree(void * p);
float __cdecl port_screen_2d_x_for(DWORD width, DWORD height);   // host/screen.cpp
void __cdecl port_d3d_constants_write(DWORD first, const void * data, DWORD n);   // host/d3d_constants.c
DWORD __cdecl port_native_vertex_data(INT reg);                                  // host/d3d_native.c
}

using namespace PortD3D;

namespace {

const DWORD VS_WRITE = 0x1, VS_PASSTHROUGH = 0x2, VS_STATE = 0x8, VS_PROGRAM = 0x10;
const DWORD VS_HASDIFFUSE = 0x400, VS_HASSPECULAR = 0x800, VS_HASBACKDIFFUSE = 0x1000, VS_HASBACKSPECULAR = 0x2000;
const DWORD SAT_DISABLED = 2, SAT_FLOAT = 2, SAT_UB_D3D = 0;
enum { SLOT_POSITION, SLOT_WEIGHT, SLOT_NORMAL, SLOT_DIFFUSE, SLOT_SPECULAR, SLOT_FOG, SLOT_POINTSIZE,
       SLOT_BACKDIFFUSE, SLOT_BACKSPECULAR, SLOT_TEXTURE0 };
const DWORD TYPE_ORDINARY = 0x2078, TYPE_STATE = 0x7378;   // a program's first word: its kind
const DWORD CM_NORESERVED = 0x10;                          // SetShaderConstantMode

// fixed function's own constants, c[60] to c[62]: (0, 0.5, 1, 2), (-1, 0, 1, 2), (0, 0, -1, 0)
const float kFixedFunctionConstants[12] = { 0.0f, 0.5f, 1.0f, 2.0f, -1.0f, 0.0f, 1.0f, 2.0f, 0.0f, 0.0f, -1.0f, 0.0f };

struct Slot { DWORD stream, offset, sizeAndType; BYTE flags, source, pad[2]; };

struct Shader {
	DWORD    refCount, flags, dimensionality;
	Slot     slot[16];
	DWORD    instructions;        // the program's, 4 dwords each
	DWORD    constantWords;       // the declaration's constants: address, count of 4, the floats
	int      vsh;                 // the renderer's handle for the program (0 none)
	DWORD    packed, inputs;      // its length as the renderer runs it, the inputs it reads
	DWORD    data[1];             // the program, then the constants
};

Shader   s_fvf;                       // the shader an FVF code makes (one at a time, as Direct3D)
Shader * s_shader = &s_fvf;
BYTE     s_mapping[32];               // input i reads slot s_mapping[i] (fixed function, then programs)
PortD3DStream s_stream[16];
DWORD    s_indexBase;
D3DIndexBuffer * s_indices;
float    s_const[208][4];
BOOL     s_noReserved;
float    s_screenOffsetX, s_screenOffsetY;

// Into the port's image and the drawing path's (the renderer sends a program only the constants
// changed since it last ran, so an unchanged write isn't passed on)
void SetConstants(DWORD row, const void * data, DWORD rows) {
	if (row >= 208) return;
	if (row + rows > 208) rows = 208 - row;
	if (!memcmp(s_const[row], data, rows * 16)) return;
	memcpy(s_const[row], data, rows * 16);
	port_d3d_constants_write(row * 4, data, rows * 4);
}

// An attribute given a value: always passed on, as the drawing path keeps which attributes were
// ever given one (an input never given one is drawn as absent: a lit draw's missing normal faces
// the viewer)
void Attribute(INT reg, float a, float b, float c, float d) {
	const float v[4] = { a, b, c, d };
	DWORD row = 192 + (reg < 0 ? 0 : (DWORD)reg);
	if (row >= 208) return;
	memcpy(s_const[row], v, sizeof v);
	port_d3d_constants_write(row * 4, v, 4);
}

// The vertex layout an FVF code gives: position (and blend weights), normal, colours, texture
// coordinates, packed in that order in one stream
void FromFvf(Shader * s, DWORD fvf) {
	static const DWORD texCount[4] = { 2, 3, 4, 1 };
	DWORD offset = 0, pos = fvf & 0x00E;
	memset(s, 0, sizeof *s);
	for (int i = 0; i < 16; i++) s->slot[i].sizeAndType = SAT_DISABLED;
	if (pos == 0x004) {   // XYZRHW
		s->flags |= VS_PASSTHROUGH;
		s->slot[SLOT_POSITION].sizeAndType = 4 << 4 | SAT_FLOAT;
		offset = 16;
	} else if (pos != 0) {
		s->slot[SLOT_POSITION].sizeAndType = 3 << 4 | SAT_FLOAT;
		offset = 12;
		if (pos >= 0x006) {   // XYZB1-4: blend weights
			DWORD weights = ((pos - 0x006) >> 1) + 1;
			s->slot[SLOT_WEIGHT].offset = offset;
			s->slot[SLOT_WEIGHT].sizeAndType = weights << 4 | SAT_FLOAT;
			offset += weights * 4;
		}
	}
	if (fvf & 0x010) {
		s->slot[SLOT_NORMAL].offset = offset;
		s->slot[SLOT_NORMAL].sizeAndType = 3 << 4 | SAT_FLOAT;
		offset += 12;
	}
	if (fvf & 0x040) {
		s->slot[SLOT_DIFFUSE].offset = offset;
		s->slot[SLOT_DIFFUSE].sizeAndType = 4 << 4 | SAT_UB_D3D;
		s->flags |= VS_HASDIFFUSE;
		offset += 4;
	}
	if (fvf & 0x080) {
		s->slot[SLOT_SPECULAR].offset = offset;
		s->slot[SLOT_SPECULAR].sizeAndType = 4 << 4 | SAT_UB_D3D;
		s->flags |= VS_HASSPECULAR;
		offset += 4;
	}
	DWORD n = (fvf >> 8) & 0xF, formats = fvf >> 16;
	for (DWORD i = 0; i < n && i < 4; i++, formats >>= 2) {
		DWORD count = texCount[formats & 3];
		s->slot[SLOT_TEXTURE0 + i].offset = offset;
		s->slot[SLOT_TEXTURE0 + i].sizeAndType = count << 4 | SAT_FLOAT;
		s->dimensionality |= count << (i * 8);
		offset += count * 4;
	}
}

// A declaration's tokens: the streams' layouts (and for fixed function, which colours and texture
// coordinate sizes); the constants are taken by DeclaredConstants
void FromDeclaration(Shader * s, const DWORD * t, BOOL fixedFunction) {
	static const BYTE units[8] = { 0, 1, 2, 3, 4, 0, 0, 3 }, bytes[8] = { 1, 2, 4, 0, 1, 2, 4, 0 };
	DWORD offset = 0, stream = 0;
	for (;; t++) {
		DWORD token = *t;
		switch (token >> 29) {
		case 1:   // stream
			stream = token & 0xF;
			offset = 0;
			break;
		case 2:   // stream data: a register, or bytes or dwords to skip
			if (token & 0x10000000) {
				DWORD count = (token >> 16) & 0xF;
				offset += token & 0x08000000 ? count : count * 4;
			} else {
				DWORD sat = (token >> 16) & 0xFF, reg = token & 0x1F;
				if (reg >= 16) break;
				Slot & sl = s->slot[reg];
				sl.offset = offset;
				sl.stream = stream;
				sl.sizeAndType = sat;
				sl.flags = 0;
				if (fixedFunction) {
					if (reg >= SLOT_TEXTURE0 && reg <= SLOT_TEXTURE0 + 3) {
						DWORD dim = (sat >> 4) & 0xF;
						if (dim == 7) dim = 4;
						else if (sat == 0x16) dim = 3;   // packed normal
						s->dimensionality |= dim << (8 * (reg - SLOT_TEXTURE0));
					}
					if (reg == SLOT_DIFFUSE) s->flags |= VS_HASDIFFUSE;
					if (reg == SLOT_SPECULAR) s->flags |= VS_HASSPECULAR;
					if (reg == SLOT_BACKDIFFUSE) s->flags |= VS_HASBACKDIFFUSE;
					if (reg == SLOT_BACKSPECULAR) s->flags |= VS_HASBACKSPECULAR;
				}
				offset += units[(sat >> 4) & 7] * bytes[sat & 7];
			}
			break;
		case 3: {   // tessellator: a register made by the GPU
			DWORD reg = token & 0x1F;
			if (reg >= 16) break;
			Slot & sl = s->slot[reg];
			sl.offset = 0;
			sl.stream = 0;
			sl.sizeAndType = SAT_DISABLED;
			sl.source = (BYTE)((token >> 20) & 0xF);
			sl.flags = token & 0x10000000 ? 2 : 1;
			break;
		}
		case 4:   // constants: skipped here
			t += 4 * ((token >> 25) & 0xF);
			break;
		case 7:   // end
			return;
		}
	}
}

// The declaration's constants, as (address, count) and the floats: words needed, and written to out
DWORD DeclaredConstants(const DWORD * t, DWORD * out) {
	DWORD words = 0;
	for (; *t != 0xFFFFFFFF; t++)
		if ((*t >> 29) == 4) {
			DWORD count = (*t >> 25) & 0xF, address = *t & 0xFF;
			if (out) {
				out[words] = address;
				out[words + 1] = count;
				memcpy(&out[words + 2], t + 1, count * 16);
			}
			words += 2 + count * 4;
			t += count * 4;
		}
	return words;
}

} // namespace

int PortD3D::TranslateProgram(const DWORD (*w)[4], DWORD n, DWORD * packed, DWORD * inputs) {
	static uint32_t image[136][4], out[136][4];   // the size of the GPU's program memory
	memset(image, 0, sizeof image);
	memcpy(image, w, (n < 136 ? n : 136) * 16);
	int m = vsh_pack_program((const uint32_t (*)[4])image, 0, out);
	*packed = m > 0 ? (DWORD)m : 0;
	*inputs = vsh_program_inputs((const uint32_t (*)[4])image, 0);
	return m > 0 ? render_vsh_new((const uint32_t (*)[4])out, m) : 0;
}

namespace {

Shader * FromHandle(DWORD h) { return (Shader *)(size_t)(h - 1); }

} // namespace

extern "C" HRESULT WINAPI D3DDevice_CreateVertexShader(const DWORD * pDeclaration, const DWORD * pFunction, DWORD * pHandle, DWORD Usage) {
	DWORD kind = 0, instructions = 0;
	if (pFunction != NULL) {
		kind = pFunction[0] & 0xFFFF;
		instructions = pFunction[0] >> 16;
	}
	DWORD constantWords = pDeclaration != NULL ? DeclaredConstants(pDeclaration, NULL) : 0;
	Shader * s = (Shader *)GlobalAlloc(0x40, sizeof(Shader) + (instructions * 4 + constantWords) * 4);
	if (s == NULL) return E_OUTOFMEMORY;
	s->refCount = 1;
	s->flags = Usage;
	for (int i = 0; i < 16; i++) s->slot[i].sizeAndType = SAT_DISABLED;
	if (pDeclaration != NULL) FromDeclaration(s, pDeclaration, pFunction == NULL);
	if (pFunction != NULL) {
		s->flags |= VS_PROGRAM;
		if (kind != TYPE_ORDINARY) s->flags |= VS_WRITE;   // a program that writes constants
		if (kind == TYPE_STATE) s->flags |= VS_STATE;
		s->instructions = instructions;
		memcpy(s->data, pFunction + 1, instructions * 16);
		s->vsh = TranslateProgram((const DWORD (*)[4])s->data, instructions, &s->packed, &s->inputs);
	}
	if (constantWords) DeclaredConstants(pDeclaration, s->data + instructions * 4);
	s->constantWords = constantWords;
	*pHandle = (DWORD)(size_t)s | 1;
	return S_OK;
}

extern "C" void WINAPI D3DDevice_DeleteVertexShader(DWORD Handle) {
	Shader * s = FromHandle(Handle);
	if (--s->refCount == 0) {
		if (s_shader == s) s_shader = &s_fvf;
		render_vsh_free(s->vsh);
		LocalFree(s);
	}
}

extern "C" void WINAPI D3DDevice_SetVertexShader(DWORD Handle) {
	Shader * s;
	if (Handle & 1) {
		s = FromHandle(Handle);
	} else {
		s = &s_fvf;
		FromFvf(s, Handle);
	}
	s_shader = s;
	if (s->flags & VS_PROGRAM) {
		// the program was translated when created; the declaration's constants are loaded now
		for (DWORD w = 0; w < s->constantWords;) {
			const DWORD * c = s->data + s->instructions * 4 + w;
			SetConstants(c[0], c + 2, c[1]);
			w += 2 + c[1] * 4;
		}
		return;
	}
	// what fixed function reads for colours the vertices lack: white, no specular
	if (!(s->flags & VS_HASDIFFUSE)) Attribute(SLOT_DIFFUSE, 1, 1, 1, 1);
	if (!(s->flags & VS_HASSPECULAR)) Attribute(SLOT_SPECULAR, 0, 0, 0, 0);
	if (!(s->flags & VS_HASBACKDIFFUSE)) Attribute(SLOT_BACKDIFFUSE, 1, 1, 1, 1);
	if (!(s->flags & VS_HASBACKSPECULAR)) Attribute(SLOT_BACKSPECULAR, 0, 0, 0, 0);
}

extern "C" void WINAPI D3DDevice_SetVertexShaderConstant(INT Register, const void * pConstantData, DWORD ConstantCount) {
	SetConstants((DWORD)(Register + 96), pConstantData, ConstantCount);
}

extern "C" void WINAPI D3DDevice_SetShaderConstantMode(DWORD Mode) {
	s_noReserved = (Mode & CM_NORESERVED) != 0;
	if ((Mode & ~CM_NORESERVED) == 0) {   // 96 constants: fixed function's own at c[60] to c[62]
		SetConstants(60, kFixedFunctionConstants, 3);
	}
}

extern "C" void WINAPI D3DDevice_SetStreamSource(UINT StreamNumber, D3DResource * pVertexBuffer, UINT Stride) {
	if (StreamNumber >= 16) return;
	D3DResource * old = (D3DResource *)s_stream[StreamNumber].vb;   // the device's reference, as SetTexture
	if (pVertexBuffer != old) {
		if (pVertexBuffer != NULL) DeviceAddRef(pVertexBuffer);
		s_stream[StreamNumber].vb = pVertexBuffer;
		if (old != NULL) DeviceRelease(old);
	}
	s_stream[StreamNumber].stride = Stride;
}

extern "C" void WINAPI D3DDevice_SetIndices(D3DIndexBuffer * pIndexBuffer, UINT BaseVertexIndex) {
	if (pIndexBuffer != s_indices) {
		if (pIndexBuffer != NULL) DeviceAddRef(pIndexBuffer);
		if (s_indices != NULL) DeviceRelease(s_indices);
		s_indices = pIndexBuffer;
	}
	D3D__IndexData = pIndexBuffer != NULL ? (WORD *)(size_t)pIndexBuffer->Data : NULL;   // the game reads it
	s_indexBase = BaseVertexIndex;
}

// An attribute's value for the vertices that lack it; inside Begin/End a position (register -1)
// adds a vertex of every input's current value (host/d3d_native.c)
extern "C" void WINAPI D3DDevice_SetVertexData2f(INT Register, FLOAT a, FLOAT b) {
	Attribute(Register, a, b, 0.0f, 1.0f);   // the GPU's reading of two components
	port_native_vertex_data(Register);
}

extern "C" void WINAPI D3DDevice_SetVertexData4f(INT Register, FLOAT a, FLOAT b, FLOAT c, FLOAT d) {
	Attribute(Register, a, b, c, d);
	port_native_vertex_data(Register);
}

// A stage's texture coordinates: a vertex's own set, or generated (then the stage's own input, whose
// value the GPU resets to (0, 0, 0, 1))
extern "C" void WINAPI D3DDevice_SetTextureState_TexCoordIndex(DWORD Stage, DWORD Value) {
	if (Stage >= 4) return;
	D3D__TextureState[Stage][D3DTSS_TEXCOORDINDEX] = Value;
	DWORD from = Value;
	if (Value & 0xFFFF0000) {
		from = Stage;
		Attribute(SLOT_TEXTURE0 + Stage, 0.0f, 0.0f, 0.0f, 1.0f);
	}
	s_mapping[SLOT_TEXTURE0 + Stage] = (BYTE)(SLOT_TEXTURE0 + from);
}

extern "C" void WINAPI D3DDevice_SetScreenSpaceOffset(float x, float y) {
	s_screenOffsetX = x;
	s_screenOffsetY = y;
}

namespace PortD3D {

// At a swap, what a vertex lacking colours reads is reset, as the console's Direct3D leaves it
// (its copy of the frame drew with an XYZRHW shader without colours)
void ShaderSwap() {
	Attribute(SLOT_DIFFUSE, 1, 1, 1, 1);
	Attribute(SLOT_SPECULAR, 0, 0, 0, 0);
	Attribute(SLOT_BACKDIFFUSE, 1, 1, 1, 1);
	Attribute(SLOT_BACKSPECULAR, 0, 0, 0, 0);
}

// A new device: as Direct3D sets it up (an XYZ vertex, 96 constants, each stage its own
// coordinates, no screen offset)
void ShaderReset() {
	memset(s_stream, 0, sizeof s_stream);
	memset(s_const, 0, sizeof s_const);
	for (int a = 0; a < 16; a++) s_const[192 + a][3] = 1.0f;   // as the GPU resets them
	// the constants only: an attribute counts as given once the game or Direct3D sets it (p202
	// passed all 16 on here, so a lit draw without normals got a zero normal and came out dark)
	port_d3d_constants_write(0, s_const, 192 * 4);
	FromFvf(&s_fvf, 0x002);
	s_shader = &s_fvf;
	Attribute(SLOT_DIFFUSE, 1, 1, 1, 1);
	Attribute(SLOT_SPECULAR, 0, 0, 0, 0);
	Attribute(SLOT_BACKDIFFUSE, 1, 1, 1, 1);
	Attribute(SLOT_BACKSPECULAR, 0, 0, 0, 0);
	SetConstants(60, kFixedFunctionConstants, 3);
	for (int i = 0; i < 32; i++) s_mapping[i] = (BYTE)(i & 15);
	s_indexBase = 0;
	s_indices = NULL;
	s_noReserved = FALSE;
	s_screenOffsetX = s_screenOffsetY = 0.0f;
}

} // namespace PortD3D

// What the drawing path reads for a draw's vertices, with Direct3D's own constants worked out for it
extern "C" void __cdecl port_d3d_vertex_view(PortD3DVertexView * v) {
	const Device & d = g_device;
	const Shader * s = s_shader;
	v->ready = d.created;
	v->flags = s->flags;
	v->dimensionality = s->dimensionality;
	for (int i = 0; i < 16; i++) {
		v->slot[i][0] = s->slot[i].stream;
		v->slot[i][1] = s->slot[i].offset;
		v->slot[i][2] = s->slot[i].sizeAndType;
	}
	memcpy(v->mapping, s_mapping, sizeof v->mapping);
	memcpy(v->stream, s_stream, sizeof v->stream);
	v->index_base = s_indexBase;
	v->vsh = s->vsh;
	v->vsh_length = s->packed;
	v->vsh_inputs = s->inputs;

	// the viewport, in the screen's pixels: its offset (fixed function too) and scale (programs)
	float ox = (float)d.viewport.X * d.superSampleX + s_screenOffsetX;
	float oy = (float)d.viewport.Y * d.superSampleY + s_screenOffsetY;
	if (d.multisampling && D3D__RenderState[D3DRS_MULTISAMPLEANTIALIAS]) {
		ox -= 0.5f;
		oy -= 0.5f;
	}
	if (s->flags & (VS_PASSTHROUGH | VS_PROGRAM)) {
		if (!s_noReserved) {
			float sx = 0.5f * (float)d.viewport.Width * d.superSampleX, sy = -0.5f * (float)d.viewport.Height * d.superSampleY;
			const float scale[4] = { sx, sy, d.depthScale * (d.viewport.MaxZ - d.viewport.MinZ), 0.0f };
			const float offset[4] = { sx + ox, -sy + oy, d.depthScale * d.viewport.MinZ, 0.0f };
			SetConstants(58, scale, 1);
			SetConstants(59, offset, 1);
		}
	} else {
		const float offset[4] = { ox, oy, 0.0f, 0.0f };
		SetConstants(59, offset, 1);
	}
	if (s->flags & VS_PASSTHROUGH) {
		// the passthrough program's: the anti-aliasing scale, the depth range, w's scale; the
		// screen offset (and the port's 2D centring, host/screen.cpp)
		float ms = d.multisampling && D3D__RenderState[D3DRS_MULTISAMPLEANTIALIAS] ? 0.5f : 0.0f;
		float w = D3D__RenderState[D3DRS_ZENABLE] == 2 ? d.depthScale / d.wFar : 1.0f;
		float centre = 0.0f;
		if (d.target != NULL && d.target->Size)
			centre = port_screen_2d_x_for((d.target->Size & 0xFFF) + 1, ((d.target->Size >> 12) & 0xFFF) + 1) * d.superSampleX;
		const float c[8] = { d.superSampleX, d.superSampleY, d.depthScale, w,
		                     s_screenOffsetX - ms + centre, s_screenOffsetY - ms, 0.0f, 0.0f };
		SetConstants(0, c, 2);
	}
	v->constants = (const float (*)[4])s_const;
}
