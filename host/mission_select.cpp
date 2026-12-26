/* host/mission_select.cpp -- the mission select, as JSRF-Recomp's v278-v301 (its chapter select's
   start, from andeecollard's jsrf-recomp, MIT: NOTICE). At the title, LB + RB opens a list of 29
   missions under their chapters ("Location - Objective"); after one, "Start with": no cans, 20 or
   as many as the character carries. The pick is armed for the next NEW GAME ("... ready: choose NEW
   GAME" at the bottom), which starts it instead of the opening; it goes back to the title when it
   ends. The game's side (JSRF/Mission/PortMissionSelect.cpp) starts and ends it, with the fixes
   the missions need; this file is the list, the disc's mission files, the timer's text and the
   personal bests.

   The menu is a page of the pause menu (pause_menu.cpp: its pages 2 and 3), drawn by the renderer
   as the recomp's list menu, with a panel beside it: the picked mission's five best times and the
   character used, kept in pbtimes.dat beside the program (scrambled, with a checksum: a file that
   doesn't check out is set aside as pbtimes.bad, never written over).

   A picked mission starts as its parent would start it (the recomp's v280-v294). In the story a
   challenge is entered from a mission of its chapter with an exit to it (the file's exits, header
   +0x194, 0x44-byte records: opcode 0xFB-0xFD, the target, the entry). Read from the disc:
     - the entry the parent gives (the spawn the player starts at); for a challenge entered in
       place (entry -1), the spawn its clear puts the player at (opcode 0xE5's argument 1);
     - the chapter flags its immediate list tests for 1 that its parents write, as the parent
       command writing most of them does (one entry into the challenge), or of all its lists for a
       challenge that only goes back to one place;
     - the chapter flags its clear waits for, and those of what leads to the clear, three steps
       back (0511 / 0512, 0812);
     - 0360 starts after Garam joins (chapter flags 1 and 5);
     - start spots picked by hand for 0451 (inside the drones' arena) and 0751 (by the jets).
   Commands are 0x54 bytes (conditions offset / count, writes offset / count, the opcode at
   +0x10, the arguments after); a flag word is the list (bits 0-2: 0 mission, 1 chapter), the index
   (bits 3-18) and the value (bit 19). */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "port_log.h"
#include "port_mission.h"
#include "host.h"

extern "C" char g_xbox_note[96];
extern "C" char g_xbox_timer[24];
extern "C" int g_xbox_timer_big;
extern "C" char g_xbox_side_title[32], g_xbox_side_rows[5][48];

namespace {

// the missions the menu offers, in this order: a heading ("\x01" and the text) and a gap ("")
// between chapters, which the selection never lands on; one not on the disc is left out
const struct { uint16_t id; const char *label; } kMenu[] = {
	{ 0, "\x01" "Chapter 1" },
	{ 112, "Dogenzaka Hill - Race against Beat!" },
	{ 113, "Dogenzaka Hill - Defeat the Rokkaku police!" },
	{ 122, "Shibuya Terminal - Defeat the Rokkaku police!" },
	{ 0, "" },
	{ 0, "\x01" "Chapter 2" },
	{ 231, "Chuo Street - Defeat the Rokkaku police!" },
	{ 232, "Chuo Street - Race against Poison Jam!" },
	{ 252, "99th Street - Capture the flag against Rapid 99!" },
	{ 0, "" },
	{ 0, "\x01" "Chapter 3" },
	{ 360, "Sewers - Find the switches and spray 'em!" },
	{ 371, "Bottom Point - Spray the backs of Poison Jam!" },
	{ 0, "" },
	{ 0, "\x01" "Chapter 4" },
	{ 451, "Hikage Street - Eliminate the terror drone!" },
	{ 461, "Kibogaoka Hill - Defeat the Rokkaku police!" },
	{ 481, "Highway Zero - Spray the backs of the Immortals!" },
	{ 0, "" },
	{ 0, "\x01" "Chapter 5" },
	{ 511, "Future Site - Death Ball against Doom Riders!" },
	{ 512, "Future Site - Death Ball against The Immortals!" },
	{ 513, "Future Site - Death Ball against Love Shockers!" },
	{ 514, "Future Site - Destroy the Rokkaku piece of junk!" },
	{ 0, "" },
	{ 0, "\x01" "Chapter 6" },
	{ 661, "Sky Dinosaurian - Spray the backs of the Noise Tanks!" },
	{ 666, "Future Site - Race against Jazz!" },
	{ 671, "Highway Zero - Race against Soda!" },
	{ 0, "" },
	{ 0, "\x01" "Chapter 7" },
	{ 721, "Dogenzaka Hill - Race against Doom Riders!" },
	{ 726, "Hikage Street - Capture the flag against Love Shockers!" },
	{ 746, "Bottom Point - Race against Cube!" },
	{ 750, "Fortified Zone - Spray the devices to stop them!" },
	{ 751, "Fortified Zone - Defeat all the Golden Rhino's Jets!" },
	{ 756, "99th Street - Spray the backs of the Immortals!" },
	{ 0, "" },
	{ 0, "\x01" "Chapter 8" },
	{ 816, "Chuo Street - Defeat the Golden Rhinos!" },
	{ 872, "Highway Zero - Defeat the Golden Rhinos!" },
	{ 880, "Site of Tokyo Line - Destroy the Golden Rhino's train machine!" },
	{ 812, "Shibuya Terminal - Spray the backs of Zero Beat!" },
	{ 890, "?????" " - Defeat A. KU. MU.!" },
};
const int kMenuMax = (int)(sizeof kMenu / sizeof *kMenu);
const char *g_label[kMenuMax];
uint16_t g_id[kMenuMax];
int g_n = -1;

const char *const kCans[3] = { "No cans", "20 cans", "Max cans" };

volatile LONG g_titleFrames;   // flips left in which the title said it runs
volatile LONG g_armed;
unsigned g_armedId;
int g_armedCans;

// ---- the disc's mission files ------------------------------------------------------------------

FILE *Open(unsigned id) {
	char p[MAX_PATH * 2];
	_snprintf(p, sizeof p, "%s\\Media\\Mission\\mssn%02u%02u.bin", host_game_dir(), id / 100, id % 100);
	p[sizeof p - 1] = 0;
	return fopen(p, "rb");
}

int Read(FILE *f, uint32_t off, void *buf, size_t n) { return !fseek(f, (long)off, SEEK_SET) && fread(buf, 1, n, f) == n; }
uint32_t Le32(const uint8_t *b) { return (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24; }

const uint32_t kLists = 0x174, kExits = 0x194, kCmd = 0x54, kExit = 0x44;
int IsExit(uint32_t op) { return op == 0xFB || op == 0xFC || op == 0xFD; }
int IsChapterOn(uint32_t w) { return (w & 7) == 1 && (w >> 19 & 1); }   // chapter[i] = 1
int Has(const uint32_t *s, int n, uint32_t w) {
	for (int i = 0; i < n; i++) if (s[i] == w) return 1;
	return 0;
}

// a mission's commands, all four lists, with their conditions and writes (16 of each at most)
struct Cmd { uint32_t op; uint8_t list, nc, nw; uint32_t c[16], w[16]; const uint8_t *raw; uint8_t bytes[0x54]; };
Cmd g_cmds[1536];

int LoadCmds(FILE *f) {
	int n = 0;
	for (int li = 0; li < 4; li++) {
		uint8_t h[8], wb[64];
		if (!Read(f, kLists + 8u * li, h, 8)) continue;
		uint32_t off = Le32(h), cnt = Le32(h + 4);
		if (cnt > 512) cnt = 512;
		for (uint32_t i = 0; i < cnt && n < 1536; i++) {
			Cmd &m = g_cmds[n];
			if (!Read(f, off + kCmd * i, m.bytes, sizeof m.bytes)) break;
			uint32_t co = Le32(m.bytes), cc = Le32(m.bytes + 4), wo = Le32(m.bytes + 8), wc = Le32(m.bytes + 12);
			m.op = Le32(m.bytes + 0x10);
			m.list = (uint8_t)li;
			m.nc = (uint8_t)(cc > 16 ? 16 : cc);
			m.nw = (uint8_t)(wc > 16 ? 16 : wc);
			if (m.nc && Read(f, co, wb, 4u * m.nc)) for (int k = 0; k < m.nc; k++) m.c[k] = Le32(wb + 4 * k);
			else m.nc = 0;
			if (m.nw && Read(f, wo, wb, 4u * m.nw)) for (int k = 0; k < m.nw; k++) m.w[k] = Le32(wb + 4 * k);
			else m.nw = 0;
			n++;
		}
	}
	return n;
}

// the other missions a mission's exits lead to (up to 8); and whether one leads to `to` (its entry)
int Exits(FILE *f, unsigned self, uint32_t *outs, int max, unsigned to, int *entry) {
	uint8_t h[8], e[12];
	int no = 0;
	if (!Read(f, kExits, h, 8)) return 0;
	uint32_t off = Le32(h), cnt = Le32(h + 4);
	if (cnt > 64) cnt = 64;
	for (uint32_t k = 0; k < cnt; k++) {
		if (!Read(f, off + kExit * k, e, sizeof e)) break;
		uint32_t op = Le32(e), t = Le32(e + 4);
		if (!IsExit(op)) continue;
		int same = t == self || (t < 100 && t == self % 100);
		if (to && (t == to || (t < 100 && t == to % 100 && self / 100 == to / 100))) {
			if (entry && (int32_t)Le32(e + 8) >= 0 && *entry < 0) *entry = (int32_t)Le32(e + 8);
			if (!outs) return 1;
		}
		if (outs && !same && !Has(outs, no, t) && no < max) outs[no++] = t;
	}
	return outs ? no : 0;
}

// start spots picked by hand (the recomp's v296): inside the challenge, where its file has none
const struct { unsigned id; float x, y, z, yaw; } kPlaces[] = {
	{ 451, 1488.3f, 60.0f, 1358.6f, 0.0f },    // Hikage Street: inside the drones' arena
	{ 751, -43.5f, 1358.0f, 298.8f, 90.0f },   // Fortified Zone: the Golden Rhinos' jets
};

// ---- personal bests ----------------------------------------------------------------------------

enum { PB_MAX = 64, PB_TOP = 5 };
struct { uint16_t id; uint8_t n, ch[PB_TOP]; uint32_t fr[PB_TOP]; } g_pb[PB_MAX];
int g_pbN = -1;
const char *const kNames[24] = {
	"Beat", "Corn", "Gum", "Combo", "Rhyth", "Soda", "Yoyo", "NT 3000", "Garam", "Boogie", "Cube",
	"Love Shocker", "Poison Jam", "Noise Tank", "Immortal", "Golden Rhino", "Rapid 99", "Pots",
	"Gouji", "Roboy", "Clutch", "Jazz", "A. KU. MU", "Zero Beat" };

int PbPath(char *out, size_t n, const char *name) {
	char d[MAX_PATH];
	DWORD k = GetModuleFileNameA(NULL, d, MAX_PATH);
	if (!k || k >= MAX_PATH) return 0;
	d[k] = 0;
	char *sl = strrchr(d, '\\');
	if (!sl) return 0;
	sl[1] = 0;
	_snprintf(out, n, "%s%s", d, name);
	out[n - 1] = 0;
	return 1;
}

void Scramble(uint8_t *b, size_t n) {
	uint32_t x = 0x4A535246u;   // "JSRF"
	for (size_t i = 0; i < n; i++) {
		x ^= x << 13; x ^= x >> 17; x ^= x << 5;
		b[i] ^= (uint8_t)(x >> 11);
	}
}

uint32_t Sum(const uint8_t *b, size_t n) {
	uint32_t h = 2166136261u;
	for (size_t i = 0; i < n; i++) h = (h ^ b[i]) * 16777619u;
	return h;
}

// "JSRFPB" 1, the count, the missions (u16 id, u8 count, count x (u32 frames, u8 character)), the
// checksum (FNV-1a) of all that; the whole scrambled (xorshift32): the recomp's file
void PbLoad() {
	char p[MAX_PATH + 16], q[MAX_PATH + 16];
	uint8_t b[PB_MAX * (3 + PB_TOP * 5) + 16];
	g_pbN = 0;
	if (!PbPath(p, sizeof p, "pbtimes.dat")) return;
	FILE *f = fopen(p, "rb");
	if (!f) return;
	size_t n = fread(b, 1, sizeof b, f);
	fclose(f);
	Scramble(b, n);
	if (n < 12 || memcmp(b, "JSRFPB\x01", 7) || Sum(b, n - 4) != Le32(b + n - 4)) {
		port_log("mission select: pbtimes.dat doesn't check out: set aside as pbtimes.bad\n");
		if (PbPath(q, sizeof q, "pbtimes.bad")) { remove(q); rename(p, q); }
		return;
	}
	size_t at = 8;
	while (at + 3 <= n - 4 && g_pbN < (int)b[7] && g_pbN < PB_MAX) {
		unsigned c = b[at + 2];
		if (c > PB_TOP || at + 3 + c * 5 > n - 4) break;
		g_pb[g_pbN].id = (uint16_t)(b[at] | b[at + 1] << 8);
		g_pb[g_pbN].n = (uint8_t)c;
		at += 3;
		for (unsigned k = 0; k < c; k++, at += 5) {
			g_pb[g_pbN].fr[k] = Le32(b + at);
			g_pb[g_pbN].ch[k] = b[at + 4];
		}
		g_pbN++;
	}
	port_log("mission select: pbtimes.dat: personal bests of %d missions\n", g_pbN);
}

void PbSave() {
	char p[MAX_PATH + 16];
	uint8_t b[PB_MAX * (3 + PB_TOP * 5) + 16];
	size_t n = 8;
	if (!PbPath(p, sizeof p, "pbtimes.dat")) return;
	memcpy(b, "JSRFPB\x01", 7);
	b[7] = (uint8_t)g_pbN;
	for (int i = 0; i < g_pbN; i++) {
		b[n++] = (uint8_t)g_pb[i].id; b[n++] = (uint8_t)(g_pb[i].id >> 8); b[n++] = g_pb[i].n;
		for (int k = 0; k < g_pb[i].n; k++) {
			uint32_t v = g_pb[i].fr[k];
			b[n++] = (uint8_t)v; b[n++] = (uint8_t)(v >> 8); b[n++] = (uint8_t)(v >> 16); b[n++] = (uint8_t)(v >> 24);
			b[n++] = g_pb[i].ch[k];
		}
	}
	uint32_t h = Sum(b, n);
	b[n++] = (uint8_t)h; b[n++] = (uint8_t)(h >> 8); b[n++] = (uint8_t)(h >> 16); b[n++] = (uint8_t)(h >> 24);
	Scramble(b, n);
	FILE *f = fopen(p, "wb");
	if (!f) { port_log("mission select: pbtimes.dat can't be written\n"); return; }
	fwrite(b, 1, n, f);
	fclose(f);
}

void Clock(char *out, size_t n, uint32_t frames) {
	uint32_t cs = frames * 100 / 60;
	_snprintf(out, n, "%02u:%02u.%02u", cs / 6000, cs / 100 % 60, cs % 100);
	out[n - 1] = 0;
}

void Build() {
	g_n = 0;
	for (int i = 0; i < kMenuMax; i++) {
		unsigned id = kMenu[i].id;
		if (id && !port_mission_exists(id)) {
			port_log("mission select: mssn%04u is not on the disc: left out\n", id);
			continue;
		}
		g_id[g_n] = (uint16_t)id;
		g_label[g_n] = kMenu[i].label;
		g_n++;
	}
	while (g_n > 0 && !g_label[g_n - 1][0]) g_n--;   // no gap at the end
	int k = 0;
	for (int i = 0; i < g_n; i++) k += g_id[i] != 0;
	port_log("mission select: %d missions (LB + RB at the title)\n", k);
}

} // namespace

extern "C" {

// ---- the menu (pause_menu.cpp's pages 2 and 3) -------------------------------------------------

// the title runs (the pause menu's too)
int host_title_running(void) { return g_titleFrames > 0; }

// LB + RB there: the menu may open (missions on the disc)
int host_mission_menu_ok(void) {
	if (g_n < 0) Build();
	return host_title_running() && g_n > 0;
}

int host_mission_count(void) { return g_n > 0 ? g_n : 0; }
const char *host_mission_label(int row) { return row >= 0 && row < g_n ? g_label[row] : ""; }
int host_mission_pickable(int row) { return row >= 0 && row < g_n && g_id[row] != 0; }
const char *host_mission_cans(int i) { return i >= 0 && i < 3 ? kCans[i] : ""; }

// the panel beside the menu: the personal bests of the mission on row (none: dashes); "" hides it
void host_mission_panel(int row) {
	if (row < 0) { g_xbox_side_title[0] = 0; return; }
	if (g_pbN < 0) PbLoad();
	unsigned id = row < g_n ? g_id[row] : 0;
	int i = 0;
	while (i < g_pbN && g_pb[i].id != id) i++;
	strcpy(g_xbox_side_title, "Personal Best");
	for (int k = 0; k < PB_TOP; k++) {
		if (id && i < g_pbN && k < g_pb[i].n) {
			char t[16];
			Clock(t, sizeof t, g_pb[i].fr[k]);
			_snprintf(g_xbox_side_rows[k], sizeof g_xbox_side_rows[k], "%s - %s", t, g_pb[i].ch[k] < 24 ? kNames[g_pb[i].ch[k]] : "?");
		} else {
			strcpy(g_xbox_side_rows[k], "------------------------");
		}
		g_xbox_side_rows[k][sizeof g_xbox_side_rows[k] - 1] = 0;
	}
}

// the pick: armed for the next NEW GAME
void host_mission_arm(int row, int cans) {
	if (!host_mission_pickable(row)) return;
	g_armedId = g_id[row];
	g_armedCans = cans;
	InterlockedExchange(&g_armed, 1);
	_snprintf(g_xbox_note, 96, "%s (%s) ready: choose NEW GAME", g_label[row], kCans[cans]);
	g_xbox_note[95] = 0;
	port_log("mission select: mssn%04u armed for the next new game, %s\n", g_armedId, kCans[cans]);
}

// each flip
void host_mission_frame(void) {
	if (g_titleFrames > 0) InterlockedDecrement(&g_titleFrames);
}

// ---- the game's side (port_mission.h) ----------------------------------------------------------

void __cdecl port_mission_title_offer(void) { InterlockedExchange(&g_titleFrames, 2); }

int __cdecl port_mission_take(unsigned *id, int *cans) {
	if (!InterlockedExchange(&g_armed, 0)) return 0;
	*id = g_armedId;
	*cans = g_armedCans;
	if (!strncmp(g_xbox_note + strlen(g_xbox_note) - (sizeof " ready: choose NEW GAME" - 1), " ready: choose NEW GAME", sizeof " ready: choose NEW GAME" - 1))
		g_xbox_note[0] = 0;
	return 1;
}

void __cdecl port_mission_disarm(void) {
	if (!InterlockedExchange(&g_armed, 0)) return;
	g_xbox_note[0] = 0;
	port_log("mission select: the pick dropped (a game started without it)\n");
}

int __cdecl port_mission_exists(unsigned id) {
	FILE *f = Open(id);
	if (!f) return 0;
	fclose(f);
	return 1;
}

int __cdecl port_mission_plan(unsigned id, PortMissionPlan *plan) {
	unsigned c = id / 100, m = id % 100;
	uint32_t par[16], own[128], need[64], set[64], cur[64], clr[32];
	int np = 0, no = 0, nn = 0, ns = 0, ncl = 0, entry = -1, spawn = -1;
	memset(plan, 0, sizeof *plan);
	plan->spawn = -1;
	if (m == 0 || (m >= 94 && m <= 97)) return 0;   // Garages, openings: as they are
	// its parents: missions of its chapter with an exit to it (and the entry they give)
	if (g_n < 0) Build();
	for (unsigned p = c * 100; p < c * 100 + 100 && np < 16; p++) {
		if (p == id) continue;
		FILE *f = Open(p);
		if (!f) continue;
		if (Exits(f, p, NULL, 0, id, &entry)) par[np++] = p;
		fclose(f);
	}
	if (!np) return 0;   // entered from nowhere in its chapter: as it is
	FILE *f = Open(id);
	if (!f) return 0;
	int n = LoadCmds(f);
	uint32_t outs[8];
	int nout = Exits(f, id, outs, 8, 0, NULL);
	fclose(f);
	// its own state: the chapter flags it writes itself are left alone
	for (int i = 0; i < n; i++)
		for (int k = 0; k < g_cmds[i].nw; k++)
			if ((g_cmds[i].w[k] & 7) == 1 && no < 128) own[no++] = g_cmds[i].w[k] & ~(1u << 19);
	// the chapter flags it tests for 1 that a parent may write: its immediate list's when entered in
	// place, all its lists' when it only goes back to one place (0481)
	for (int i = 0; i < n; i++) {
		const Cmd &k = g_cmds[i];
		if (!(entry < 0 && k.list == 0) && nout != 1) continue;
		for (int j = 0; j < k.nc; j++) {
			uint32_t w = k.c[j];
			if (!IsChapterOn(w) || Has(own, no, w & ~(1u << 19)) || Has(need, nn, w) || nn >= 64) continue;
			need[nn++] = w;
		}
	}
	// entered in place: the spawn its clear puts the player at
	if (entry < 0)
		for (int i = 0; i < n && spawn < 0; i++)
			if (g_cmds[i].op == 0xE5) spawn = (int)Le32(g_cmds[i].bytes + 0x14 + 4);
	// the chapter flags its clear waits for, and those of what leads to it (three steps back)
	{
		uint32_t mneed[64];
		int mn = 0;
		for (int i = 0; i < n; i++) {
			if (g_cmds[i].op != 0xE5) continue;
			for (int k = 0; k < g_cmds[i].nc; k++) {
				uint32_t w = g_cmds[i].c[k];
				if (!(w >> 19 & 1)) continue;
				if ((w & 7) == 1 && !Has(clr, ncl, w) && ncl < 32) clr[ncl++] = w;
				else if ((w & 7) == 0 && !Has(mneed, mn, w) && mn < 64) mneed[mn++] = w;
			}
		}
		for (int step = 0; step < 3; step++) {
			int had = mn;
			for (int i = 0; i < n; i++) {
				const Cmd &k = g_cmds[i];
				int writes = 0;
				for (int j = 0; j < k.nw && !writes; j++) writes = Has(mneed, had, k.w[j]);
				if (!writes) continue;
				for (int j = 0; j < k.nc; j++) {
					uint32_t w = k.c[j];
					if (!(w >> 19 & 1)) continue;
					if ((w & 7) == 1) { if (!Has(clr, ncl, w) && ncl < 32) clr[ncl++] = w; }
					else if ((w & 7) == 0 && !Has(mneed, mn, w) && mn < 64) mneed[mn++] = w;
				}
			}
			if (mn == had) break;
		}
	}
	// the parent command writing the most of the needed flags: one entry into the challenge
	for (int i = 0; i < np && nn; i++) {
		f = Open(par[i]);
		if (!f) continue;
		int pn = LoadCmds(f);
		fclose(f);
		for (int k = 0; k < pn; k++) {
			int nc = 0;
			for (int j = 0; j < g_cmds[k].nw; j++)
				if (Has(need, nn, g_cmds[k].w[j]) && nc < 64) cur[nc++] = g_cmds[k].w[j];
			if (nc > ns) { memcpy(set, cur, sizeof *cur * nc); ns = nc; }
		}
	}
	plan->spawn = entry >= 0 ? entry : spawn;
	if (id == 360) {   // the Sewage Facility's switches come after Garam joins (chapter flags 1 and 5)
		plan->words[plan->count++] = (1u << 19) | (1u << 3) | 1;
		plan->words[plan->count++] = (1u << 19) | (5u << 3) | 1;
	}
	for (int i = 0; i < ns && plan->count < 96; i++) plan->words[plan->count++] = set[i];
	for (int i = 0; i < ncl && plan->count < 96; i++) plan->words[plan->count++] = clr[i];
	for (size_t i = 0; i < sizeof kPlaces / sizeof *kPlaces; i++)
		if (kPlaces[i].id == id) {
			plan->has_place = 1;
			plan->place[0] = kPlaces[i].x; plan->place[1] = kPlaces[i].y; plan->place[2] = kPlaces[i].z;
			plan->yaw = kPlaces[i].yaw;
		}
	port_log("mission select: mssn%04u (from mssn%04u): spawn %d%s, %d chapter flag(s) set%s\n", id, np ? par[0] : 0,
	         plan->spawn, entry >= 0 ? " (its entry)" : " (entered in place)", plan->count, plan->has_place ? ", a start spot" : "");
	return 1;
}

void __cdecl port_mission_timer(unsigned frames, int big, int shown) {
	g_xbox_timer_big = big;
	if (!shown) { g_xbox_timer[0] = 0; return; }
	Clock(g_xbox_timer, sizeof g_xbox_timer, frames);
}

void __cdecl port_mission_best(unsigned id, unsigned frames, unsigned character) {
	if (g_pbN < 0) PbLoad();
	int i = 0;
	while (i < g_pbN && g_pb[i].id != id) i++;
	if (i == g_pbN) {
		if (g_pbN >= PB_MAX) return;
		memset(&g_pb[i], 0, sizeof g_pb[i]);
		g_pb[i].id = (uint16_t)id;
		g_pbN++;
	}
	int at = 0;
	while (at < g_pb[i].n && g_pb[i].fr[at] <= frames) at++;
	if (at >= PB_TOP) return;   // not in the five best
	for (int k = g_pb[i].n < PB_TOP ? g_pb[i].n : PB_TOP - 1; k > at; k--) {
		g_pb[i].fr[k] = g_pb[i].fr[k - 1];
		g_pb[i].ch[k] = g_pb[i].ch[k - 1];
	}
	g_pb[i].fr[at] = frames;
	g_pb[i].ch[at] = (uint8_t)(character < 24 ? character : 0xFF);
	if (g_pb[i].n < PB_TOP) g_pb[i].n++;
	port_log("mission select: mssn%04u: personal best #%d\n", id, at + 1);
	PbSave();
}

}

// ---- Early Test Runs (Roboy's test runs before the end of the story: JSRF/Menu/RoboyMenuFull.cpp) ---

static int s_testRuns = -1;

extern "C" int __cdecl port_early_testruns(void) {
	if (s_testRuns < 0) {
		const char *e = getenv("RECOMP_EARLY_TESTRUNS");
		s_testRuns = e && (!strcmp(e, "1") || !_stricmp(e, "story")) ? 1 : e && !_stricmp(e, "souls") ? 2 : 0;
		if (s_testRuns) port_log("early test runs: %s (RECOMP_EARLY_TESTRUNS)\n", s_testRuns == 1 ? "story" : "souls");
	}
	return s_testRuns;
}

extern "C" void __cdecl port_early_testruns_set(int mode) { s_testRuns = mode >= 0 && mode <= 2 ? mode : 0; }

