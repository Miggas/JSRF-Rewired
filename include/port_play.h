/* port/include/port_play.h -- the game's code asking the port about the player's extras, under
   JSRF_PORT: the quit window's Quit to Title and its hold (host/quit_window.cpp, the hold's clock
   in host/render_host.c) and the pause menu's cutscene skip (host/cutscene_skip.cpp). */
#ifndef PORT_PLAY_H
#define PORT_PLAY_H
#ifdef __cplusplus
extern "C" {
#endif
void __cdecl port_quit_title_offer(void);   /* a stage runs: Quit to Title can be offered */
int  __cdecl port_quit_title_taken(void);   /* 1: Quit to Title was chosen (once) */
void __cdecl port_quit_title_stage(void);   /* the sequence is in a story or versus mission */
int  __cdecl port_cutscene_skip(const void *event, int id);   /* 1: end this event now */
void __cdecl port_pause_offer(void);         /* the player has control or a cutscene plays: the pause menu may open */
void __cdecl port_pause_offer_cutscene(void);   /* a scripted cutscene plays: it may, with Skip Cutscene */
void __cdecl port_pause_offer_scene(void);
/* photo mode (host/photo_mode.cpp; the game's side in JSRF/Event/PortPhoto.cpp): asked for and not
   left; the game holds the world for it (1) or can't now (0), and lets it go; the controls of this
   frame (sticks -1..1, up / down, the speed's factor, Y's reset) */
int  __cdecl port_photo_want(void);
void __cdecl port_photo_started(int ok);
void __cdecl port_photo_stopped(void);
int  __cdecl port_photo_holding(void);
void __cdecl port_photo_input(float *lx, float *ly, float *rx, float *ry, float *up, float *speed, int *reset);      /* a camera animation has the controls: it may, without Settings */
int  __cdecl port_game_held(void);          /* 1: the quit window holds the game */
void __cdecl port_hold_shift(long long *start);   /* a performance counter time moved on by the time held */
#ifdef __cplusplus
}
#endif
/* the new boost effect (host/boost.cpp): 0 the game's trails, 1 smooth, 2 new; and, once a frame
   where the game would lay its trails, the effect while the player boosts */
#ifdef __cplusplus
extern "C" {
#endif
int __cdecl port_boost_mode(void);
void __cdecl port_boost_fx(int on);
/* how far away the street's objects are drawn (host/draw_distance.cpp): the factor their game
   distances are multiplied by, 1 as on the Xbox */
float __cdecl port_obj_dist(void);
/* the stage's pop-in fix (host/draw_distance.cpp): told the stage made (its StageIndex), and how many
   times the regions the map's passes draw are widened by their lists there (0 the game's own) */
void __cdecl port_stage_made(unsigned index);
int __cdecl port_stage_hops(void);
void __cdecl port_depth_backdrop(int on);   /* the map's backdrop at the far plane (host/d3d_native.c) */
/* p210, diagnostic (to be removed): where the draws being made come from, for the F9 draw log: the
   actor (its ActID and object) and the draw pass, and which of the stage's lists */
void __cdecl port_draw_source(unsigned act, const void * obj, unsigned phase);
void __cdecl port_draw_sub(const char * what);
/* p211, test (to be removed): RECOMP_GLASS: 0 the stage's transparent objects (type 3) drawn last
   (default), 1 not drawn at all, 2 drawn last without depth writes, 3 in pass 1 as the game does */
int __cdecl port_glass_mode(void);
#ifdef __cplusplus
}
#endif
#endif
