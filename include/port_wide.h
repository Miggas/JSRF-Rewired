/* port/include/port_wide.h -- widescreen, the game's part (host/d3d_wide.c): the squeeze k =
   (4/3) / the shown shape, 1 when the picture is 4:3. The game's view volume is widened by it
   (MUSASHI/DeviceLights.cpp, setSomeGlobals, under JSRF_PORT), so nothing at the wider picture's
   sides is culled. */
#ifndef PORT_WIDE_H
#define PORT_WIDE_H
#ifdef __cplusplus
extern "C" {
#endif
float __cdecl port_wide_k(void);
#ifdef __cplusplus
}
#endif
#endif
