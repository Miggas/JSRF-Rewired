/* port/src/D3D/d3d_device.h -- the port's own Direct3D 8 (Xbox): the device, as the port keeps it.

   Step 5 of the plan replaced the Xbox's Direct3D library (the decompilation's src/XDK/D3D and
   XGraphics) with the port's own, in stages, each checked at every draw against the library before
   the drawing path used it (p192-p203). The library is no longer built.

   - transforms, viewport, material and lights, the render target's scales (d3d_transform.cpp)
   - the fixed-function vertex state worked out from them (d3d_ff.cpp)
   - textures per stage, scissors; what the drawing path reads of the device (d3d_texture.cpp)
   - resources: textures, surfaces, buffers, headers, levels, locks, references (d3d_resource.cpp)
   - vertex shaders, streams, indices, vertex constants and attributes (d3d_shader.cpp)
   - pixel shaders, the stage program, the bump environment, the passthrough programs (d3d_pixel.cpp)
   - the draws (d3d_draw.cpp)
   - the render and texture stage states (d3d_state.cpp)
   - the device: creation, frame buffers, modes, caps, Swap, Clear, the vertical blank (d3d_device.cpp) */
#ifndef PORT_D3D_DEVICE_H
#define PORT_D3D_DEVICE_H
#include <xtl.h>
#include <stdint.h>

// The renderer's side of a vertex program (render/vertex_program.c, render/render.c): packed and
// handed over once, when Direct3D creates the shader (step 6.3)
extern "C" {
int  __cdecl vsh_pack_program(const uint32_t (*prog)[4], uint32_t start, uint32_t out[136][4]);
uint32_t __cdecl vsh_program_inputs(const uint32_t (*prog)[4], uint32_t start);
int  __cdecl render_vsh_new(const uint32_t (*prog)[4], int n);
void __cdecl render_vsh_free(int h);
}

namespace PortD3D {

// A program in the GPU's encoding (n instructions, the last marked so) given to the renderer: its
// handle (0 none), its packed length and the inputs it reads (d3d_shader.cpp)
int TranslateProgram(const DWORD (*w)[4], DWORD n, DWORD * packed, DWORD * inputs);

struct Light {
	D3DLIGHT8 light;
	D3DVECTOR toward;      // the direction toward the light, of unit length (not a point light)
	BOOL      set;
	Light *   next;        // the enabled lights, the most recently enabled first
};

struct Device {
	BOOL         created;
	D3DMATRIX    transform[D3DTS_MAX];
	float        wNear, wFar;           // from the projection: the w range, for w-buffering
	D3DMATERIAL8 material;
	Light *      lights;
	DWORD        lightCount;
	Light *      enabled;
	D3DVIEWPORT8 viewport;              // clipped to the render target
	// the render target and depth buffer
	D3DSurface * target;
	D3DSurface * depth;
	D3DSurface * backBuffer;            // what the game renders to (frame buffer 0)
	DWORD        frontWidth, frontHeight;   // the shown buffer, after any anti-aliasing filter
	float        antiAliasX, antiAliasY;    // the back buffer's size over the shown one's
	float        superSampleX, superSampleY;  // the render target's, as drawn
	float        depthScale;            // the depth buffer's largest value
	float        lodBias;               // the mip level bias the render target's scale adds
	DWORD        scissorCount;          // the scissors: a rectangle inside or outside of which pixels
	BOOL         scissorExclusive;      // are drawn
	D3DRECT      scissor[8];
	D3DBaseTexture * texture[4];
	DWORD        multiSampleType;       // the presentation's (none: 0x11)
	BOOL         multisampling;         // the render target is drawn multisampled
	D3DSurface * frame[3];              // the back buffer, then the shown ones (d3d_device.cpp)
	D3DSurface * depthBuffer;           // the automatic depth buffer, if any
	DWORD        frameCount;
	BOOL         copySwap;              // anti-aliased or a copy swap: one big back buffer
};

void ShaderReset();                    // d3d_shader.cpp: a new device's shader state
void ShaderSwap();                     // d3d_shader.cpp: what the swap resets
void PixelReset();                     // d3d_pixel.cpp
void PixelTextureModes(DWORD modes);   // d3d_pixel.cpp: SetRenderState_PSTextureModes
void StateReset(BOOL depthBuffer);     // d3d_state.cpp: a new device's states
HRESULT DeviceBuffers(const D3DPRESENT_PARAMETERS * pp);   // d3d_device.cpp
// the device's own references to a resource set in it (Common bits 19-22, d3d_resource.cpp): a
// resource the game releases while it is still set goes when the device lets go of it
void DeviceAddRef(D3DResource * r);
void DeviceRelease(D3DResource * r);
// the pixel formats (d3d_resource.cpp): bits per pixel, a render target's, a depth buffer's
DWORD FormatBits(DWORD f);
BOOL FormatRenderTarget(DWORD f);
BOOL FormatDepth(DWORD f);

extern Device g_device;

// A surface's or texture's top level: its size from the header (Size for a linear one, the
// powers of two in Format for a swizzled one)
DWORD Width(const D3DPixelContainer * p);
DWORD Height(const D3DPixelContainer * p);

} // namespace PortD3D

#endif
