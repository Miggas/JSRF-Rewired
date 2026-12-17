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
}
#endif
