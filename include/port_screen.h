/* port/include/port_screen.h -- the game's screen at the shape it is shown at (host/screen.cpp):
   W x 480, W even (640 when the picture is 4:3). The game builds its device, viewport
   and projection from it under JSRF_PORT; its 2D, laid out for 640, is drawn in the middle unless
   the game says a draw goes across the whole screen. */
#ifndef PORT_SCREEN_H
#define PORT_SCREEN_H
#ifdef __cplusplus
extern "C" {
#endif
unsigned __cdecl port_screen_width(void);
void __cdecl port_screen_2d_full(int on);   /* 1: the 2D drawn now spans the whole screen; 0: done */
void __cdecl port_hud_anchor(int side);      /* -1 / +1: a HUD piece at the left / right edge; 0: done */
float __cdecl port_hud_text_x(void);         /* its text's shift, in the 640 layout */
void __cdecl port_hud_shift(float dx);       /* a HUD piece moved by dx (640 layout pixels); 0: back */
void __cdecl port_hud_text_scale(float *x, float *y, float *sx, float *sy);   /* its text, HUD Scale */
void __cdecl port_hud_scale_set(float k);    /* Settings' HUD Scale (0.5 - 1.5) */
void __cdecl port_hud_scaled(int on);
int  __cdecl port_letterbox_on(void);        /* the cutscenes' black bars drawn (Settings' Black Bars) */
void __cdecl port_letterbox_set(int on);        /* the anchored piece takes the HUD's size (1) or not */
void __cdecl port_hud_shift_y(float dy);   /* ...and down by dy pixels of the 480 layout */
void __cdecl port_race_hud_drawn(void);      /* the race HUD (lap count) drew */
int __cdecl port_race_hud_recent(void);      /* ... within the last half second */
void __cdecl port_screen_copy_next(void);  /* the next viewport set on a texture copies the screen:
                                                its view as wide as the screen's */
void __cdecl port_screen_row_fill(int fill); /* a screen made for 4:3 shown this frame: 1 its sides
                                                filled row by row from the 4:3 edge; 0 not filled,
                                                something wide is drawn there (wins) */
int  __cdecl port_screen_fill_cut(int on);  /* 1: what is drawn now is kept off the columns the
                                                sides are filled from (not a background layer); what it was */
void __cdecl port_screen_fill_inset(float x); /* ...and off so many pixels of the 640 layout more, each side */
float __cdecl port_screen_fill_cut_k(void);  /* the renderer's cut for a draw now, or 0 */
void port_hud_scale_state(float *hud);      /* the renderer's HUD scale for a draw now (corner x, y, scale) */
void __cdecl port_screen_stretch(int on);   /* 1: projections set now keep the 4:3 view, stretched
                                                across the screen (MUSASHI/DeviceLights.cpp) */
#ifdef __cplusplus
}
#endif
#endif
