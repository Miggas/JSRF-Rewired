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
#define D3DDevice_CreateTexture                        XDK_D3DDevice_CreateTexture
#define D3DDevice_CreateVolumeTexture                  XDK_D3DDevice_CreateVolumeTexture
#define D3DDevice_CreateImageSurface                   XDK_D3DDevice_CreateImageSurface
#define D3DDevice_CreateVertexBuffer                   XDK_D3DDevice_CreateVertexBuffer
#define D3DDevice_CreateIndexBuffer                    XDK_D3DDevice_CreateIndexBuffer
#define D3DTexture_GetSurfaceLevel                     XDK_D3DTexture_GetSurfaceLevel
#define XGSetSurfaceHeader                             XDK_XGSetSurfaceHeader
#define XGSetVertexBufferHeader                        XDK_XGSetVertexBufferHeader
#define XGSetIndexBufferHeader                         XDK_XGSetIndexBufferHeader
#define D3DResource_Register                           XDK_D3DResource_Register
#define D3DResource_GetType                            XDK_D3DResource_GetType
#define D3DResource_AddRef                             XDK_D3DResource_AddRef
#define D3DResource_Release                            XDK_D3DResource_Release
#define D3DSurface_GetDesc                             XDK_D3DSurface_GetDesc
#define D3DTexture_GetLevelDesc                        XDK_D3DTexture_GetLevelDesc
#define D3DTexture_LockRect                            XDK_D3DTexture_LockRect
#define D3DSurface_LockRect                            XDK_D3DSurface_LockRect
#define D3DVolumeTexture_LockBox                       XDK_D3DVolumeTexture_LockBox
#define D3DVertexBuffer_Lock                           XDK_D3DVertexBuffer_Lock
#define D3D_AllocContiguousMemory                      XDK_D3D_AllocContiguousMemory
#define D3D_FreeContiguousMemory                       XDK_D3D_FreeContiguousMemory
#define D3DDevice_CreateVertexShader                   XDK_D3DDevice_CreateVertexShader
#define D3DDevice_DeleteVertexShader                   XDK_D3DDevice_DeleteVertexShader
#define D3DDevice_SetVertexShader                      XDK_D3DDevice_SetVertexShader
#define D3DDevice_SetVertexShaderConstant              XDK_D3DDevice_SetVertexShaderConstant
#define D3DDevice_SetShaderConstantMode                XDK_D3DDevice_SetShaderConstantMode
#define D3DDevice_SetStreamSource                      XDK_D3DDevice_SetStreamSource
#define D3DDevice_SetIndices                           XDK_D3DDevice_SetIndices
#define D3DDevice_SetVertexData2f                      XDK_D3DDevice_SetVertexData2f
#define D3DDevice_SetVertexData4f                      XDK_D3DDevice_SetVertexData4f
#define D3DDevice_SetTextureState_TexCoordIndex        XDK_D3DDevice_SetTextureState_TexCoordIndex
#define D3DDevice_SetScreenSpaceOffset                 XDK_D3DDevice_SetScreenSpaceOffset
#define D3DDevice_Swap                                 XDK_D3DDevice_Swap
#define D3DDevice_CreatePixelShader                    XDK_D3DDevice_CreatePixelShader
#define D3DDevice_DeletePixelShader                    XDK_D3DDevice_DeletePixelShader
#define D3DDevice_SetPixelShader                       XDK_D3DDevice_SetPixelShader
#define D3DDevice_SetPixelShaderConstant               XDK_D3DDevice_SetPixelShaderConstant
#define D3DDevice_DrawVerticesUP                       XDK_D3DDevice_DrawVerticesUP
#define D3DDevice_DrawIndexedVerticesUP                XDK_D3DDevice_DrawIndexedVerticesUP
#define D3DDevice_DrawVertices                         XDK_D3DDevice_DrawVertices
#define D3DDevice_DrawIndexedVertices                  XDK_D3DDevice_DrawIndexedVertices
#define D3DDevice_Begin                                XDK_D3DDevice_Begin
#define D3DDevice_End                                  XDK_D3DDevice_End
#endif
