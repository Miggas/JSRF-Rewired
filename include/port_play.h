/* port/include/port_play.h -- the game's code asking the port about the player's extras, under
   JSRF_PORT: the quit window's Quit to Title (host/quit_window.cpp) and the hold-START cutscene
   skip (host/cutscene_skip.cpp). */
#ifndef PORT_PLAY_H
#define PORT_PLAY_H
#ifdef __cplusplus
extern "C" {
#endif
void __cdecl port_quit_title_offer(void);   /* a stage runs: Quit to Title can be offered */
int  __cdecl port_quit_title_taken(void);   /* 1: Quit to Title was chosen (once) */
int  __cdecl port_cutscene_skip(const void *event);   /* 1: end this event now */
#ifdef __cplusplus
}
#endif
#endif
