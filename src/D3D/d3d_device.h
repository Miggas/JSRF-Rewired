/* port/src/D3D/d3d_device.h -- the port's own Direct3D 8 (Xbox): the device, as the port keeps it.

   Step 5 of the plan replaces the Xbox's Direct3D library (Jet2's src/XDK/D3D, built as it is) with
   the port's own, in stages. Each stage takes over a group of the game's calls: the port's function
   keeps its own state and, until the library is gone, also hands the call to the library (built
   with its exported names prefixed XDK_, xdk_names.h), which still draws. Each stage is checked at
   every draw against the library before the drawing path uses it.

   Taken over so far:
   - transforms, viewport, material and lights, the render target's bookkeeping (d3d_transform.cpp)
   - the fixed-function vertex state worked out from them (d3d_ff.cpp), drawn since p193
   - the textures per stage, the scissors; what the drawing path reads of the device
     (port_d3d_view, d3d_texture.cpp), drawn since p195
   - resources: textures, surfaces, vertex and index buffers, their headers, levels, locks and
     reference counts, contiguous memory (d3d_resource.cpp), alone since p197
   - vertex shaders, streams, indices, vertex constants and attributes (d3d_shader.cpp), the
     layout drawn since p200
   - pixel shaders, the stage program, the bump environment, the passthrough programs
     (d3d_pixel.cpp), drawn since p201
   - the draws (d3d_draw.cpp) and the vertex constants' feed to the drawing path (p202) */
#ifndef PORT_D3D_DEVICE_H
#define PORT_D3D_DEVICE_H
#include <xtl.h>
#include "xdk_calls.h"

namespace PortD3D {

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
};

void ShaderReset();   // d3d_shader.cpp: a new device's shader state
void PixelReset();    // d3d_pixel.cpp

extern Device g_device;

// The step 5 checks on the port's side: a difference with the library, logged the first time for
// each kind (what) and counted; Checked counts a call compared
void Differ(const char * what, DWORD library, DWORD port);
void Checked(const char * group);

// A surface's or texture's top level: its size from the header (Size for a linear one, the
// powers of two in Format for a swizzled one)
DWORD Width(const D3DPixelContainer * p);
DWORD Height(const D3DPixelContainer * p);

} // namespace PortD3D

#endif
