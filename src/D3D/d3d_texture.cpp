/* port/src/D3D/d3d_texture.cpp -- the port's Direct3D (Xbox): the textures set per stage, and what the
   drawing path reads of the device at a draw (port_d3d_view, include/port_d3d.h). Until the library
   is gone, SetTexture is handed on to it too. */
#include "d3d_device.h"
#include "port_d3d.h"
#include <string.h>

using namespace PortD3D;

extern "C" void WINAPI D3DDevice_SetTexture(DWORD Stage, D3DBaseTexture * pTexture) {
	XDK_D3DDevice_SetTexture(Stage, pTexture);   // keeps its own reference
	if (Stage < 4) g_device.texture[Stage] = pTexture;
}

extern "C" void WINAPI D3DDevice_GetTexture2(DWORD Stage, D3DBaseTexture ** ppTexture) {
	D3DBaseTexture * t = Stage < 4 ? g_device.texture[Stage] : NULL;
	if (t != NULL) D3DResource_AddRef(t);
	*ppTexture = t;
}

extern "C" void __cdecl port_d3d_view(PortD3DView * v) {
	const Device & d = g_device;
	memset(v, 0, sizeof *v);
	v->ready = d.created;
	for (int i = 0; i < 4; i++) v->texture[i] = d.texture[i];
	v->target = d.target;
	v->depth = d.depth;
	v->back = d.backBuffer;
	v->front_width = d.frontWidth;
	v->front_height = d.frontHeight;
	v->antialias_x = d.antiAliasX;
	v->antialias_y = d.antiAliasY;
	v->supersample_x = d.superSampleX;
	v->supersample_y = d.superSampleY;
	v->lod_bias = d.lodBias;
	v->scissor_count = d.scissorCount;
	v->scissor_exclusive = d.scissorExclusive;
	memcpy(v->scissor, d.scissor, sizeof v->scissor);
	port_d3d_pixel_view(v);
}
