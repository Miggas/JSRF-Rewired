/* port/src/D3D/d3d_device.cpp -- the port's Direct3D (Xbox): the device. Its creation (the frame buffers
   and depth buffer, the states a new device starts with), the display modes and formats it offers,
   its capabilities, Swap (the frame shown), Clear, CopyRects, the vertical blank (a thread at the
   console's 59.94 Hz: the count, BlockUntilVerticalBlank, the title's callback, the raster status),
   tiles and the gamma ramp, kept as set.

   The frame buffers are as the console's Direct3D lays them out, since the game and the drawing path
   see their sizes and addresses: with anti-aliasing or a copy swap one big back buffer (the
   anti-aliasing scale times the size) plus the shown buffers, else the back and shown buffers in one
   block; tiled pitches. The drawing path shows the back buffer itself at Swap (host/d3d_present.c),
   so there is no copy or flip to make: the shown buffer is only where the window first looks. */
#include "d3d_device.h"
#include "port_d3d.h"
#include <string.h>

extern "C" {
void port_log(const char * fmt, ...);
void * __stdcall GlobalAlloc(UINT flags, SIZE_T bytes);
__declspec(dllimport) void * __stdcall MmAllocateContiguousMemoryEx(SIZE_T bytes, ULONG_PTR lowest, ULONG_PTR highest,
                                                                   ULONG_PTR alignment, ULONG protect);
__declspec(dllimport) void __stdcall MmFreeContiguousMemory(void * p);
// the drawing path (host/d3d_native.c) and the window (render/window.c)
void __cdecl port_native_present(void * dev);
DWORD __cdecl port_native_clear(void * dev, DWORD flags, DWORD color, DWORD zstencil, DWORD rectH, DWORD rectV);
void window_Set(unsigned int fb_va, unsigned int pitch);
void window_Start(void);
}

#define D3DERR_INVALIDDEVICE ((HRESULT)0x8876086B)

using namespace PortD3D;

namespace {

// the presentation's multisample type: the x and y scale (a nibble each), multisampling (0x1000) or
// supersampling (0x2000), a prefilter format of its own (0xF0000)
const DWORD MULTISAMPLE_NONE = 0x11, MS_ACTIVE = 0x3000, MS_MULTISAMPLE = 0x1000, SWAPEFFECT_COPY = 3;
const DWORD TILED_ALIGN = 0x4000, PITCH_ALIGN = 64;
const DWORD TILE_FRAMEBUFFER = 0, TILE_ZBUFFER = 1;

// what the frame buffers are: their headers are the device's own
D3DSurface s_frame[3], s_depthSurface;
void * s_frameBlock, * s_shownBlock, * s_depthBlock;
DWORD s_refs = 1;
D3DTILE s_tile[8];
D3DGAMMARAMP s_gamma;
volatile DWORD s_vblanks, s_swaps;
D3DVBLANKCALLBACK s_vblankCallback;
void * s_vblankEvent;
LARGE_INTEGER s_freq, s_start;
BOOL s_shown;   // the window has been pointed at the shown buffer

DWORD Bits(D3DFORMAT f) {
	switch (f) {
	case D3DFMT_LIN_A8R8G8B8: case D3DFMT_LIN_X8R8G8B8: case D3DFMT_A8R8G8B8: case D3DFMT_X8R8G8B8:
	case D3DFMT_LIN_D24S8: case D3DFMT_D24S8: case D3DFMT_LIN_F24S8: case D3DFMT_F24S8:
		return 32;
	}
	return 16;
}

// a swizzled format's linear twin (the frame buffers are linear)
D3DFORMAT Linear(D3DFORMAT f) {
	switch (f) {
	case D3DFMT_A8R8G8B8: return D3DFMT_LIN_A8R8G8B8;
	case D3DFMT_X8R8G8B8: return D3DFMT_LIN_X8R8G8B8;
	case D3DFMT_R5G6B5: return D3DFMT_LIN_R5G6B5;
	case D3DFMT_X1R5G5B5: return D3DFMT_LIN_X1R5G5B5;
	case D3DFMT_D24S8: return D3DFMT_LIN_D24S8;
	case D3DFMT_D16: return D3DFMT_LIN_D16;
	case D3DFMT_F24S8: return D3DFMT_LIN_F24S8;
	case D3DFMT_F16: return D3DFMT_LIN_F16;
	default: return f;
	}
}

DWORD Pitch(DWORD width, D3DFORMAT f) { return (width * Bits(f) / 8 + PITCH_ALIGN - 1) & ~(PITCH_ALIGN - 1); }

// the pitch rounded up to the GPU's tile pitches
DWORD TilePitch(DWORD width, D3DFORMAT f) {
	static const DWORD tiles[] = { 0x200, 0x300, 0x400, 0x500, 0x600, 0x700, 0x800, 0xA00, 0xC00, 0xE00, 0x1000, 0x1400, 0x1800,
	                               0x1C00, 0x2000, 0x2800, 0x3000, 0x3800, 0x4000, 0x5000, 0x6000, 0x7000, 0x8000, 0xA000, 0xC000, 0xE000 };
	DWORD p = Pitch(width, f);
	for (DWORD i = 0; i < sizeof tiles / sizeof tiles[0]; i++)
		if (p <= tiles[i]) return tiles[i];
	return p;
}

void * Contiguous(DWORD bytes, DWORD alignment) {
	return MmAllocateContiguousMemoryEx(bytes, 0, 0x7FFFFFF, alignment, 0x404);
}

// A frame buffer surface: linear, one level, its memory the device's
void Surface(D3DSurface * s, DWORD width, DWORD height, D3DFORMAT f, DWORD pitch, BYTE * data) {
	s->Common = 1 | 0x50000 | 0x01000000;   // a surface, made by Direct3D, one reference (the device's)
	s->Data = (DWORD)(size_t)data & 0x03FFFFFF;
	s->Lock = 0;
	s->Format = 1 | 2u << 4 | (DWORD)f << 8 | 1u << 16 | 8;   // DMA A, 2 dimensions, the format, a level
	s->Size = (width - 1) | (height - 1) << 12 | (pitch / PITCH_ALIGN - 1) << 24;
	s->Parent = NULL;
}

void FreeBuffers() {
	if (s_frameBlock) MmFreeContiguousMemory(s_frameBlock);
	if (s_shownBlock) MmFreeContiguousMemory(s_shownBlock);
	if (s_depthBlock) MmFreeContiguousMemory(s_depthBlock);
	s_frameBlock = s_shownBlock = s_depthBlock = NULL;
	memset(s_frame, 0, sizeof s_frame);
	memset(&s_depthSurface, 0, sizeof s_depthSurface);
}

// The frame buffers and depth buffer for the presentation asked for
HRESULT MakeBuffers(const D3DPRESENT_PARAMETERS * pp) {
	Device & d = g_device;
	DWORD backs = pp->BackBufferCount ? pp->BackBufferCount : 1;
	if (backs > 2) backs = 2;
	D3DFORMAT shownFormat = Linear(pp->BackBufferFormat), depthFormat = Linear(pp->AutoDepthStencilFormat);
	DWORD type = pp->MultiSampleType ? pp->MultiSampleType : MULTISAMPLE_NONE;
	BOOL copy = (pp->MultiSampleType & MS_ACTIVE) != 0 || pp->SwapEffect == SWAPEFFECT_COPY;
	DWORD sx = (type >> 4) & 0xF, sy = type & 0xF;
	DWORD w = pp->BackBufferWidth, h = pp->BackBufferHeight, bw = w * sx, bh = h * sy;
	// the multisample mode the GPU draws the back buffer with
	DWORD mode = 0;
	if (type & MS_MULTISAMPLE) mode = (type & 0xFF) == 0x21 ? 1 : 2;   // 2x, else 4x
	D3D__RenderState[D3DRS_MULTISAMPLEMODE] = mode;
	d.multiSampleType = type;
	d.copySwap = copy;
	FreeBuffers();

	D3DFORMAT backFormat = shownFormat;
	switch (pp->MultiSampleType & 0xF0000) {   // a prefilter format of its own
	case 0x10000: backFormat = D3DFMT_LIN_X1R5G5B5; break;
	case 0x20000: backFormat = D3DFMT_LIN_R5G6B5; break;
	case 0x30000: backFormat = D3DFMT_LIN_X8R8G8B8; break;
	case 0x40000: backFormat = D3DFMT_LIN_A8R8G8B8; break;
	}
	DWORD pitch = TilePitch(bw, backFormat), frameSize = pitch * bh, frames = copy ? 1 : backs + 1;
	DWORD block = (frameSize * frames + TILED_ALIGN - 1) & ~(TILED_ALIGN - 1);
	BYTE * p = (BYTE *)Contiguous(block, TILED_ALIGN);
	if (p == NULL) return E_OUTOFMEMORY;
	s_frameBlock = p;
	for (DWORD i = 0; i < frames; i++, p += frameSize) Surface(&s_frame[i], bw, bh, backFormat, pitch, p);
	memset(s_tile, 0, sizeof s_tile);
	if (bw != 1920) {
		s_tile[TILE_FRAMEBUFFER].pMemory = s_frameBlock;
		s_tile[TILE_FRAMEBUFFER].Size = block;
		s_tile[TILE_FRAMEBUFFER].Pitch = pitch;
	}
	if (copy) {   // the shown buffers, at the presentation's size
		DWORD sp = Pitch(w, shownFormat), size = sp * h;
		p = (BYTE *)Contiguous(size * backs, TILED_ALIGN);
		if (p == NULL) return E_OUTOFMEMORY;
		s_shownBlock = p;
		for (DWORD i = 1; i <= backs; i++, p += size) Surface(&s_frame[i], w, h, shownFormat, sp, p);
	}
	d.frameCount = backs + 1;
	d.depthBuffer = NULL;
	if (pp->EnableAutoDepthStencil) {
		DWORD dp = TilePitch(bw, depthFormat), size = (dp * bh + TILED_ALIGN - 1) & ~(TILED_ALIGN - 1);
		p = (BYTE *)Contiguous(size, TILED_ALIGN);
		if (p == NULL) return E_OUTOFMEMORY;
		s_depthBlock = p;
		Surface(&s_depthSurface, bw, bh, depthFormat, dp, p);
		d.depthBuffer = &s_depthSurface;
		if (bw != 1920) {
			s_tile[TILE_ZBUFFER].Flags = D3DTILE_FLAGS_ZBUFFER | 0x80000000u | (Bits(depthFormat) == 32 ? 0x04000000u : 0);
			s_tile[TILE_ZBUFFER].pMemory = p;
			s_tile[TILE_ZBUFFER].Size = size;
			s_tile[TILE_ZBUFFER].Pitch = dp;
		}
	}
	for (int i = 0; i < 3; i++) d.frame[i] = s_frame[i].Common ? &s_frame[i] : NULL;
	port_log("d3d: frame buffers %ux%u (%s swap), shown at %ux%u, depth %s\n", bw, bh, copy ? "copy" : "flip", w, h,
	         d.depthBuffer ? "yes" : "no");
	return S_OK;
}

// ---- the vertical blank ----

double Frames() {
	LARGE_INTEGER now;
	QueryPerformanceCounter(&now);
	return (double)(now.QuadPart - s_start.QuadPart) / (double)s_freq.QuadPart * (60000.0 / 1001.0);
}

DWORD WINAPI VBlankThread(void *) {
	SetThreadPriority(GetCurrentThread(), 15);   // time critical
	double next = 1.0;
	for (;;) {
		for (;;) {
			double now = Frames();
			if (now >= next) break;
			double ms = (next - now) * (1001.0 / 60.0);
			if (ms > 2.0) Sleep((DWORD)(ms - 1.5));
			else SwitchToThread();
		}
		next += 1.0;
		s_vblanks++;
		PulseEvent(s_vblankEvent);
		D3DVBLANKCALLBACK cb = s_vblankCallback;
		if (cb != NULL) {
			D3DVBLANKDATA data = { s_vblanks, s_swaps, 0 };
			cb(&data);
		}
	}
	return 0;
}

void StartVBlank() {
	static BOOL started;
	if (started) return;
	started = TRUE;
	s_vblankEvent = CreateEventA(NULL, TRUE, FALSE, NULL);
	QueryPerformanceFrequency(&s_freq);
	QueryPerformanceCounter(&s_start);
	CreateThread(NULL, 0, VBlankThread, NULL, 0, NULL);
	port_log("gpu: vertical blank at 59.94 Hz\n");
}

// round to the nearest, as the GPU's float to integer
LONG Round(float f) { return (LONG)(f >= 0.0f ? f + 0.5f : f - 0.5f); }

} // namespace

namespace PortD3D {

// The device's buffers made again for a presentation (CreateDevice, Reset)
HRESULT DeviceBuffers(const D3DPRESENT_PARAMETERS * pp) {
	HRESULT hr = MakeBuffers(pp);
	if (hr == S_OK) StartVBlank();
	return hr;
}

} // namespace PortD3D

// ---- Direct3D itself ----

extern "C" IDirect3D8 * WINAPI Direct3DCreate8(DWORD Unused) {
	(void)Unused;
	static DWORD object = 1;
	return (IDirect3D8 *)&object;
}

extern "C" void WINAPI Direct3D_SetPushBufferSize(DWORD PushBufferSize, DWORD KickOffSize) {
	(void)PushBufferSize;   // there is no push buffer: the draws go to the drawing path at once
	(void)KickOffSize;
}

// The display modes: 640x480 and 720x480 at 60 Hz, each in the four linear frame buffer formats
extern "C" UINT WINAPI Direct3D_GetAdapterModeCount(UINT Adapter) {
	(void)Adapter;
	return 2 * 4;
}

extern "C" HRESULT WINAPI Direct3D_EnumAdapterModes(UINT Adapter, UINT Mode, D3DDISPLAYMODE * pMode) {
	static const D3DFORMAT formats[4] = { D3DFMT_LIN_X8R8G8B8, D3DFMT_LIN_R5G6B5, D3DFMT_LIN_X1R5G5B5, D3DFMT_LIN_A8R8G8B8 };
	(void)Adapter;
	if (Mode >= 2 * 4) return D3DERR_INVALIDCALL;
	pMode->Width = Mode / 4 ? 720 : 640;
	pMode->Height = 480;
	pMode->RefreshRate = 60;
	pMode->Flags = 0x40;   // progressive
	pMode->Format = formats[Mode % 4];
	return S_OK;
}

extern "C" HRESULT WINAPI Direct3D_CheckDeviceFormat(UINT Adapter, DWORD DeviceType, DWORD AdapterFormat, DWORD Usage,
                                                     DWORD RType, DWORD CheckFormat) {
	(void)RType;
	if (Adapter != 0) return D3DERR_INVALIDCALL;
	if (DeviceType != D3DDEVTYPE_HAL) return D3DERR_INVALIDDEVICE;
	if (!FormatRenderTarget(AdapterFormat)) return D3DERR_NOTAVAILABLE;
	if (Usage & D3DUSAGE_DEPTHSTENCIL) return FormatDepth(CheckFormat) ? S_OK : D3DERR_NOTAVAILABLE;
	if (Usage & D3DUSAGE_RENDERTARGET) return FormatRenderTarget(CheckFormat) ? S_OK : D3DERR_NOTAVAILABLE;
	return FormatBits(CheckFormat) ? S_OK : D3DERR_NOTAVAILABLE;
}

extern "C" HRESULT WINAPI Direct3D_CheckDepthStencilMatch(UINT Adapter, DWORD DeviceType, DWORD AdapterFormat,
                                                         DWORD RenderTargetFormat, DWORD DepthStencilFormat) {
	(void)AdapterFormat;
	if (Adapter != 0) return D3DERR_INVALIDCALL;
	if (DeviceType != D3DDEVTYPE_HAL) return D3DERR_INVALIDDEVICE;
	return FormatRenderTarget(RenderTargetFormat) && FormatDepth(DepthStencilFormat) ? S_OK : D3DERR_NOTAVAILABLE;
}

// What the Xbox's GPU can do, as Direct3D describes it
extern "C" HRESULT WINAPI Direct3D_GetDeviceCaps(UINT Adapter, DWORD DeviceType, D3DCAPS8 * c) {
	if (Adapter != 0) return D3DERR_INVALIDCALL;
	if (DeviceType != D3DDEVTYPE_HAL) return D3DERR_INVALIDDEVICE;
	memset(c, 0, sizeof *c);
	c->DeviceType = D3DDEVTYPE_HAL;
	c->Caps = 0x00020000;                  // the scan line can be read
	c->PresentationIntervals = 0x80000003; // immediate, one, two
	c->DevCaps = 0x007BBEF0;               // hardware transform and lighting, patches ...
	c->PrimitiveMiscCaps = 0x00000CF2;     // depth mask, culling each way, colour write masks ...
	c->RasterCaps = 0x00377101;            // dither, fog table, w-buffer, anisotropy, z-bias ...
	c->ZCmpCaps = c->AlphaCmpCaps = 0xFF;  // every comparison
	c->SrcBlendCaps = c->DestBlendCaps = 0x1FFF;
	c->ShadeCaps = 0x00084208;
	c->TextureCaps = 0x0007EC87;           // alpha, projected, cube, volume, mip maps ...
	c->TextureFilterCaps = c->CubeTextureFilterCaps = 0x1F030700;
	c->TextureAddressCaps = 0x17;
	c->LineCaps = 0x1F;
	c->MaxTextureWidth = c->MaxTextureHeight = 4096;
	c->MaxTextureRepeat = 0x2000;
	c->MaxAnisotropy = 2;
	c->MaxVertexW = 1.0e10f;
	c->GuardBandLeft = c->GuardBandTop = -1.0e8f;
	c->GuardBandRight = c->GuardBandBottom = 1.0e8f;
	c->StencilCaps = 0xFF;
	c->FVFCaps = 0x00080004;               // 4 texture coordinate sets
	c->TextureOpCaps = 0x00FFFFFF;
	c->MaxTextureBlendStages = 8;
	c->MaxSimultaneousTextures = 4;
	c->VertexProcessingCaps = 0xBB;
	c->MaxActiveLights = 8;
	c->MaxVertexBlendMatrices = 4;
	c->MaxPointSize = 64.0f;
	c->MaxPrimitiveCount = c->MaxVertexIndex = 0xFFFF;
	c->MaxStreams = 16;
	c->MaxStreamStride = 0xFF;
	c->VertexShaderVersion = 0xFFFF0101;   // vs 1.1
	c->MaxVertexShaderConst = 96;
	c->PixelShaderVersion = 0xFFFF0101;    // ps 1.1
	c->MaxPixelShaderValue = 1.0f;
	return S_OK;
}

// ---- the device ----

extern "C" ULONG WINAPI D3DDevice_AddRef(void) { return ++s_refs; }
extern "C" ULONG WINAPI D3DDevice_Release(void) { return s_refs > 1 ? --s_refs : 1; }

// -1: the shown buffer; 0 and up: the back buffers
extern "C" void WINAPI D3DDevice_GetBackBuffer(INT BackBuffer, DWORD Type, D3DSurface ** ppBackBuffer) {
	(void)Type;
	D3DSurface * s = BackBuffer < 0 ? g_device.frame[1] : g_device.frame[0];
	if (s == NULL) s = g_device.frame[0];
	if (s != NULL) D3DResource_AddRef(s);
	*ppBackBuffer = s;
}

extern "C" HRESULT WINAPI D3DDevice_GetDepthStencilSurface(D3DSurface ** ppZStencilSurface) {
	D3DSurface * z = g_device.depth;
	*ppZStencilSurface = z;
	if (z == NULL) return D3DERR_NOTFOUND;
	D3DResource_AddRef(z);
	return S_OK;
}

extern "C" void WINAPI D3DDevice_SetTile(DWORD Index, const D3DTILE * pTile) {
	if (Index >= 8) return;
	if (pTile != NULL) s_tile[Index] = *pTile;
	else memset(&s_tile[Index], 0, sizeof s_tile[Index]);
}

extern "C" void WINAPI D3DDevice_GetTile(DWORD Index, D3DTILE * pTile) {
	if (Index < 8) *pTile = s_tile[Index];
	else memset(pTile, 0, sizeof *pTile);
}

extern "C" void WINAPI D3DDevice_SetGammaRamp(DWORD Flags, const D3DGAMMARAMP * pRamp) {
	(void)Flags;
	s_gamma = *pRamp;
}

extern "C" void WINAPI D3DDevice_GetGammaRamp(D3DGAMMARAMP * pRamp) {
	static BOOL set;
	if (!set) {   // straight, as at start
		set = TRUE;
		for (int i = 0; i < 256; i++) s_gamma.red[i] = s_gamma.green[i] = s_gamma.blue[i] = (BYTE)i;
	}
	*pRamp = s_gamma;
}

extern "C" void WINAPI D3DDevice_SetVerticalBlankCallback(D3DVBLANKCALLBACK pCallback) {
	s_vblankCallback = pCallback;
}

extern "C" void WINAPI D3DDevice_BlockUntilVerticalBlank(void) {
	if (s_vblankEvent != NULL) WaitForSingleObject(s_vblankEvent, 100);
	else Sleep(16);
}

// Where the beam is: 525 lines a frame, the last 45 the blank
extern "C" void WINAPI D3DDevice_GetRasterStatus(D3DRASTER_STATUS * pRasterStatus) {
	double f = s_freq.QuadPart ? Frames() : 0.0;
	UINT line = (UINT)((f - (double)(LONGLONG)f) * 525.0);
	pRasterStatus->ScanLine = line;
	pRasterStatus->InVBlank = line >= 480;
}

// The frame shown: the drawing path shows the render target it is called with. The first one
// points the window at the shown buffer, as the console's first flip sets the display mode.
// The count goes up as the console's: with a copy swap at each copy (or its bypass), else at
// each finish.
extern "C" DWORD WINAPI D3DDevice_Swap(DWORD Flags) {
	if (Flags == 0) Flags = D3DSWAP_COPY | D3DSWAP_FINISH;
	if (Flags & D3DSWAP_FINISH) {
		port_native_present(NULL);
		if (!s_shown && g_device.frame[1] != NULL) {
			const D3DSurface * f = g_device.frame[1];
			s_shown = TRUE;
			window_Set(f->Data | 0x80000000u, ((f->Size >> 24) + 1) * PITCH_ALIGN);
			window_Start();
		}
	}
	if (g_device.copySwap ? (Flags & (D3DSWAP_COPY | D3DSWAP_BYPASSCOPY)) != 0 : (Flags & D3DSWAP_FINISH) != 0)
		s_swaps++;
	ShaderSwap();
	return s_swaps;
}

// Rectangles of the render target, depth or stencil buffer set to a value: each kept inside the
// viewport, scaled to the target's drawn size, the colour and depth in the buffers' formats
extern "C" void WINAPI D3DDevice_Clear(DWORD Count, const D3DRECT * pRects, DWORD Flags, D3DCOLOR Color, float Z, DWORD Stencil) {
	const Device & d = g_device;
	DWORD depth = 0;
	if (d.target == NULL) return;
	if (Flags & 0xF0) {
		switch ((d.target->Format >> 8) & 0xFF) {
		case D3DFMT_R5G6B5: case D3DFMT_LIN_R5G6B5:
			Color = (Color & 0x00F80000) >> 8 | (Color & 0x0000FC00) >> 5 | (Color & 0x000000F8) >> 3;
			break;
		case D3DFMT_X1R5G5B5: case D3DFMT_LIN_X1R5G5B5:
			Color = (Color & 0x00F80000) >> 9 | (Color & 0x0000F800) >> 6 | (Color & 0x000000F8) >> 3;
			break;
		}
	}
	if (d.depth == NULL) {
		Flags &= ~3u;
		if (!Flags) return;
	}
	if (Flags & 1) {
		switch ((d.depth->Format >> 8) & 0xFF) {
		case D3DFMT_D16: case D3DFMT_LIN_D16: {
			LONG v = Round(Z * 65535.0f);
			depth = (DWORD)(v > 0xFFFF ? 0xFFFF : v < 0 ? 0 : v);
			break;
		}
		case D3DFMT_D24S8: case D3DFMT_LIN_D24S8: {
			LONG v = Round(Z * 16777215.0f);
			depth = (DWORD)(v > 0xFFFFFF ? 0xFFFFFF : v < 0 ? 0 : v) << 8;
			break;
		}
		case D3DFMT_F16: case D3DFMT_LIN_F16:
			if (Z != 0.0f) {
				double s = (double)Z * 511.9375;
				DWORD hi;
				memcpy(&hi, (BYTE *)&s + 4, 4);
				depth = ((hi >> 8) - 0x3F8000) & 0xFFFF;
			}
			break;
		case D3DFMT_F24S8: case D3DFMT_LIN_F24S8:
			if (Z != 0.0f) {
				double s = (double)Z * 1.0e30;
				DWORD hi;
				memcpy(&hi, (BYTE *)&s + 4, 4);
				depth = ((hi - 0x38000000) << 4) & 0xFFFFFF00;
			}
			break;
		}
	}
	LONG cx1 = (LONG)d.viewport.X, cy1 = (LONG)d.viewport.Y;
	LONG cx2 = cx1 + (LONG)d.viewport.Width, cy2 = cy1 + (LONG)d.viewport.Height;
	D3DRECT all = { cx1, cy1, cx2, cy2 };
	if (Count == 0) {
		pRects = &all;
		Count = 1;
	}
	for (; Count; Count--, pRects++) {
		LONG x1 = pRects->x1 > cx1 ? pRects->x1 : cx1, y1 = pRects->y1 > cy1 ? pRects->y1 : cy1;
		LONG x2 = pRects->x2 < cx2 ? pRects->x2 : cx2, y2 = pRects->y2 < cy2 ? pRects->y2 : cy2;
		if (x1 >= x2 || y1 >= y2) continue;
		x1 = Round((float)x1 * d.superSampleX);
		x2 = Round((float)x2 * d.superSampleX);
		y1 = Round((float)y1 * d.superSampleY);
		y2 = Round((float)y2 * d.superSampleY);
		port_native_clear(NULL, Flags, Color, depth | Stencil, (DWORD)x1 | (DWORD)(x2 - 1) << 16, (DWORD)y1 | (DWORD)(y2 - 1) << 16);
	}
}

// Rectangles of one surface's memory copied to another's (rows of a linear surface; a swizzled
// one whole)
extern "C" void WINAPI D3DDevice_CopyRects(D3DSurface * src, const RECT * rects, UINT count, D3DSurface * dst, const POINT * points) {
	const DWORD f = (src->Format >> 8) & 0xFF, bytes = FormatBits(f) / 8;
	BYTE * from = (BYTE *)(size_t)(src->Data | 0x80000000u), * to = (BYTE *)(size_t)(dst->Data | 0x80000000u);
	if (!src->Size) {   // swizzled or compressed: the level as it is
		DWORD w = Width(src), h = Height(src);
		memcpy(to, from, w * h * FormatBits(f) / 8);
		return;
	}
	DWORD sp = ((src->Size >> 24) + 1) * PITCH_ALIGN, dp = dst->Size ? ((dst->Size >> 24) + 1) * PITCH_ALIGN : sp;
	RECT whole = { 0, 0, (LONG)Width(src), (LONG)Height(src) };
	if (count == 0) count = 1;
	for (UINT i = 0; i < count; i++) {
		const RECT & r = rects ? rects[i] : whole;
		LONG px = points ? points[i].x : r.left, py = points ? points[i].y : r.top;
		for (LONG y = r.top; y < r.bottom; y++)
			memmove(to + (size_t)(py + y - r.top) * dp + (size_t)px * bytes, from + (size_t)y * sp + (size_t)r.left * bytes,
			        (size_t)(r.right - r.left) * bytes);
	}
}

// Frames shown so far (the watchdog in host/crash.cpp)
extern "C" long __cdecl host_swap_count(void) {
	return (long)s_swaps;
}
