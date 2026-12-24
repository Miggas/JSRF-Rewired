/* present_options.c: see present_options.h. The menu's thread sets them, the one that shows frames
 * reads them. */
#include "present_options.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if !defined(_WIN32)
#include <strings.h>
#define _stricmp strcasecmp
#endif

static const char *const NAMES[] = { "off", "fxaa", "smaa_low", "smaa_medium", "smaa_high", "smaa_ultra" };
static volatile int s_aa = -1, s_vsync = -1;

static int aa_of(const char *e)
{
    int i;
    if (!e || !*e || !strcmp(e, "0"))
        return AA_OFF;
    for (i = 0; i < 6; i++)
        if (!_stricmp(e, NAMES[i]))
            return i;
    if (!_stricmp(e, "smaa"))
        return AA_SMAA_HIGH;
    fprintf(stderr, "[AA] RECOMP_GL_AA=%s: not known (fxaa, smaa_low, smaa_medium, smaa_high, smaa_ultra): off\n", e);
    return AA_OFF;
}

void rb_set_aa(const char *name)
{
    const int was = s_aa;
    s_aa = aa_of(name ? name : getenv("RECOMP_GL_AA"));
    if (s_aa != was)
        fprintf(stderr, "[AA] anti-aliasing: %s (RECOMP_GL_AA)\n", NAMES[s_aa]);
}
int present_aa(void)
{
    if (s_aa < 0) rb_set_aa(NULL);
    return s_aa;
}

void rb_set_vsync(int on) { s_vsync = on ? 1 : 0; }
int present_vsync(void)
{
    if (s_vsync < 0) {
        const char *v = getenv("RECOMP_GL_VSYNC");
        s_vsync = v && v[0] == '1';
    }
    return s_vsync;
}
