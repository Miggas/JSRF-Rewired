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
HRESULT WINAPI XDK_D3DDevice_CreateTexture(UINT Width, UINT Height, UINT Levels, DWORD Usage, D3DFORMAT Format, D3DPOOL Pool, struct D3DTexture **ppTexture);
HRESULT WINAPI XDK_D3DDevice_CreateVolumeTexture(UINT Width, UINT Height, UINT Depth, UINT Levels, DWORD Usage, D3DFORMAT Format, D3DPOOL Pool, struct D3DVolumeTexture **ppVolumeTexture);
HRESULT WINAPI XDK_D3DDevice_CreateImageSurface(UINT Width, UINT Height, D3DFORMAT Format, struct D3DSurface **ppSurface);
HRESULT WINAPI XDK_D3DTexture_GetSurfaceLevel(struct D3DTexture *pTexture, UINT Level, struct D3DSurface **ppSurfaceLevel);
VOID    WINAPI XDK_XGSetSurfaceHeader(UINT Width, UINT Height, D3DFORMAT Format, struct D3DSurface *pSurface, UINT Data, UINT Pitch);
ULONG   WINAPI XDK_D3DResource_Release(struct D3DResource *pResource);
void    WINAPI XDK_D3DSurface_GetDesc(struct D3DSurface *pSurface, D3DSURFACE_DESC *pDesc);
void    WINAPI XDK_D3DTexture_GetLevelDesc(struct D3DTexture *pTexture, UINT Level, D3DSURFACE_DESC *pDesc);
void    WINAPI XDK_D3DTexture_LockRect(struct D3DTexture *pTexture, UINT Level, D3DLOCKED_RECT *pLockedRect, const RECT *pRect, DWORD Flags);
void    WINAPI XDK_D3DSurface_LockRect(struct D3DSurface *pSurface, D3DLOCKED_RECT *pLockedRect, const RECT *pRect, DWORD Flags);
void    WINAPI XDK_D3DVolumeTexture_LockBox(struct D3DVolumeTexture *pTexture, UINT Level, D3DLOCKED_BOX *pLockedVolume, const D3DBOX *pBox, DWORD Flags);
}
#endif
