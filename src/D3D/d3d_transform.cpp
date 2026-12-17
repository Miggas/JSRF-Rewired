/* port/src/D3D/d3d_transform.cpp -- the port's Direct3D (Xbox): transforms, the viewport, the material
   and lights, and the render target's bookkeeping that the transforms depend on (its size, its
   anti-aliasing scale, its depth buffer's range). Until the library is gone, every call is handed on
   to it too (xdk_calls.h). */
#include "d3d_device.h"
#include <string.h>
#include <stdlib.h>
#include <math.h>

namespace PortD3D {

Device g_device;

DWORD Width(const D3DPixelContainer * p) {
	return p->Size ? (p->Size & 0xFFF) + 1 : 1u << ((p->Format >> 20) & 0xF);
}

DWORD Height(const D3DPixelContainer * p) {
	return p->Size ? ((p->Size >> 12) & 0xFFF) + 1 : 1u << ((p->Format >> 24) & 0xF);
}

namespace {

enum { MULTISAMPLEMODE_1X = 0, MULTISAMPLEMODE_4X = 2 };

float DepthScale(const D3DSurface * z) {
	switch ((z->Format >> 8) & 0xFF) {
	case D3DFMT_D16: case D3DFMT_LIN_D16: return 65535.0f;
	case D3DFMT_D24S8: case D3DFMT_LIN_D24S8: return 16777215.0f;
	case D3DFMT_F16: case D3DFMT_LIN_F16: return 511.9375f;
	case D3DFMT_F24S8: case D3DFMT_LIN_F24S8: return 1.0e30f;
	}
	return 16777215.0f;
}

// The viewport, kept inside the render target (for the back buffer: the shown buffer's size)
void KeepViewport(const D3DVIEWPORT8 * v) {
	Device & d = g_device;
	LONG w, h;
	if (d.target == NULL) return;
	if (d.target == d.backBuffer) {
		w = (LONG)d.frontWidth;
		h = (LONG)d.frontHeight;
	} else {
		w = (LONG)Width(d.target);
		h = (LONG)Height(d.target);
	}
	LONG left = (LONG)v->X > 0 ? (LONG)v->X : 0, top = (LONG)v->Y > 0 ? (LONG)v->Y : 0;
	LONG right = (LONG)(v->X + v->Width), bottom = (LONG)(v->Y + v->Height);
	if (right > w) right = w;
	if (bottom > h) bottom = h;
	d.viewport.X = (DWORD)left;
	d.viewport.Y = (DWORD)top;
	d.viewport.Width = (DWORD)(right - left);
	d.viewport.Height = (DWORD)(bottom - top);
	d.viewport.MinZ = v->MinZ;
	d.viewport.MaxZ = v->MaxZ;
	// a new viewport puts the scissors around it
	d.scissorCount = 1;
	d.scissorExclusive = FALSE;
	d.scissor[0].x1 = left;
	d.scissor[0].y1 = top;
	d.scissor[0].x2 = right;
	d.scissor[0].y2 = bottom;
}

// A new render target: its anti-aliasing scale, its depth buffer's range, and a viewport over all of
// it (as Direct3D does)
void KeepTarget(D3DSurface * target, D3DSurface * depth) {
	Device & d = g_device;
	DWORD mode;
	if (target == NULL) target = d.target;
	if (target == d.backBuffer) {
		mode = D3D__RenderState[D3DRS_MULTISAMPLEMODE];
		d.superSampleX = d.antiAliasX;
		d.superSampleY = d.antiAliasY;
	} else {
		mode = D3D__RenderState[D3DRS_MULTISAMPLERENDERTARGETMODE];
		d.superSampleX = d.superSampleY = 1.0f;
	}
	d.multisampling = mode != MULTISAMPLEMODE_1X;
	if (mode != MULTISAMPLEMODE_1X) {   // the GPU's multisampling scales x (and for 4x, y) itself
		d.superSampleX *= 0.5f;
		if (mode == MULTISAMPLEMODE_4X) d.superSampleY *= 0.5f;
	}
	// textures are sampled with a mip level bias for the supersampling (log2 of the smaller scale,
	// in half steps)
	static const float bias[5] = { 0.000f, 0.585f, 1.000f, 1.322f, 1.585f };
	float smaller = d.superSampleX < d.superSampleY ? d.superSampleX : d.superSampleY;
	int i = (int)(2.0f * smaller + 0.5f) - 2;
	d.lodBias = i >= 0 && i < 5 ? bias[i] : 0.0f;
	d.target = target;
	d.depth = depth;
	if (depth != NULL) d.depthScale = DepthScale(depth);
	static const D3DVIEWPORT8 all = { 0, 0, 0x7fffffff, 0x7fffffff, 0.0f, 1.0f };
	KeepViewport(&all);
}

// After the device is made or reset: its buffers, as the game sees them
void KeepBuffers(const D3DPRESENT_PARAMETERS * pp) {
	Device & d = g_device;
	D3DSurface * s = NULL;
	DWORD type = pp->MultiSampleType ? pp->MultiSampleType : 0x11;   // none: 1 x 1
	d.multiSampleType = type;
	d.antiAliasX = (float)((type >> 4) & 0xF);
	d.antiAliasY = (float)(type & 0xF);
	D3DDevice_GetBackBuffer(-1, 0, &s);
	d.frontWidth = Width(s);
	d.frontHeight = Height(s);
	D3DResource_Release(s);
	D3DDevice_GetBackBuffer(0, 0, &d.backBuffer);
	D3DResource_Release(d.backBuffer);   // the device keeps it
	s = NULL;
	if (D3DDevice_GetDepthStencilSurface(&s) == S_OK && s != NULL) D3DResource_Release(s);
	else s = NULL;
	KeepTarget(d.backBuffer, s);
}

} // namespace
} // namespace PortD3D

using namespace PortD3D;

extern "C" HRESULT WINAPI Direct3D_CreateDevice(UINT Adapter, DWORD DeviceType, void * pUnused, DWORD Flags,
                                                D3DPRESENT_PARAMETERS * pp, struct D3DDevice ** ppDevice) {
	HRESULT hr = XDK_Direct3D_CreateDevice(Adapter, DeviceType, pUnused, Flags, pp, ppDevice);
	if (hr != S_OK) return hr;
	Device & d = g_device;
	free(d.lights);
	memset(&d, 0, sizeof d);
	for (int i = 0; i < D3DTS_MAX; i++)
		for (int j = 0; j < 4; j++) d.transform[i].m[j][j] = 1.0f;
	d.wNear = 0.0f;
	d.wFar = 1.0f;
	d.depthScale = 16777215.0f;
	KeepBuffers(pp);
	ShaderReset();
	PixelReset();
	d.created = TRUE;
	return hr;
}

extern "C" HRESULT WINAPI D3DDevice_Reset(D3DPRESENT_PARAMETERS * pp) {
	HRESULT hr = XDK_D3DDevice_Reset(pp);
	if (hr == S_OK) KeepBuffers(pp);
	return hr;
}

extern "C" void WINAPI D3DDevice_SetRenderTarget(D3DSurface * pRenderTarget, D3DSurface * pZBuffer) {
	XDK_D3DDevice_SetRenderTarget(pRenderTarget, pZBuffer);
	KeepTarget(pRenderTarget, pZBuffer);
}

extern "C" void WINAPI D3DDevice_SetRenderState_MultiSampleMode(DWORD Value) {
	XDK_D3DDevice_SetRenderState_MultiSampleMode(Value);   // sets the state
	if (g_device.target == g_device.backBuffer) KeepTarget(g_device.target, g_device.depth);
}

extern "C" void WINAPI D3DDevice_SetRenderState_MultiSampleRenderTargetMode(DWORD Value) {
	XDK_D3DDevice_SetRenderState_MultiSampleRenderTargetMode(Value);
	if (g_device.target != g_device.backBuffer) KeepTarget(g_device.target, g_device.depth);
}

extern "C" void WINAPI D3DDevice_SetViewport(const D3DVIEWPORT8 * pViewport) {
	XDK_D3DDevice_SetViewport(pViewport);
	KeepViewport(pViewport);
}

extern "C" void WINAPI D3DDevice_SetTransform(DWORD State, const D3DMATRIX * m) {
	XDK_D3DDevice_SetTransform(State, m);
	Device & d = g_device;
	if (State >= D3DTS_MAX) return;
	d.transform[State] = *m;
	if (State == D3DTS_PROJECTION) {
		// the w range a perspective projection gives (for w-buffering); none for an orthographic one
		if (m->_33 == m->_34 || m->_33 == 0.0f) {
			d.wNear = 0.0f;
			d.wFar = 1.0f;
		} else {
			d.wNear = m->_44 - m->_43 / m->_33 * m->_34;
			d.wFar = (m->_44 - m->_43) / (m->_33 - m->_34) * m->_34 + m->_44;
		}
	}
}

extern "C" void WINAPI D3DDevice_GetTransform(DWORD State, D3DMATRIX * m) {
	if (State < D3DTS_MAX) *m = g_device.transform[State];
}

extern "C" void WINAPI D3DDevice_SetMaterial(const D3DMATERIAL8 * m) {
	XDK_D3DDevice_SetMaterial(m);
	g_device.material = *m;
}

extern "C" HRESULT WINAPI D3DDevice_SetLight(DWORD Index, const D3DLIGHT8 * l) {
	HRESULT hr = XDK_D3DDevice_SetLight(Index, l);
	if (hr != S_OK) return hr;
	Device & d = g_device;
	if (Index >= d.lightCount) {   // more room, the enabled list moved with it
		DWORD n = (Index + 16) & ~15u;
		Light * more = (Light *)calloc(n, sizeof(Light));
		if (more == NULL) return E_OUTOFMEMORY;
		if (d.lightCount) memcpy(more, d.lights, d.lightCount * sizeof(Light));
		for (Light ** p = &d.enabled; *p != NULL; p = &(*p)->next) *p = more + (*p - d.lights);
		free(d.lights);
		d.lights = more;
		d.lightCount = n;
	}
	Light & L = d.lights[Index];
	L.light = *l;
	L.set = TRUE;
	if (l->Type != D3DLIGHT_POINT) {
		D3DVECTOR v = { -l->Direction.x, -l->Direction.y, -l->Direction.z };
		float len = sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
		float s = len > 0.0f ? 1.0f / len : 0.0f;
		L.toward.x = v.x * s;
		L.toward.y = v.y * s;
		L.toward.z = v.z * s;
	}
	return S_OK;
}

extern "C" HRESULT WINAPI D3DDevice_LightEnable(DWORD Index, BOOL Enable) {
	Device & d = g_device;
	if (Index >= d.lightCount || !d.lights[Index].set) {
		// a light never set is a white one shining along z
		D3DLIGHT8 l;
		memset(&l, 0, sizeof l);
		l.Type = D3DLIGHT_DIRECTIONAL;
		l.Direction.z = 1.0f;
		l.Diffuse.r = l.Diffuse.g = l.Diffuse.b = 1.0f;
		HRESULT hr = D3DDevice_SetLight(Index, &l);
		if (hr != S_OK) return hr;
	}
	HRESULT hr = XDK_D3DDevice_LightEnable(Index, Enable);
	if (hr != S_OK) return hr;
	Light * L = &d.lights[Index];
	for (Light ** p = &d.enabled; *p != NULL; p = &(*p)->next)
		if (*p == L) {
			*p = L->next;
			break;
		}
	if (Enable) {
		L->next = d.enabled;
		d.enabled = L;
	}
	return S_OK;
}
