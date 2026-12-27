/* present_options.h: how frames are shown, as the settings (jsrf_rewired.ini, then our menu) have it
 * now; read by whichever backend shows them, at each frame. */
#ifndef RENDER_PRESENT_OPTIONS_H
#define RENDER_PRESENT_OPTIONS_H
enum { AA_OFF, AA_FXAA, AA_SMAA_LOW, AA_SMAA_MEDIUM, AA_SMAA_HIGH, AA_SMAA_ULTRA };
int present_aa(void);
int present_vsync(void);
/* the settings menu's (host/settings_menu.cpp) */
void rb_set_aa(const char *name);      /* a name as RECOMP_GL_AA has it; NULL: RECOMP_GL_AA's */
void rb_set_vsync(int on);
#endif
