/* port/src/D3D/xdk_calls.h -- the library's functions the port has taken over, under their XDK_
   names (xdk_names.h): the port's own hand each call on while the library still draws. Goes when
   the library does. */
#ifndef PORT_XDK_CALLS_H
#define PORT_XDK_CALLS_H
#include <xtl.h>
extern "C" {
HRESULT WINAPI XDK_Direct3D_CreateDevice(UINT Adapter, DWORD DeviceType, void *pUnused, DWORD Flags, D3DPRESENT_PARAMETERS *pp, struct D3DDevice **ppDevice);
HRESULT WINAPI XDK_D3DDevice_Reset(D3DPRESENT_PARAMETERS *pp);
void    WINAPI XDK_D3DDevice_SetTransform(DWORD State, const D3DMATRIX *pMatrix);
void    WINAPI XDK_D3DDevice_SetViewport(const D3DVIEWPORT8 *pViewport);
void    WINAPI XDK_D3DDevice_SetMaterial(const D3DMATERIAL8 *pMaterial);
HRESULT WINAPI XDK_D3DDevice_SetLight(DWORD Index, const D3DLIGHT8 *pLight);
HRESULT WINAPI XDK_D3DDevice_LightEnable(DWORD Index, BOOL Enable);
void    WINAPI XDK_D3DDevice_SetRenderTarget(struct D3DSurface *pRenderTarget, struct D3DSurface *pZBuffer);
void    WINAPI XDK_D3DDevice_SetRenderState_MultiSampleMode(DWORD Value);
void    WINAPI XDK_D3DDevice_SetRenderState_MultiSampleRenderTargetMode(DWORD Value);
void    WINAPI XDK_D3DDevice_SetTexture(DWORD Stage, struct D3DBaseTexture *pTexture);
HRESULT WINAPI XDK_D3DDevice_CreateVertexShader(const DWORD *pDeclaration, const DWORD *pFunction, DWORD *pHandle, DWORD Usage);
void    WINAPI XDK_D3DDevice_DeleteVertexShader(DWORD Handle);
void    WINAPI XDK_D3DDevice_SetVertexShader(DWORD Handle);
void    WINAPI XDK_D3DDevice_SetVertexShaderConstant(INT Register, const void *pConstantData, DWORD ConstantCount);
void    WINAPI XDK_D3DDevice_SetShaderConstantMode(DWORD Mode);
void    WINAPI XDK_D3DDevice_SetStreamSource(UINT StreamNumber, struct D3DResource *pStreamData, UINT Stride);
void    WINAPI XDK_D3DDevice_SetIndices(struct D3DIndexBuffer *pIndexData, UINT BaseVertexIndex);
void    WINAPI XDK_D3DDevice_SetVertexData2f(INT Register, FLOAT a, FLOAT b);
void    WINAPI XDK_D3DDevice_SetVertexData4f(INT Register, FLOAT a, FLOAT b, FLOAT c, FLOAT d);
void    WINAPI XDK_D3DDevice_SetTextureState_TexCoordIndex(DWORD Stage, DWORD Value);
void    WINAPI XDK_D3DDevice_SetScreenSpaceOffset(float x, float y);
DWORD   WINAPI XDK_D3DDevice_Swap(DWORD Flags);
HRESULT WINAPI XDK_D3DDevice_CreatePixelShader(const D3DPIXELSHADERDEF *pPSDef, DWORD *pHandle);
void    WINAPI XDK_D3DDevice_DeletePixelShader(DWORD Handle);
void    WINAPI XDK_D3DDevice_SetPixelShader(DWORD Handle);
void    WINAPI XDK_D3DDevice_SetPixelShaderConstant(DWORD Register, const void *pConstantData, DWORD ConstantCount);
}
#endif
