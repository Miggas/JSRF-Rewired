/* host/collision_view.c -- the debug menu's collision view, rails and trigger zones: which are shown
   (the pause menu's Debug page, pause_menu.cpp), the kinds of surface the game's collision has and of
   zone its missions make, a tile picture for each with its name on its colour, and the rails' colours
   by material. The drawing is the game's side (jet2/src/JSRF/Stage/PortCollisionView.cpp,
   PortZones.cpp).

   The names and colours are the mod tool's (its jstage.c), so the two can be compared; but type 2,
   unknown there, is a floor: every test the game makes takes 1 and 2 alike. A surface
   is one of the kinds only when its flags are exactly the kind's; any other mix is "Other". */
#include <math.h>
#include <string.h>
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "../third_party/stb/stb_truetype.h"
#include "../third_party/fonts/nisejsrf_ttf.h"
#include "../include/port_collision.h"

static const struct {
    unsigned flags;
    const char *name;
    unsigned char r, g, b;
} kKinds[PORT_TILES] = {
    { 0, "Pass through", 90, 45, 109 },
    { 1, "Floor", 65, 138, 214 },
    { 2, "Floor (2)", 126, 147, 147 },
    { 4, "Wall", 214, 138, 65 },
    { 8, "Unknown (8)", 150, 160, 120 },
    { 16, "Stairs", 218, 225, 40 },
    { 32, "Wallride", 44, 225, 40 },
    { 128, "Half-pipe", 60, 60, 200 },
    { 256, "Ceiling", 0, 254, 232 },
    { 512, "Untouchable", 225, 40, 40 },
    { 8192, "Ramp", 205, 40, 225 },
    { 0xFFFFFFFF, "Other", 200, 200, 200 },
    /* the zones, in their order (port_collision.h): no flags */
    { 0, "Portal", 60, 220, 220 },
    { 0, "Teleporter", 60, 130, 255 },
    { 0, "Death warp", 235, 40, 40 },
    { 0, "Exit name", 90, 230, 110 },
    { 0, "Trigger line", 255, 200, 30 },
    { 0, "Trigger area", 255, 140, 30 },
    { 0, "Challenge", 190, 90, 255 },
    { 0, "Challenge fail", 255, 80, 150 },
    { 0, "Talk", 245, 245, 245 },
    { 0, "Camera", 150, 170, 190 },
};

/* a rail's material, the top half of its flags: the game reads it for the grinding sound alone
   (CPlayer::PlayMoveLoop) */
static const unsigned kMaterials[] = {
    0xFFFFC41E,     /* metal: rails, posts */
    0xFF50AAFF,     /* concrete: half-pipes, ramps */
    0xFFFF8CC8,     /* cable */
};

/* what the Zones row goes through */
static const struct {
    const char *name;
    unsigned zones;
} kShown[] = {
    { "Off", 0 },
    { "Warps", 1u << PORT_ZONE_PORTAL | 1u << PORT_ZONE_TELEPORTER | 1u << PORT_ZONE_WARP | 1u << PORT_ZONE_NAME },
    { "Triggers", 1u << PORT_ZONE_LINE | 1u << PORT_ZONE_AREA | 1u << PORT_ZONE_CHALLENGE | 1u << PORT_ZONE_FAIL
                      | 1u << PORT_ZONE_TALK },
    { "Cameras", 1u << PORT_ZONE_CAMERA },
    { "All", (1u << PORT_ZONES) - 1 },
};

static volatile int s_on, s_rails, s_zones;

int __cdecl port_collision_view(void) { return s_on; }
void __cdecl host_collision_view_toggle(void) { s_on = !s_on; }
int __cdecl port_rails_view(void) { return s_rails; }
void __cdecl host_rails_view_toggle(void) { s_rails = !s_rails; }

unsigned __cdecl port_zones_shown(void) { return kShown[s_zones].zones; }
void __cdecl host_zones_next(void) { s_zones = (s_zones + 1) % (int)(sizeof kShown / sizeof kShown[0]); }
const char *__cdecl host_zones_label(void) { return kShown[s_zones].name; }
const char *__cdecl port_collision_name(int kind) { return kKinds[kind].name; }
const char *__cdecl port_zone_name(int zone) { return kKinds[PORT_COLLISION_KINDS + zone].name; }

static unsigned colour(int tile)
{
    return 0xFF000000u | (unsigned)kKinds[tile].r << 16 | (unsigned)kKinds[tile].g << 8 | kKinds[tile].b;
}

unsigned __cdecl port_zone_colour(int zone) { return colour(PORT_COLLISION_KINDS + zone); }

unsigned __cdecl port_rail_colour(unsigned flags)
{
    unsigned material = flags >> 16;
    return material < sizeof kMaterials / sizeof kMaterials[0] ? kMaterials[material] : 0xFFC8C8C8u;
}

int __cdecl port_collision_kind(unsigned flags)
{
    int i;
    for (i = 0; i < PORT_COLLISION_KINDS - 1; i++)
        if (kKinds[i].flags == flags)
            return i;
    return PORT_COLLISION_KINDS - 1;
}

/* one pixel moved toward grey level c by a (0 to 1) */
static void blend(unsigned *px, int c, float a)
{
    unsigned out = 0xFF000000u;
    int s;
    for (s = 0; s < 24; s += 8) {
        float v = (float)(*px >> s & 0xFF);
        out |= (unsigned)(v + ((float)c - v) * a + 0.5f) << s;
    }
    *px = out;
}

/* the name across the middle, as large as fits, black or white against the colour */
static void name_across(unsigned *argb, int size, const char *name, int ink)
{
    static unsigned char glyph[256 * 256];
    stbtt_fontinfo font;
    float scale, x, width = 0;
    int i, x0, y0, x1, y1, base;
    if (!stbtt_InitFont(&font, k_nisejsrf_ttf, 0))
        return;
    for (i = 0; name[i]; i++) {
        int adv, lsb;
        stbtt_GetCodepointHMetrics(&font, name[i], &adv, &lsb);
        width += (float)adv;
    }
    scale = (float)size * 0.86f / width;
    if (scale > stbtt_ScaleForPixelHeight(&font, (float)size * 0.3f))
        scale = stbtt_ScaleForPixelHeight(&font, (float)size * 0.3f);
    stbtt_GetCodepointBox(&font, 'H', &x0, &y0, &x1, &y1);
    base = (int)(((float)size + (float)y1 * scale) / 2);
    x = ((float)size - width * scale) / 2;
    for (i = 0; name[i]; i++) {
        int adv, lsb, gx, gy, w, h;
        stbtt_GetCodepointHMetrics(&font, name[i], &adv, &lsb);
        stbtt_GetCodepointBitmapBox(&font, name[i], scale, scale, &x0, &y0, &x1, &y1);
        w = x1 - x0;
        h = y1 - y0;
        if (w > 0 && h > 0 && w <= 256 && h <= 256) {
            stbtt_MakeCodepointBitmap(&font, glyph, w, h, w, scale, scale, name[i]);
            for (gy = 0; gy < h; gy++)
                for (gx = 0; gx < w; gx++) {
                    int px = (int)x + x0 + gx, py = base + y0 + gy;
                    if (px >= 0 && py >= 0 && px < size && py < size)
                        blend(&argb[py * size + px], ink, (float)glyph[gy * w + gx] / 255.0f);
                }
        }
        x += (float)adv * scale;
    }
}

void __cdecl port_collision_tile(int kind, unsigned *argb, int size)
{
    unsigned c;
    int x, y, line = size / 64, light;
    if (kind < 0 || kind >= PORT_TILES)
        return;
    c = colour(kind);
    light = kKinds[kind].r * 3 + kKinds[kind].g * 6 + kKinds[kind].b > 1300;
    for (y = 0; y < size; y++)
        for (x = 0; x < size; x++) {
            argb[y * size + x] = c;
            if (x < line || y < line || x >= size - line || y >= size - line)
                blend(&argb[y * size + x], 0, 0.45f);
        }
    name_across(argb, size, kKinds[kind].name, light ? 0 : 255);
}
