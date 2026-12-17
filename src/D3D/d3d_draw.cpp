/* port/src/D3D/d3d_draw.cpp -- the port's Direct3D (Xbox): the draws. Each is handed to the drawing
   path (host/d3d_native.c) at once, with the state the port keeps: a draw from the vertex streams
   (DrawVertices, DrawIndexedVertices: 16-bit indices, the index base added), from the call's own
   vertices (the UP draws: stream 0, `stride` bytes apart), or a Begin/End bracket of vertices given
   one value at a time (SetVertexData*, d3d_shader.cpp). The draws' kinds as the drawing path
   numbers them: 1 VerticesUP, 2 IndexedVerticesUP, 3 Vertices, 4 IndexedVertices, 5 Begin/End. */
#include "d3d_device.h"

extern "C" {
void __cdecl port_native_draw(void * dev, DWORD kind, DWORD prim, DWORD count, DWORD start, const void * pindex);
DWORD __cdecl port_native_draw_vertices(DWORD kind, DWORD count, DWORD start, const void * pindex);
DWORD __cdecl port_native_draw_up(DWORD kind, DWORD count, const void * pindex, const void * data, DWORD stride);
DWORD __cdecl port_native_begin(void);
DWORD __cdecl port_native_end(void);
}

extern "C" void WINAPI D3DDevice_DrawVerticesUP(DWORD PrimitiveType, UINT VertexCount, const void * pVertexStreamZeroData,
                                                UINT VertexStreamZeroStride) {
	port_native_draw(NULL, 1, PrimitiveType, VertexCount, 0, NULL);
	port_native_draw_up(1, VertexCount, NULL, pVertexStreamZeroData, VertexStreamZeroStride);
}

extern "C" void WINAPI D3DDevice_DrawIndexedVerticesUP(DWORD PrimitiveType, UINT VertexCount, const void * pIndexData,
                                                       const void * pVertexStreamZeroData, UINT VertexStreamZeroStride) {
	port_native_draw(NULL, 2, PrimitiveType, VertexCount, 0, pIndexData);
	port_native_draw_up(2, VertexCount, pIndexData, pVertexStreamZeroData, VertexStreamZeroStride);
}

extern "C" void WINAPI D3DDevice_DrawVertices(DWORD PrimitiveType, UINT StartVertex, UINT VertexCount) {
	port_native_draw(NULL, 3, PrimitiveType, VertexCount, StartVertex, NULL);
	port_native_draw_vertices(3, VertexCount, StartVertex, NULL);
}

extern "C" void WINAPI D3DDevice_DrawIndexedVertices(DWORD PrimitiveType, UINT VertexCount, const WORD * pIndexData) {
	port_native_draw(NULL, 4, PrimitiveType, VertexCount, 0, pIndexData);
	port_native_draw_vertices(4, VertexCount, 0, pIndexData);
}

extern "C" void WINAPI D3DDevice_Begin(DWORD PrimitiveType) {
	port_native_draw(NULL, 5, PrimitiveType, 0, 0, NULL);
	port_native_begin();
}

extern "C" void WINAPI D3DDevice_End() {
	port_native_end();
}
