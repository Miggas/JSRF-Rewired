/* port/include/port_textures.h -- what the game's side asks of the host about a texture's file
   (JSRF/Core/PortTextureIds.cpp). */
#ifndef PORT_TEXTURES_H
#define PORT_TEXTURES_H
#ifdef __cplusplus
extern "C" {
#endif
const char *__cdecl port_last_file(void);   /* the file of the disc last opened, but for music and film (host/host_paths.cpp) */
#ifdef __cplusplus
}
#endif
#endif
