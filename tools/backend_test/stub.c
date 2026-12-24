/* what the backends ask of the rest of the port (window.c, win32_compat.c), for the test */
#include <SDL.h>
#include <strings.h>
int _stricmp(const char *a, const char *b) { return strcasecmp(a, b); }
void *g_thread_watch_hook = 0;
double xbox_PresentAspect(void) { return 4.0 / 3.0; }
int g_test_bars;
int xbox_PresentEdgeBars(void) { return g_test_bars; }
/* the whole height, 4:3: bars at the sides of a wide window */
void xbox_PresentFit(int cw, int ch, int *dw, int *dh) { *dh = ch; *dw = ch * 4 / 3 < cw ? ch * 4 / 3 : cw; }
SDL_Window *g_test_win;
void window_Attach(void *w) { g_test_win = (SDL_Window *)w; SDL_ShowWindow(g_test_win); SDL_PumpEvents(); }
void window_GLOwned(void) {}
void window_Pump(void) { SDL_PumpEvents(); }
