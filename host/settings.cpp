/* port/host/settings.cpp -- jsrf_port.ini, next to the program: the player's settings, turned into
   the renderer's and the mixer's switches before either starts. Written with its defaults when it
   is missing. A switch already set in the environment wins over the file.
     [video] renderer    vulkan or opengl (RECOMP_RENDERER)
             scale       1-8: the 3D drawn at 480 x that many lines and the window that size (made
                         to fit the desktop); auto: the most whole times 480 that fit the screen
             fullscreen  1: full screen from the start (F11 or Alt+Enter switch either way)
             widescreen  off, auto (the monitor's shape), 16:9 or any w:h: the game's screen made
                         that shape, the 3D wider (host/screen.cpp)
             aa          off, fxaa, smaa_low, smaa_medium, smaa_high, smaa_ultra (RECOMP_GL_AA)
             msaa        1 (off), 2, 4 or 8 samples (RECOMP_GL_MSAA)
             anisotropic 1 (off), 2, 4, 8 or 16 (RECOMP_GL_ANISO)
             vsync       1: frames wait for the screen's refresh (RECOMP_GL_VSYNC)
             render_thread  0: Vulkan's commands recorded by the main thread, not one of their own
                         (RECOMP_VK_THREAD; render/vk_record.c)
             keep_vertices  0: every draw's vertices copied anew (RECOMP_KEEP_VERTICES; d3d_kept.c)
     [sound] volume      the mix's level, 0.0-4.0 (0.5 is the recomp's default)
     [game]  skip_intro  1: the logo cards and the warning screen at start go by at once
             pause_menu  0: Back doesn't open the pause menu (RECOMP_PAUSE_MENU; pause_menu.cpp)
             menu_transparency  0-0.9: how much shows through the menus' background (settings_menu.cpp)
             hud_scale   0.5-1.5: the HUD's size about its corners (RECOMP_HUD_SCALE; screen.cpp)
             letterbox   0: no black bars in cutscenes (RECOMP_LETTERBOX; screen.cpp)
             early_testruns  off, story, souls: Roboy's test runs early (RECOMP_EARLY_TESTRUNS)
             hires_graffiti  0: bigger graffiti files not used (RECOMP_HIRES_GRAFFITI; PortGraffiti.cpp)
             boost_effect   new, smooth or original (RECOMP_BOOST_EFFECT; boost.cpp)
             boost_strength 0.1-1 (RECOMP_BOOST_STRENGTH)
             camera         0: the original camera, not on the right stick (RECOMP_CAM_ORBIT)
             camera_invert_x, camera_invert_y  1: the right stick's camera inverted
             camera_speed   the right stick's camera's speed (RECOMP_CAM_SENS, 1 as the recomp)
             camera_walls   0: the camera not kept out of walls (RECOMP_CAM_WALLS)
     [draw distance] objects  1 (as on the Xbox), 2, 3, 4...: how far away the street's objects
                         are drawn (RECOMP_OBJ_DRAW_DIST; draw_distance.cpp)
                     stage    0: buildings pop in as on the Xbox (RECOMP_DRAW_AREAS=game; the
                         stages it is for are draw_distance.cpp's)
   A key missing from an older file is added with its default, so every option shows. The pause
   menu's Settings change most of these in game and save them here (settings_menu.cpp). */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "port_log.h"
#include "host.h"

static const char g_default[] =
	"; JSRF native port settings. Delete this file to get the defaults back.\r\n"
	"\r\n"
	"[video]\r\n"
	"; vulkan or opengl: what draws the game (the picture is the same; where Vulkan can't be used\r\n"
	"; it is OpenGL)\r\n"
	"renderer=vulkan\r\n"
	"; 1-8: the 3D is drawn at 640x480 times this and the window opens at that size (shrunk to fit\r\n"
	"; the desktop). auto: the largest that fits the screen (3 on a 1440p screen, 2 on 1080p).\r\n"
	"scale=auto\r\n"
	"; 1: start in full screen. F11 or Alt+Enter switch at any time.\r\n"
	"fullscreen=0\r\n"
	"; widescreen: off, auto (the monitor's shape), 16:9, or any shape as w:h (e.g. 21:9)\r\n"
	"widescreen=auto\r\n"
	"; anti-aliasing: off, fxaa, smaa_low, smaa_medium, smaa_high or smaa_ultra\r\n"
	"aa=off\r\n"
	"; multisampling for the 3D: 1 (off), 2, 4 or 8\r\n"
	"msaa=1\r\n"
	"; anisotropic filtering: 1 (off), 2, 4, 8 or 16\r\n"
	"anisotropic=16\r\n"
	"; 1: frames wait for the screen's refresh (no tearing)\r\n"
	"vsync=0\r\n"
	"; Vulkan only. 1: its commands are recorded on a thread of their own; 0: on the game's\r\n"
	"render_thread=1\r\n"
	"; 1: vertices that don't change stay on the graphics card; 0: copied for every draw\r\n"
	"keep_vertices=1\r\n"
	"\r\n"
	"[sound]\r\n"
	"; 0.0-4.0\r\n"
	"volume=0.5\r\n"
	"\r\n"
	"[game]\r\n"
	"; 1: skip the logos and the warning screen at start (straight to the title)\r\n"
	"skip_intro=0\r\n"
	"; 0: Back (keyboard Esc) doesn't open the pause menu in a stage\r\n"
	"pause_menu=1\r\n"
	"; how much of the game shows through the menus' background, 0-0.9\r\n"
	"menu_transparency=0.05\r\n"
	"; the HUD's size, each piece kept in its corner: 0.5-1.5 (1 as the game has it)\r\n"
	"hud_scale=1\r\n"
	"; 0: no black bars at the top and bottom of cutscenes and conversations\r\n"
	"letterbox=1\r\n"
	"; Roboy's test runs before the end of the story: off, story (as each stage's part of the\r\n"
	"; story is done, souls held), souls (once the stage's souls are all held)\r\n"
	"early_testruns=off\r\n"
	"; 0: a graffiti .prs bigger than its slot (a mod's) is not shown at its size\r\n"
	"hires_graffiti=1\r\n"
	"; boost: new (a radial blur with speed lines, 60 fps), smooth (no effect) or original (the game's\r\n"
	"; own trails, 30 fps)\r\n"
	"boost_effect=new\r\n"
	"; the new boost effect's strength, 0.1-1\r\n"
	"boost_strength=0.55\r\n"
	"; 0: the original camera (1: the right stick turns it, L puts it behind)\r\n"
	"camera=1\r\n"
	"; 1: the right stick's camera inverted left / right, up / down\r\n"
	"camera_invert_x=0\r\n"
	"camera_invert_y=0\r\n"
	"; the right stick's camera's speed (1 normal)\r\n"
	"camera_speed=1\r\n"
	"; 0: the camera may look into walls, as in the original\r\n"
	"camera_walls=1\r\n"
	"\r\n"
	"[draw distance]\r\n"
	"; how far away crowds, spray cans, props, race checkpoints, police, tanks and vehicles are\r\n"
	"; drawn: 1 as on the Xbox, 2 twice as far, 3, 4 further\r\n"
	"objects=2\r\n"
	"; 0: buildings pop in as on the Xbox (1: drawn further ahead on Chuo Street, 99th Street,\r\n"
	"; Highway Zero and the Skyscraper District)\r\n"
	"stage=1\r\n"
	"\r\n"
	"[debug]\r\n"
	"; 1: the pause menu has a Debug page, with views of the collision, rails and zones\r\n"
	"menu=0\r\n"
	"; 1: the information box, top left: frame rate, stage, mission, place, state and surface\r\n"
	"info=0\r\n"
	"; 1: each run's log is kept, named by the renderer and when it started (0: jsrf_port.log, replaced\r\n"
	"; by each run)\r\n"
	"named_logs=0\r\n";

// The game's A file functions take Xbox paths (host_paths.cpp): only W ones here
static void Get(const WCHAR *ini, const WCHAR *sec, const WCHAR *key, const WCHAR *def, char *out, int n) {
	WCHAR w[64];
	GetPrivateProfileStringW(sec, key, def, w, 64, ini);
	WideCharToMultiByte(CP_ACP, 0, w, -1, out, n, NULL, NULL);
	char *e = out + strlen(out);   // trailing blanks and comments
	char *c = strchr(out, ';');
	if (c) e = c;
	while (e > out && (e[-1] == ' ' || e[-1] == '\t')) e--;
	*e = 0;
}

// A key an older file doesn't have: added with its default, so the option shows
static void AddMissing(const WCHAR *ini, const WCHAR *sec, const WCHAR *key, const WCHAR *def) {
	WCHAR w[8];
	GetPrivateProfileStringW(sec, key, L"\x1", w, 8, ini);
	if (w[0] == 1 && w[1] == 0) WritePrivateProfileStringW(sec, key, def, ini);
}

static WCHAR g_ini[MAX_PATH];
extern "C" void host_settings_load(void);   // settings_menu.cpp   // jsrf_port.ini's path, for the settings menu's changes
extern "C" const WCHAR *host_ini_path(void) { return g_ini[0] ? g_ini : NULL; }

// [debug] named_logs (port_log.cpp): the debug menu's too, kept in the file
static int g_namedLogs;
extern "C" int host_named_logs(void) { return g_namedLogs; }
extern "C" void host_named_logs_toggle(void) {
	g_namedLogs = !g_namedLogs;
	if (g_ini[0]) WritePrivateProfileStringW(L"debug", L"named_logs", g_namedLogs ? L"1" : L"0", g_ini);
	if (g_namedLogs) port_log_named();   // this run's as well; turned off, from the next one
}
// [debug] info (info_view.cpp): likewise
static int g_info;
extern "C" int host_info(void) { return g_info; }
extern "C" void host_info_toggle(void) {
	g_info = !g_info;
	if (g_ini[0]) WritePrivateProfileStringW(L"debug", L"info", g_info ? L"1" : L"0", g_ini);
}

static int g_skipIntro;
extern "C" int port_skip_intro(void) { return g_skipIntro; }
extern "C" int g_port_intro_skipping;
int g_port_intro_skipping;

static void Set(const char *name, const char *value) {
	if (getenv(name)) return;
	char s[128];
	_snprintf(s, sizeof s, "%s=%s", name, value);
	s[sizeof s - 1] = 0;
	_putenv(s);
}

void host_settings_init(void) {
	// window sizes in real pixels: with display scaling Windows would otherwise stretch the window
	// (blurred) and report a smaller screen
	SetProcessDPIAware();

	WCHAR *ini = g_ini;
	DWORD n = GetModuleFileNameW(NULL, ini, MAX_PATH);
	WCHAR *slash = n ? wcsrchr(ini, L'\\') : NULL;
	if (!slash) return;
	wcscpy(slash + 1, L"jsrf_port.ini");
	if (GetFileAttributesW(ini) == INVALID_FILE_ATTRIBUTES) {
		HANDLE h = CreateFileW(ini, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
		if (h != INVALID_HANDLE_VALUE) {
			DWORD done;
			WriteFile(h, g_default, sizeof g_default - 1, &done, NULL);
			CloseHandle(h);
		}
	}

	char v[64];
	int scale;
	AddMissing(ini, L"video", L"renderer", L"vulkan");
	Get(ini, L"video", L"renderer", L"vulkan", v, sizeof v);
	Set("RECOMP_RENDERER", !_stricmp(v, "opengl") ? "opengl" : "vulkan");
	Get(ini, L"video", L"scale", L"auto", v, sizeof v);
	scale = atoi(v);
	if (scale < 1) {   // auto
		int sh = GetSystemMetrics(SM_CYSCREEN);
		scale = sh >= 480 ? sh / 480 : 1;
	}
	if (scale > 8) scale = 8;
	char s[16];
	_snprintf(s, sizeof s, "%d", scale);
	Set("RECOMP_GL_SCALE", s);

	Get(ini, L"video", L"fullscreen", L"0", v, sizeof v);
	if (v[0] == '1') Set("RECOMP_FULLSCREEN", "1");

	AddMissing(ini, L"video", L"widescreen", L"auto");
	Get(ini, L"video", L"widescreen", L"auto", v, sizeof v);
	char wide[32];
	strncpy(wide, v, sizeof wide - 1);
	wide[sizeof wide - 1] = 0;
	host_screen_init(_stricmp(v, "off") && _stricmp(v, "0") ? v : NULL);

	AddMissing(ini, L"video", L"aa", L"off");
	Get(ini, L"video", L"aa", L"off", v, sizeof v);
	if (v[0] && _stricmp(v, "off") && _stricmp(v, "0")) Set("RECOMP_GL_AA", v);
	AddMissing(ini, L"video", L"msaa", L"1");
	Get(ini, L"video", L"msaa", L"1", v, sizeof v);
	if (atoi(v) > 1) Set("RECOMP_GL_MSAA", v);
	AddMissing(ini, L"video", L"anisotropic", L"16");
	Get(ini, L"video", L"anisotropic", L"16", v, sizeof v);
	if (atoi(v) > 1) Set("RECOMP_GL_ANISO", v);
	AddMissing(ini, L"video", L"vsync", L"0");
	Get(ini, L"video", L"vsync", L"0", v, sizeof v);
	if (v[0] == '1') Set("RECOMP_GL_VSYNC", "1");
	AddMissing(ini, L"video", L"render_thread", L"1");
	Get(ini, L"video", L"render_thread", L"1", v, sizeof v);
	if (v[0] == '0') Set("RECOMP_VK_THREAD", "0");
	AddMissing(ini, L"video", L"keep_vertices", L"1");
	Get(ini, L"video", L"keep_vertices", L"1", v, sizeof v);
	if (v[0] == '0') Set("RECOMP_KEEP_VERTICES", "0");

	Get(ini, L"sound", L"volume", L"0.5", v, sizeof v);
	if (v[0]) Set("RECOMP_APU_GAIN", v);

	AddMissing(ini, L"game", L"skip_intro", L"0");
	Get(ini, L"game", L"skip_intro", L"0", v, sizeof v);
	{
		const char *e = getenv("RECOMP_SKIP_INTRO");   // as in the recomp
		g_skipIntro = e ? e[0] == '1' : v[0] == '1';
	}
	AddMissing(ini, L"game", L"pause_menu", L"1");
	Get(ini, L"game", L"pause_menu", L"1", v, sizeof v);
	if (v[0] == '0') Set("RECOMP_PAUSE_MENU", "0");
	AddMissing(ini, L"game", L"boost_effect", L"new");
	Get(ini, L"game", L"boost_effect", L"new", v, sizeof v);
	if (v[0]) Set("RECOMP_BOOST_EFFECT", v);
	AddMissing(ini, L"game", L"boost_strength", L"0.55");
	Get(ini, L"game", L"boost_strength", L"0.55", v, sizeof v);
	if (v[0]) Set("RECOMP_BOOST_STRENGTH", v);
	AddMissing(ini, L"game", L"camera", L"1");
	Get(ini, L"game", L"camera", L"1", v, sizeof v);
	if (v[0] == '0') Set("RECOMP_CAM_ORBIT", "0");
	AddMissing(ini, L"game", L"camera_invert_x", L"0");
	Get(ini, L"game", L"camera_invert_x", L"0", v, sizeof v);
	if (v[0] == '1') Set("RECOMP_CAM_INVERT_X", "1");
	AddMissing(ini, L"game", L"camera_invert_y", L"0");
	Get(ini, L"game", L"camera_invert_y", L"0", v, sizeof v);
	if (v[0] == '1') Set("RECOMP_CAM_INVERT_Y", "1");
	AddMissing(ini, L"game", L"camera_speed", L"1");
	Get(ini, L"game", L"camera_speed", L"1", v, sizeof v);
	if (v[0]) Set("RECOMP_CAM_SENS", v);
	AddMissing(ini, L"game", L"camera_walls", L"1");
	Get(ini, L"game", L"camera_walls", L"1", v, sizeof v);
	if (v[0] == '0') Set("RECOMP_CAM_WALLS", "0");
	AddMissing(ini, L"draw distance", L"objects", L"2");
	Get(ini, L"draw distance", L"objects", L"2", v, sizeof v);
	if (v[0]) Set("RECOMP_OBJ_DRAW_DIST", v);
	AddMissing(ini, L"draw distance", L"stage", L"1");
	Get(ini, L"draw distance", L"stage", L"1", v, sizeof v);
	if (v[0] == '0') Set("RECOMP_DRAW_AREAS", "game");
	AddMissing(ini, L"game", L"menu_transparency", L"0.05");
	AddMissing(ini, L"game", L"hires_graffiti", L"1");
	Get(ini, L"game", L"hires_graffiti", L"1", v, sizeof v);
	if (v[0] == '0') Set("RECOMP_HIRES_GRAFFITI", "0");
	AddMissing(ini, L"game", L"early_testruns", L"off");
	Get(ini, L"game", L"early_testruns", L"off", v, sizeof v);
	if (v[0] && _stricmp(v, "off") && strcmp(v, "0")) Set("RECOMP_EARLY_TESTRUNS", v);
	AddMissing(ini, L"game", L"letterbox", L"1");
	Get(ini, L"game", L"letterbox", L"1", v, sizeof v);
	if (v[0] == '0') Set("RECOMP_LETTERBOX", "0");
	AddMissing(ini, L"game", L"hud_scale", L"1");
	Get(ini, L"game", L"hud_scale", L"1", v, sizeof v);
	if (v[0]) Set("RECOMP_HUD_SCALE", v);
	AddMissing(ini, L"debug", L"menu", L"0");
	Get(ini, L"debug", L"menu", L"0", v, sizeof v);
	if (v[0] == '1') Set("RECOMP_DEBUG_MENU", "1");
	AddMissing(ini, L"debug", L"info", L"0");
	Get(ini, L"debug", L"info", L"0", v, sizeof v);
	g_info = v[0] == '1';
	AddMissing(ini, L"debug", L"named_logs", L"0");
	Get(ini, L"debug", L"named_logs", L"0", v, sizeof v);
	g_namedLogs = v[0] == '1';
	if (g_namedLogs) port_log_named();
	host_settings_load();   // the settings menu's values (settings_menu.cpp)

	port_log("settings: renderer %s, scale %s (%dx%d), full screen %s, widescreen %s, aa %s, msaa %s, anisotropic %s, vsync %s, volume %s, "
	         "skip intro %s, pause menu %s (jsrf_port.ini)\n", getenv("RECOMP_RENDERER") ? getenv("RECOMP_RENDERER") : "opengl", getenv("RECOMP_GL_SCALE"),
	         640 * atoi(getenv("RECOMP_GL_SCALE")), 480 * atoi(getenv("RECOMP_GL_SCALE")),
	         getenv("RECOMP_FULLSCREEN") ? "on" : "off",
	         wide,
	         getenv("RECOMP_GL_AA") ? getenv("RECOMP_GL_AA") : "off",
	         getenv("RECOMP_GL_MSAA") ? getenv("RECOMP_GL_MSAA") : "1", getenv("RECOMP_GL_ANISO") ? getenv("RECOMP_GL_ANISO") : "1",
	         getenv("RECOMP_GL_VSYNC") ? "on" : "off", getenv("RECOMP_APU_GAIN") ? getenv("RECOMP_APU_GAIN") : "0.5",
	         g_skipIntro ? "on" : "off", getenv("RECOMP_PAUSE_MENU") ? "off" : "on");
}
