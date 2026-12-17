/* port/src/D3D/xdk_names.h -- included ahead of the Xbox library's sources (build_port.sh, -include),
   while step 5 replaces it. The library's functions the port has taken over are built under other
   names, XDK_*, so the game's calls reach the port's own (src/D3D), which hand them on. The
   library's calls among its own functions follow the new names too, so the port mirrors what those
   do where it matters (d3d_transform.cpp). Goes when the library does. */
#ifndef PORT_XDK_NAMES_H
#define PORT_XDK_NAMES_H
#define Direct3D_CreateDevice                         XDK_Direct3D_CreateDevice
#define D3DDevice_Reset                               XDK_D3DDevice_Reset
#define D3DDevice_SetTransform                        XDK_D3DDevice_SetTransform
#define D3DDevice_GetTransform                        XDK_D3DDevice_GetTransform
#define D3DDevice_SetViewport                         XDK_D3DDevice_SetViewport
#define D3DDevice_SetMaterial                         XDK_D3DDevice_SetMaterial
#define D3DDevice_SetLight                            XDK_D3DDevice_SetLight
#define D3DDevice_LightEnable                         XDK_D3DDevice_LightEnable
#define D3DDevice_SetRenderTarget                     XDK_D3DDevice_SetRenderTarget
#define D3DDevice_SetRenderState_MultiSampleMode      XDK_D3DDevice_SetRenderState_MultiSampleMode
#define D3DDevice_SetRenderState_MultiSampleRenderTargetMode XDK_D3DDevice_SetRenderState_MultiSampleRenderTargetMode
#define D3DDevice_SetTexture                          XDK_D3DDevice_SetTexture
#define D3DDevice_GetTexture2                         XDK_D3DDevice_GetTexture2
#endif
