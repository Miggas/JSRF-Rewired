/* port/src/D3D/d3d_resource.cpp -- the port's Direct3D (Xbox): resources. Textures (2D and volume),
   stand-alone surfaces and a texture's level surfaces, vertex and index buffers: their headers as the
   Xbox's GPU takes them (Common, Data, Format, Size), their memory, the layout of their levels, locks,
   descriptions and reference counts; the headers the game fills in itself (XGSet*Header) and
   Register for resources in the game's own files.

   The header words:
   - Common: the reference count (low 16 bits), the type (bits 16-18), the device's own references
     while a resource is set in it (bits 19-22), made by Direct3D (bit 24), a surface owning its
     memory (bit 31)
   - Data: the GPU address of the pixels or vertices (an index buffer's: the CPU's); the CPU sees GPU
     memory at 0x80000000 and up
   - Format: DMA channel (bits 0-1), cube map (2), border from the colour (3), dimensions (4-7), the
     pixel format (8-15), mip levels (16-19), log2 width, height, depth (20-23, 24-27, 28-31) for a
     swizzled or compressed texture
   - Size: a linear one's width - 1 (bits 0-11), height - 1 (12-23), pitch / 64 - 1 (24-31)

   While the library is still built, every result is compared with the library's for the same call
   (d3d_check.cpp) and the library's is used if they differ. */
#include "d3d_device.h"
#include <string.h>

extern "C" {
void * __stdcall GlobalAlloc(UINT flags, SIZE_T bytes);
void * __stdcall LocalFree(void * p);
__declspec(dllimport) void * __stdcall MmAllocateContiguousMemoryEx(SIZE_T bytes, ULONG_PTR lowest, ULONG_PTR highest,
                                                                   ULONG_PTR alignment, ULONG protect);
__declspec(dllimport) void __stdcall MmFreeContiguousMemory(void * p);
}

using namespace PortD3D;

namespace {

const DWORD REFCOUNT_MASK = 0xFFFF, TYPE_MASK = 0x70000, INTREF_MASK = 0x780000, D3DCREATED = 0x01000000,
            OWNSMEMORY = 0x80000000;
const DWORD TYPE_VERTEXBUFFER = 0x00000, TYPE_INDEXBUFFER = 0x10000, TYPE_PUSHBUFFER = 0x20000,
            TYPE_PALETTE = 0x30000, TYPE_TEXTURE = 0x40000, TYPE_SURFACE = 0x50000, TYPE_FIXUP = 0x60000;
const DWORD FORMAT_CUBEMAP = 4, FORMAT_BORDER_COLOR = 8, FORMAT_DMA_A = 1, FORMAT_DMA_B = 2;
const DWORD LOCK_NOOVERWRITE = 0x20, LOCK_TILED = 0x40;
const DWORD MULTISAMPLE_NONE = 0x11;
const DWORD PITCH_ALIGN = 64, CUBEFACE_ALIGN = 128;
const ULONG MEMORY_PROTECT = 0x404;   // read/write, write-combined
const ULONG_PTR MEMORY_HIGHEST = 0x7FFFFFF;

// The pixel formats: bits per pixel and kind
enum { SWZ = 1, LIN = 2, RT = 4, DEPTH = 8 };
struct FormatInfo { BYTE bits, kind; };
const FormatInfo kFormats[0x42] = {
	{ 8, SWZ }, { 8, SWZ }, { 16, SWZ }, { 16, SWZ | RT }, { 16, SWZ }, { 16, SWZ | RT }, { 32, SWZ | RT },   // 00-06
	{ 32, SWZ | RT }, { 0, 0 }, { 0, 0 }, { 0, 0 }, { 8, SWZ }, { 4, 0 }, { 0, 0 }, { 8, 0 }, { 8, 0 },    // 07-0F
	{ 16, LIN }, { 16, LIN | RT }, { 32, LIN | RT }, { 8, LIN | RT }, { 0, 0 }, { 0, 0 }, { 16, LIN },      // 10-16
	{ 16, LIN | RT }, { 0, 0 }, { 8, SWZ }, { 16, SWZ }, { 8, LIN }, { 16, LIN | RT }, { 16, LIN },        // 17-1D
	{ 32, LIN | RT }, { 8, LIN }, { 16, LIN }, { 0, 0 }, { 0, 0 }, { 0, 0 }, { 16, 0 }, { 16, 0 },        // 1E-25
	{ 0, 0 }, { 16, SWZ }, { 16, SWZ }, { 16, SWZ }, { 32, SWZ | DEPTH }, { 32, SWZ | DEPTH },             // 26-2B
	{ 16, SWZ | DEPTH }, { 16, SWZ | DEPTH }, { 32, LIN | DEPTH }, { 32, LIN | DEPTH }, { 16, LIN | DEPTH }, // 2C-30
	{ 16, LIN | DEPTH }, { 16, SWZ }, { 32, SWZ }, { 0, 0 }, { 16, LIN }, { 0, 0 }, { 16, LIN },          // 31-37
	{ 16, SWZ }, { 16, SWZ }, { 32, SWZ }, { 32, SWZ }, { 32, SWZ }, { 16, LIN }, { 16, LIN }, { 32, LIN }, // 38-3F
	{ 32, LIN }, { 32, LIN },                                                                               // 40-41
};

DWORD Bits(DWORD f) { return f < 0x42 ? kFormats[f].bits : 0; }
DWORD Kind(DWORD f) { return f < 0x42 ? kFormats[f].kind : 0; }
BOOL Compressed(DWORD f) { return f == D3DFMT_DXT1 || f == 0x0E || f == 0x0F; }
BOOL Swizzled(DWORD f) { return (Kind(f) & SWZ) || Compressed(f); }
DWORD LogMin(DWORD f) { return Compressed(f) ? 2 : 0; }   // a compressed level is at least 4 x 4

DWORD Log2(DWORD v) {   // of a power of two
	DWORD n = 0;
	while (v > 1 && !(v & 1)) { v >>= 1; n++; }
	return n;
}

DWORD Max(DWORD a, DWORD b) { return a > b ? a : b; }

DWORD FormatOf(const D3DPixelContainer * p) { return (p->Format >> 8) & 0xFF; }

// The Format and Size words for a texture or surface, and the bytes its memory takes
DWORD Encode(DWORD width, DWORD height, DWORD depth, DWORD levels, DWORD f, DWORD pitch, BOOL dmaB, BOOL cube,
             BOOL volume, DWORD * format, DWORD * size) {
	DWORD bytes = 0, lw = 0, lh = 0, ld = 0, sw = 0, sh = 0, bits = Bits(f);
	if (Swizzled(f)) {
		lw = Log2(width);
		lh = Log2(height);
		ld = Log2(depth);
		if (levels == 0) levels = Max(lw, Max(lh, ld)) + 1;
		DWORD w = lw, h = lh, d = ld, m = LogMin(f);
		for (DWORD i = levels; i; i--) {
			bytes += (1u << (Max(w, m) + Max(h, m) + d)) * bits / 8;
			if (w) w--;
			if (h) h--;
			if (d) d--;
		}
		if (cube) bytes = ((bytes + CUBEFACE_ALIGN - 1) & ~(CUBEFACE_ALIGN - 1)) * 6;
	} else {
		if (levels == 0) levels = 1;
		if (pitch == 0) pitch = (width * bits / 8 + PITCH_ALIGN - 1) & ~(PITCH_ALIGN - 1);
		sw = width;
		sh = height;
		bytes = pitch * height;
	}
	*format = (cube ? FORMAT_CUBEMAP : 0) | (volume ? 3u : 2u) << 4 | f << 8 | levels << 16 | lw << 20 | lh << 24 | ld << 28
	        | (dmaB ? FORMAT_DMA_B : FORMAT_DMA_A) | FORMAT_BORDER_COLOR;
	*size = sw ? (sw - 1) | (sh - 1) << 12 | (pitch / PITCH_ALIGN - 1) << 24 : 0;
	return bytes;
}

BYTE * CpuAddress(const D3DResource * r) { return (BYTE *)(size_t)(r->Data | 0x80000000); }
DWORD GpuAddress(const void * p) { return (DWORD)(size_t)p & 0x03FFFFFF; }

// A level of a texture or surface (the first face): where it starts, its pitches, its own Format word
void FindLevel(const D3DPixelContainer * p, DWORD level, BYTE ** data, DWORD * rowPitch, DWORD * slicePitch, DWORD * format) {
	BYTE * at = CpuAddress(p);
	if (p->Size) {   // linear: one level
		DWORD pitch = ((p->Size >> 24) + 1) * PITCH_ALIGN;
		*rowPitch = pitch;
		*slicePitch = pitch * (((p->Size >> 12) & 0xFFF) + 1);
		*format = p->Format;
		*data = at;
		return;
	}
	DWORD f = FormatOf(p), bits = Bits(f), m = LogMin(f);
	DWORD lw = (p->Format >> 20) & 0xF, lh = (p->Format >> 24) & 0xF, ld = (p->Format >> 28) & 0xF;
	for (DWORD i = level; i; i--) {
		at += (1u << (Max(lw, m) + Max(lh, m) + ld)) * bits / 8;
		if (lw) lw--;
		if (lh) lh--;
		if (ld) ld--;
	}
	*format = (p->Format & 0x000FFFFF) | lw << 20 | lh << 24 | ld << 28;
	DWORD w = 1u << Max(lw, m), h = 1u << Max(lh, m);
	// a compressed format's rows are of 4 x 4 blocks: 4 pixel rows' worth
	*rowPitch = f == D3DFMT_DXT1 ? w * 2 : (f == 0x0E || f == 0x0F) ? w * 4 : w * bits / 8;
	*slicePitch = w * h * bits / 8;
	*data = at;
}

// A level's size, as a description gives it
void LevelSize(const D3DPixelContainer * p, DWORD level, DWORD * width, DWORD * height, DWORD * slice) {
	if (p->Size) {
		*width = (p->Size & 0xFFF) + 1;
		*height = ((p->Size >> 12) & 0xFFF) + 1;
		*slice = ((p->Size >> 24) + 1) * PITCH_ALIGN * *height;
		return;
	}
	DWORD f = FormatOf(p), m = LogMin(f);
	long lw = (long)((p->Format >> 20) & 0xF) - (long)level, lh = (long)((p->Format >> 24) & 0xF) - (long)level;
	*width = 1u << (lw > 0 ? lw : 0);
	*height = 1u << (lh > 0 ? lh : 0);
	*slice = (1u << Max(lw > 0 ? (DWORD)lw : 0, m)) * (1u << Max(lh > 0 ? (DWORD)lh : 0, m)) * Bits(f) / 8;
}

void Describe(const D3DPixelContainer * p, DWORD level, D3DSURFACE_DESC * d) {
	DWORD f = FormatOf(p), w, h, slice;
	d->Format = (D3DFORMAT)f;
	d->Type = D3DResource_GetType((D3DResource *)p);
	d->Usage = 0;
	if (level == 0) {
		if (Kind(f) & RT) d->Usage = D3DUSAGE_RENDERTARGET;
		else if (Kind(f) & DEPTH) d->Usage = D3DUSAGE_DEPTHSTENCIL;
	}
	const D3DSurface * back = g_device.backBuffer;
	d->MultiSampleType = (D3DMULTISAMPLE_TYPE)(back != NULL && p->Data == back->Data ? g_device.multiSampleType : MULTISAMPLE_NONE);
	LevelSize(p, level, &w, &h, &slice);
	d->Width = w;
	d->Height = h;
	d->Size = slice;
}

void * Contiguous(DWORD bytes, DWORD alignment) {
	return MmAllocateContiguousMemoryEx(bytes, 0, MEMORY_HIGHEST, alignment, MEMORY_PROTECT);
}

void Destroy(D3DResource * r) {
	DWORD type = r->Common & TYPE_MASK;
	if (type == TYPE_SURFACE) {
		if (r->Common & OWNSMEMORY) MmFreeContiguousMemory(CpuAddress(r));
	} else if (type == TYPE_PUSHBUFFER) {
		if (!(r->Common & 0x80000000)) MmFreeContiguousMemory((void *)(size_t)r->Data);
	} else if (type != TYPE_INDEXBUFFER && type != TYPE_FIXUP) {
		MmFreeContiguousMemory(CpuAddress(r));   // the index buffer's data is in its header's block
	}
	LocalFree(r);
}

// The checks against the library (d3d_check.cpp)
BOOL Same(const char * what, DWORD library, DWORD port) {
	if (library == port) return TRUE;
	Differ(what, library, port);
	return FALSE;
}

BOOL SameHeader(const char * kind, const D3DPixelContainer * lib, DWORD common, DWORD format, DWORD size) {
	BOOL ok = TRUE;
	ok &= Same(kind[0] == 't' ? "texture Common" : kind[0] == 's' ? "surface Common" : "volume Common", lib->Common, common);
	ok &= Same(kind[0] == 't' ? "texture Format" : kind[0] == 's' ? "surface Format" : "volume Format", lib->Format, format);
	ok &= Same(kind[0] == 't' ? "texture Size" : kind[0] == 's' ? "surface Size" : "volume Size", lib->Size, size);
	return ok;
}

HRESULT MakeTexture(DWORD width, DWORD height, DWORD depth, DWORD levels, DWORD usage, D3DFORMAT f, BOOL volume,
                    D3DBaseTexture ** out) {
	*out = NULL;
	DWORD format, size, bytes = Encode(width, height, depth, levels, f, 0, FALSE, FALSE, volume, &format, &size);
	if (usage & 0x10000) format &= ~FORMAT_BORDER_COLOR;   // the border from the texture
	const DWORD common = 1 | TYPE_TEXTURE | D3DCREATED;
	// the library's, compared and let go of first (memory is short): used instead if it differs
	D3DBaseTexture * lib = NULL;
	HRESULT hr = volume ? XDK_D3DDevice_CreateVolumeTexture(width, height, depth, levels, usage, f, D3DPOOL_DEFAULT, (D3DVolumeTexture **)&lib)
	                    : XDK_D3DDevice_CreateTexture(width, height, levels, usage, f, D3DPOOL_DEFAULT, (D3DTexture **)&lib);
	BOOL same = hr == S_OK && SameHeader(volume ? "volume" : "texture", lib, common, format, size);
	Checked("resources");
	if (!same) {
		*out = lib;
		return hr;
	}
	XDK_D3DResource_Release(lib);
	D3DBaseTexture * t = (D3DBaseTexture *)GlobalAlloc(0x40, sizeof(D3DBaseTexture));
	if (t == NULL) return E_OUTOFMEMORY;
	void * data = Contiguous(bytes, 128);
	if (data == NULL) {
		LocalFree(t);
		return E_OUTOFMEMORY;
	}
	t->Common = common;
	t->Data = GpuAddress(data);
	t->Format = format;
	t->Size = size;
	t->Lock = 0;
	*out = t;
	return S_OK;
}

} // namespace

// ---- memory ----

extern "C" void * WINAPI D3D_AllocContiguousMemory(SIZE_T Size, DWORD Alignment) {
	return Contiguous((DWORD)Size, Alignment);
}

extern "C" void WINAPI D3D_FreeContiguousMemory(void * p) {
	MmFreeContiguousMemory(p);
}

// ---- creation ----

extern "C" HRESULT WINAPI D3DDevice_CreateTexture(UINT Width, UINT Height, UINT Levels, DWORD Usage, D3DFORMAT Format,
                                                  D3DPOOL Pool, D3DTexture ** ppTexture) {
	(void)Pool;
	return MakeTexture(Width, Height, 1, Levels, Usage, Format, FALSE, (D3DBaseTexture **)ppTexture);
}

extern "C" HRESULT WINAPI D3DDevice_CreateVolumeTexture(UINT Width, UINT Height, UINT Depth, UINT Levels, DWORD Usage,
                                                        D3DFORMAT Format, D3DPOOL Pool, D3DVolumeTexture ** ppVolumeTexture) {
	(void)Pool;
	return MakeTexture(Width, Height, Depth, Levels, Usage, Format, TRUE, (D3DBaseTexture **)ppVolumeTexture);
}

extern "C" HRESULT WINAPI D3DDevice_CreateImageSurface(UINT Width, UINT Height, D3DFORMAT f, D3DSurface ** ppSurface) {
	*ppSurface = NULL;
	DWORD format, size, bytes = Encode(Width, Height, 1, 1, f, 0, FALSE, FALSE, FALSE, &format, &size);
	const DWORD common = 1 | OWNSMEMORY | TYPE_SURFACE | D3DCREATED;
	D3DSurface * lib = NULL;
	HRESULT hr = XDK_D3DDevice_CreateImageSurface(Width, Height, f, &lib);
	BOOL same = hr == S_OK && SameHeader("surface", lib, common, format, size) && Same("surface Parent", (DWORD)(size_t)lib->Parent, 0);
	Checked("resources");
	if (!same) {
		*ppSurface = lib;
		return hr;
	}
	XDK_D3DResource_Release(lib);
	D3DSurface * s = (D3DSurface *)GlobalAlloc(0x40, sizeof(D3DSurface));
	if (s == NULL) return E_OUTOFMEMORY;
	void * data = Contiguous(bytes, 64);
	if (data == NULL) {
		LocalFree(s);
		return E_OUTOFMEMORY;
	}
	s->Common = common;
	s->Data = GpuAddress(data);
	s->Format = format;
	s->Size = size;
	s->Parent = NULL;
	s->Lock = 0;
	*ppSurface = s;
	return S_OK;
}

extern "C" HRESULT WINAPI D3DDevice_CreateVertexBuffer(UINT Length, DWORD Usage, DWORD FVF, DWORD Pool, D3DVertexBuffer ** ppVertexBuffer) {
	(void)Usage; (void)FVF; (void)Pool;
	D3DVertexBuffer * b = (D3DVertexBuffer *)GlobalAlloc(0x40, sizeof(D3DVertexBuffer));
	if (b == NULL) return E_OUTOFMEMORY;
	void * data = Contiguous(Length, 0);
	if (data == NULL) {
		LocalFree(b);
		return E_OUTOFMEMORY;
	}
	b->Common = 1 | TYPE_VERTEXBUFFER;
	b->Data = GpuAddress(data);
	b->Lock = 0;
	*ppVertexBuffer = b;
	return S_OK;
}

extern "C" HRESULT WINAPI D3DDevice_CreateIndexBuffer(UINT Length, DWORD Usage, DWORD Format, DWORD Pool, D3DIndexBuffer ** ppIndexBuffer) {
	(void)Usage; (void)Format; (void)Pool;
	// the indices follow the header in one block; Data is the CPU's address of them
	D3DIndexBuffer * b = (D3DIndexBuffer *)GlobalAlloc(0, sizeof(D3DIndexBuffer) + Length);
	if (b == NULL) return E_OUTOFMEMORY;
	memset(b, 0, sizeof(D3DResource));
	b->Common = 1 | TYPE_INDEXBUFFER;
	b->Data = (DWORD)(size_t)(b + 1);
	*ppIndexBuffer = b;
	return S_OK;
}

// A texture's level as a surface of its own, holding a reference to the texture
extern "C" HRESULT WINAPI D3DTexture_GetSurfaceLevel(D3DTexture * t, UINT Level, D3DSurface ** ppSurface) {
	BYTE * data;
	DWORD rowPitch, slicePitch, format;
	*ppSurface = NULL;
	FindLevel(t, Level, &data, &rowPitch, &slicePitch, &format);
	const DWORD common = 1 | TYPE_SURFACE | D3DCREATED;
	D3DSurface * lib = NULL;
	HRESULT hr = XDK_D3DTexture_GetSurfaceLevel(t, Level, &lib);
	BOOL same = hr == S_OK && SameHeader("surface", lib, common, format, t->Size) && Same("surface Data", lib->Data, GpuAddress(data))
	         && Same("surface Parent", (DWORD)(size_t)lib->Parent, (DWORD)(size_t)t);
	Checked("resources");
	if (!same) {
		*ppSurface = lib;
		return hr;
	}
	XDK_D3DResource_Release(lib);   // and its reference to the texture
	D3DSurface * s = (D3DSurface *)GlobalAlloc(0x40, sizeof(D3DSurface));
	if (s == NULL) return E_OUTOFMEMORY;
	s->Common = common;
	s->Data = GpuAddress(data);
	s->Format = format;
	s->Size = t->Size;
	s->Parent = t;
	s->Lock = 0;
	D3DResource_AddRef(t);
	*ppSurface = s;
	return S_OK;
}

// ---- headers the game fills in itself ----

extern "C" VOID WINAPI XGSetSurfaceHeader(UINT Width, UINT Height, D3DFORMAT f, D3DSurface * s, UINT Data, UINT Pitch) {
	DWORD format, size;
	Encode(Width, Height, 1, 1, f, Pitch, TRUE, FALSE, FALSE, &format, &size);
	D3DSurface lib;
	memset(&lib, 0, sizeof lib);
	XDK_XGSetSurfaceHeader(Width, Height, f, &lib, Data, Pitch);
	BOOL same = SameHeader("surface", &lib, 1 | TYPE_SURFACE, format, size);
	Checked("resources");
	if (!same) {
		*s = lib;
		return;
	}
	s->Common = 1 | TYPE_SURFACE;
	s->Lock = 0;
	s->Data = Data;
	s->Format = format;
	s->Size = size;
	s->Parent = NULL;
}

extern "C" VOID WINAPI XGSetVertexBufferHeader(UINT Length, DWORD Usage, DWORD FVF, D3DPOOL Pool, D3DVertexBuffer * b, UINT Data) {
	(void)Length; (void)Usage; (void)FVF; (void)Pool;
	b->Common = 1 | TYPE_VERTEXBUFFER;
	b->Data = Data;
	b->Lock = 0;
}

extern "C" VOID WINAPI XGSetIndexBufferHeader(UINT Length, DWORD Usage, D3DFORMAT Format, D3DPOOL Pool, D3DIndexBuffer * b, UINT Data) {
	(void)Length; (void)Usage; (void)Format; (void)Pool;
	b->Common = 1 | TYPE_INDEXBUFFER;
	b->Data = Data;
	b->Lock = 0;
}

// A resource in a file of the game's: its Data an offset from where the file was put
extern "C" VOID WINAPI D3DResource_Register(D3DResource * r, void * base) {
	BYTE * memory = (BYTE *)base + r->Data;
	r->Data = (r->Common & TYPE_MASK) == TYPE_PUSHBUFFER ? (DWORD)(size_t)memory : GpuAddress(memory);
}

// ---- references ----

extern "C" D3DRESOURCETYPE WINAPI D3DResource_GetType(D3DResource * r) {
	switch (r->Common & TYPE_MASK) {
	case TYPE_VERTEXBUFFER: return D3DRTYPE_VERTEXBUFFER;
	case TYPE_INDEXBUFFER: return D3DRTYPE_INDEXBUFFER;
	case TYPE_PUSHBUFFER: return D3DRTYPE_PUSHBUFFER;
	case TYPE_FIXUP: return D3DRTYPE_FIXUP;
	case TYPE_PALETTE: return D3DRTYPE_PALETTE;
	case TYPE_TEXTURE: {
		DWORD f = ((D3DPixelContainer *)r)->Format;
		if (f & FORMAT_CUBEMAP) return D3DRTYPE_CUBETEXTURE;
		return (f & 0xF0) > (2u << 4) ? D3DRTYPE_VOLUMETEXTURE : D3DRTYPE_TEXTURE;
	}
	case TYPE_SURFACE:
		return (((D3DPixelContainer *)r)->Format & 0xF0) > (2u << 4) ? D3DRTYPE_VOLUME : D3DRTYPE_SURFACE;
	}
	return (D3DRESOURCETYPE)0;
}

// A texture's level surface keeps the texture while anything holds the surface
extern "C" ULONG WINAPI D3DResource_AddRef(D3DResource * r) {
	if ((r->Common & REFCOUNT_MASK) == 0 && (r->Common & TYPE_MASK) == TYPE_SURFACE) {
		D3DBaseTexture * parent = ((D3DSurface *)r)->Parent;
		if (parent != NULL) D3DResource_AddRef(parent);
	}
	return ++r->Common & REFCOUNT_MASK;
}

// Gone with the last reference, unless the device still has it set (then when the device lets go)
extern "C" ULONG WINAPI D3DResource_Release(D3DResource * r) {
	if ((r->Common & REFCOUNT_MASK) == 1) {
		if ((r->Common & TYPE_MASK) == TYPE_SURFACE) {
			D3DBaseTexture * parent = ((D3DSurface *)r)->Parent;
			if (parent != NULL) D3DResource_Release(parent);
		}
		if ((r->Common & INTREF_MASK) == 0) {
			Destroy(r);
			return 0;
		}
	}
	return --r->Common & REFCOUNT_MASK;
}

// ---- descriptions and locks ----

extern "C" void WINAPI D3DSurface_GetDesc(D3DSurface * s, D3DSURFACE_DESC * d) {
	D3DSURFACE_DESC lib;
	Describe(s, 0, d);
	XDK_D3DSurface_GetDesc(s, &lib);
	if (memcmp(&lib, d, sizeof lib)) {
		Same("surface description width", lib.Width, d->Width);
		Same("surface description height", lib.Height, d->Height);
		Same("surface description size", lib.Size, d->Size);
		Same("surface description usage", lib.Usage, d->Usage);
		Same("surface description multisampling", (DWORD)lib.MultiSampleType, (DWORD)d->MultiSampleType);
		Same("surface description", (DWORD)lib.Format | (DWORD)lib.Type << 16, (DWORD)d->Format | (DWORD)d->Type << 16);
		*d = lib;
	}
	Checked("resources");
}

extern "C" void WINAPI D3DTexture_GetLevelDesc(D3DTexture * t, UINT Level, D3DSURFACE_DESC * d) {
	D3DSURFACE_DESC lib;
	Describe(t, Level, d);
	XDK_D3DTexture_GetLevelDesc(t, Level, &lib);
	if (memcmp(&lib, d, sizeof lib)) {
		Same("level description width", lib.Width, d->Width);
		Same("level description height", lib.Height, d->Height);
		Same("level description size", lib.Size, d->Size);
		Same("level description usage", lib.Usage, d->Usage);
		Same("level description", (DWORD)lib.Format | (DWORD)lib.Type << 16, (DWORD)d->Format | (DWORD)d->Type << 16);
		*d = lib;
	}
	Checked("resources");
}

static void LockLevel(D3DPixelContainer * p, UINT level, D3DLOCKED_RECT * out, const RECT * rect, DWORD flags) {
	BYTE * data;
	DWORD rowPitch, slicePitch, format;
	FindLevel(p, level, &data, &rowPitch, &slicePitch, &format);
	if (flags & LOCK_TILED) data = (BYTE *)(((size_t)data & ~0xF0000000u) | 0xF0000000u);
	if (rect != NULL) data += rect->top * rowPitch + rect->left * Bits(FormatOf(p)) / 8;
	out->Pitch = (INT)rowPitch;
	out->pBits = data;
}

extern "C" void WINAPI D3DTexture_LockRect(D3DTexture * t, UINT Level, D3DLOCKED_RECT * out, const RECT * rect, DWORD flags) {
	D3DLOCKED_RECT lib;
	LockLevel(t, Level, out, rect, flags);
	XDK_D3DTexture_LockRect(t, Level, &lib, rect, flags);
	if (!Same("texture lock address", (DWORD)(size_t)lib.pBits, (DWORD)(size_t)out->pBits) | !Same("texture lock pitch", (DWORD)lib.Pitch, (DWORD)out->Pitch))
		*out = lib;
	Checked("resources");
}

extern "C" void WINAPI D3DSurface_LockRect(D3DSurface * s, D3DLOCKED_RECT * out, const RECT * rect, DWORD flags) {
	D3DLOCKED_RECT lib;
	LockLevel(s, 0, out, rect, flags);
	XDK_D3DSurface_LockRect(s, &lib, rect, flags);
	if (!Same("surface lock address", (DWORD)(size_t)lib.pBits, (DWORD)(size_t)out->pBits) | !Same("surface lock pitch", (DWORD)lib.Pitch, (DWORD)out->Pitch))
		*out = lib;
	Checked("resources");
}

extern "C" void WINAPI D3DVolumeTexture_LockBox(D3DVolumeTexture * t, UINT Level, D3DLOCKED_BOX * out, const D3DBOX * box, DWORD flags) {
	BYTE * data;
	DWORD rowPitch, slicePitch, format;
	FindLevel(t, Level, &data, &rowPitch, &slicePitch, &format);
	if (flags & LOCK_TILED) data = (BYTE *)(((size_t)data & ~0xF0000000u) | 0xF0000000u);
	if (box != NULL) data += box->Front * slicePitch + box->Top * rowPitch + box->Left * Bits(FormatOf(t)) / 8;
	out->RowPitch = (INT)rowPitch;
	out->SlicePitch = (INT)slicePitch;
	out->pBits = data;
	D3DLOCKED_BOX lib;
	XDK_D3DVolumeTexture_LockBox(t, Level, &lib, box, flags);
	if (!Same("volume lock address", (DWORD)(size_t)lib.pBits, (DWORD)(size_t)out->pBits) | !Same("volume lock pitches",
	        (DWORD)lib.RowPitch << 16 ^ (DWORD)lib.SlicePitch, (DWORD)out->RowPitch << 16 ^ (DWORD)out->SlicePitch))
		*out = lib;
	Checked("resources");
}

extern "C" void WINAPI D3DVertexBuffer_Lock(D3DVertexBuffer * b, UINT Offset, UINT SizeToLock, BYTE ** ppbData, DWORD Flags) {
	(void)SizeToLock; (void)Flags;   // nothing to wait for: the drawing takes the vertices at the draw
	*ppbData = CpuAddress(b) + Offset;
}
