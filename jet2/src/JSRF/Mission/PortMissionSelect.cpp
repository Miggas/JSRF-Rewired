/* JSRF Rewired (port only, not part of the original game): the mission select's side in the game, as
JSRF-Recomp's v276-v301 (its chapter select's start from andeecollard's jsrf-recomp, MIT: NOTICE).
The list, the disc's mission files, the timer's text and the personal bests are the host's
(port/host/mission_select.cpp).

Starting. A NEW GAME after a mission was picked at the title starts that mission instead of the
opening (CActSequence::PrepareStoryOrVsMission, when the new game's chapter 1, mission 1 is about to
be made: PortMissionNewGame): the chapter is set as a chapter change sets it (its flags and counter
cleared); chapter 1 gets the flags its opening leaves, chapter 7 the clear of the held souls its hub
makes; every character is unlocked, and a pick in chapters 1-9 goes through the chapter's character
select (mssnCC95) first. The pick starts as its parent would start it (the spawn, the chapter flags:
the host's plan), and with the cans chosen.

Its script, as it loads (FileManager, right after resolveMissionBinPtrs: PortMissionLoaded):
  - endings: a win that plays a cutscene and goes on in the story ends with the cleared animation
    instead (13 missions, kConvs): the command becomes a mission_cleared (0xE5);
  - start cutscenes skipped: 0812's three, 0122's first (kSkips): their conditions never hold;
  - 0750's second phase clears before Professor K speaks (kWrites);
  - start spots chosen by hand (0451, 0751): the spawn record moved there.
Each change only when the command found is the one listed.

Ending. When the pick ends (any exit but a retry of itself before it is cleared, or another mission
running in its place), the game goes back to the title, as the quit window's Quit to Title does
(global 0x199 the title, the mission to its end state 0x63). Cleared: one of its blocking list's
mission_cleared commands has its conditions met.

The timer (top-left) counts the mission's updates while its script runs freely (state 0x0F, no
countdown holding the players: global 0x1B4); cutscenes and talks stop it; it stops for good at the
cleared screen or a race's results (shown big at the bottom middle after half a second); a fail or
a retry from the pause menu starts it from 0. A cleared time goes to the personal bests. In picked
races the game's own clock (CMissionClock, kinds 3 and 6) is hidden.

At the title, a countdown's hold on the players (global 0x1B4) left by a quit during it is let go
(the game's own bug: the character stayed stuck in the next missions). */
#ifdef JSRF_PORT
#include "CMission.hpp"
#include "../Files/SaveData.hpp"
#include "../Player/CPlayer.hpp"
#include "../Event/ActSequence.hpp"
#include "port_mission.h"
#include <math.h>
#include <string.h>

extern "C" void port_log(const char * fmt, ...);

namespace {

DWORD s_never = (1u << 19) | (511u << 3) | 0;   // mission[511] = 1: nothing sets it

struct Conv { WORD id; BYTE index, op, exit, managed; signed char spawn; };
const Conv kConvs[] = {   // in the blocking list
	{ 122, 2, 0xE3, 0, 0xB, -1 }, { 122, 1, 0xE6, 0, 0xB, -1 },
	{ 231, 2, 0xEE, 0, 0xB, -1 },
	{ 360, 11, 0xE3, 2, 0xB, -1 },
	{ 451, 2, 0xE3, 0, 0xB, 3 },
	{ 461, 1, 0xEE, 0, 0xB, -1 }, { 461, 2, 0xEE, 0, 0xB, -1 },
	{ 461, 3, 0xEE, 0, 0xB, -1 }, { 461, 4, 0xEE, 0, 0xB, -1 },
	{ 513, 2, 0xE3, 0, 0xF, -1 }, { 513, 3, 0xE6, 0, 0xF, -1 },
	{ 514, 1, 0xE3, 0, 0xB, 1 },
	{ 751, 1, 0xE3, 0, 0xB, 6 },
	{ 816, 1, 0xE3, 0, 0xB, 14 },
	{ 872, 1, 0xE3, 0, 0xB, 12 },
	{ 880, 1, 0xE3, 0, 0xB, 1 },
	{ 890, 1, 0xE3, 0, 0xB, -1 }, { 890, 2, 0xE6, 0, 0xB, -1 },
};
struct Skip { WORD id; BYTE index; int event; };
const Skip kSkips[] = {   // play_event (0xE3) in the immediate list
	{ 812, 5, 0x61 }, { 812, 6, 0x77 }, { 812, 7, 0x78 },
	{ 122, 3, 0x18 },
};
struct Write { WORD id; BYTE list, index, op; DWORD from, to; };
const Write kWrites[] = {
	// 0750's device sprayed (listener 4) wrote mission[115], which starts Professor K's lines, the
	// last setting mission[116] for the clear: it writes mission[116] at once
	{ 750, 1, 4, 0x0A, (1u << 19) | (115u << 3), (1u << 19) | (116u << 3) },
};
const WORD kRaces[] = { 112, 232, 666, 671, 721, 746 };

struct {
	unsigned pick;      // the picked mission (CC * 100 + MM), 0 none
	int live;           // its end goes back to the title
	unsigned charSelect;   // the pick, after the character select (0 none)
	int seen, cleared;
	int cans;           // 0 none, 1 twenty, 2 the most the character carries
	PortMissionPlan plan;
	unsigned placeId;
	MissionBin * bin;   // the pick's script as the loader made it (the mission's layout is set later)
	// cans
	CMission * cansMission;
	int cansLook, cansWait;
	// the timer
	CMission * timerMission;
	unsigned frames, since;
	int frozen, retry, saved;
} s_ms;

unsigned MissionId(UINT chapter, UINT mission) {
	chapter &= 0xFFFF;
	mission &= 0xFFFF;
	return mission >= 100 ? mission : chapter * 100 + mission;
}

// missions whose spawn faces away from the challenge: started in place, the player stands where its
// clear puts him, as the cleared animation wants him to face
const unsigned kTurned[] = { 816 };

void Setup(unsigned id) {
	PortMissionPlan * p = &s_ms.plan;
	s_ms.placeId = 0;
	if (!port_mission_plan(id, p))
		return;
	if (p->spawn >= 0)
		g_lpActMan->SetGlobal(eGLOBAL_SPAWNPOSINDEX_BASE, p->spawn);
	for (int i = 0; i < p->count; i++)
		g_SaveData.WriteStateFlag(p->words[i]);
	if (p->has_place)
		s_ms.placeId = id;
}

void BackToTitle(CMission * m, const char * why) {
	port_log("mission select: mssn%04u %s: back to the title\n", s_ms.pick, why);
	s_ms.live = 0;
	s_ms.seen = 0;
	g_lpActMan->SetGlobal(eGLOBAL_NEXTDIRECTORSWITCHERFUNC2, eSEQUENCE_PrepareTitle);
	m->nextSwitcherFunction = 0x63;
}

void ClearedCheck(CMission * m) {
	// only once the mission has taken the pick's script: before its setup the layout is not set
	MissionBin * bin = m->layout;
	if (s_ms.cleared || bin == NULL || bin != s_ms.bin) return;
	Cmd * cmds = (Cmd *)bin->blockingCmds.offset.p;
	for (UINT i = 0; i < bin->blockingCmds.count; i++)
		if (cmds[i].header.opcode == 0xE5
		    && g_SaveData.CheckFlagConditions((DWORD *)cmds[i].header.conditions.offset.p, cmds[i].header.conditions.count)) {
			s_ms.cleared = 1;
			port_log("mission select: mssn%04u cleared\n", s_ms.pick);
			return;
		}
}

void ExitCheck(CMission * m) {
	UINT st = m->nextSwitcherFunction;
	unsigned id = MissionId(m->chapter, m->idDigits34);
	if (s_ms.live && !s_ms.charSelect) {
		// another mission running in its place without an exit seen (a cutscene loading the next one,
		// 0513 -> 0514) ends it
		if (id == s_ms.pick) {
			s_ms.seen = 1;
		} else if (s_ms.seen && st < 0x5D && (m->idDigits34 & 0xFFFF) != 95) {
			BackToTitle(m, "was followed by another");
			return;
		}
	}
	// the character select's exit (to the Garage) goes to the pick instead
	if (s_ms.charSelect && (st == 0x5D || st == 0x5F || st == 0x61)
	    && ((m->idDigits34 & 0xFFFF) == 95 || m->nextIdDigits34 == s_ms.charSelect / 100 * 100)) {
		unsigned pick = s_ms.charSelect;
		s_ms.charSelect = 0;
		m->nextIdDigits34 = pick;
		port_log("mission select: character chosen: on to mssn%04u\n", pick);
		Setup(pick);
		return;
	}
	if (!s_ms.live) return;
	if (st < 0x5D) ClearedCheck(m);
	if (st != 0x5D && st != 0x5F && st != 0x61 && st != 0x65 && st != 0x67) return;
	if (st <= 0x61) {   // to a mission: the same one again before it is cleared is a retry
		UINT t = m->nextIdDigits34;
		if (!s_ms.cleared && (t == s_ms.pick || (t < 100 && t == s_ms.pick % 100 && (m->chapter & 0xFFFF) == s_ms.pick / 100)))
			return;
	}
	BackToTitle(m, "ended");
}

// player 0's character, NULL while there is none
CPlayer * Player0() {
	CPlayerInput * in = (CPlayerInput *)g_lpActMan->GetAction(eACTID_SOMEPLAYERSTATE_MIN);
	return in != NULL ? (CPlayer *)g_lpActMan->GetAction(in->childActID) : NULL;
}

// the cans: a second after the player is first there (the immediate list, which resets the
// player's counters, has run by then); again after a retry (a new mission object)
void Cans(CMission * m) {
	if (!s_ms.cans || s_ms.charSelect) return;
	if (m != s_ms.cansMission) { s_ms.cansMission = m; s_ms.cansLook = 3600; s_ms.cansWait = 0; return; }
	if (s_ms.cansLook > 0) {
		if (Player0() == NULL) {
			if (--s_ms.cansLook == 0) port_log("mission select: mssn%04u: no player to give cans to\n", s_ms.pick);
			return;
		}
		s_ms.cansLook = 0;
		s_ms.cansWait = 60;
		return;
	}
	if (s_ms.cansWait <= 0 || --s_ms.cansWait) return;
	CPlayer * pl = Player0();
	int want = s_ms.cans == 2 ? 999 : 20;
	if (pl == NULL || pl->cans >= (s_ms.cans == 2 ? pl->cansMax : want)) return;
	pl->setQuantities(want, -1, -1);   // kept to the most the character carries
	port_log("mission select: mssn%04u: %d cans (carries up to %d)\n", s_ms.pick, pl->cans, pl->cansMax);
}

void Timer(CMission * m) {
	UINT st = m->nextSwitcherFunction;
	if ((st >= 0x14 && st <= 0x17) || g_lpActMan->GetGlobal((eGLOBAL)0x19B)) s_ms.retry = 1;
	if (m != s_ms.timerMission) {
		if (s_ms.timerMission == NULL || s_ms.retry) {   // a new run (a phase of the same run keeps counting)
			s_ms.frames = 0;
			s_ms.frozen = s_ms.retry = s_ms.saved = 0;
			s_ms.since = 0;
		}
		s_ms.timerMission = m;
	}
	if (!s_ms.frozen) {
		if ((st >= 0x18 && st <= 0x1D) || (st >= 0x32 && st <= 0x37) || s_ms.cleared) {
			s_ms.frozen = 1;
			port_log("mission select: mssn%04u: time %u frames\n", s_ms.pick, s_ms.frames);
		} else if (st == 0x0F && !g_lpActMan->GetGlobal((eGLOBAL)0x1B4)) {
			s_ms.frames++;
		}
	}
	if (s_ms.frozen && s_ms.since < 30) s_ms.since++;
	if (s_ms.frozen && s_ms.cleared && !s_ms.saved) {
		s_ms.saved = 1;
		port_mission_best(s_ms.pick, s_ms.frames, g_lpActMan->GetGlobal(eGLOBAL_CHARID_P1));
	}
	port_mission_timer(s_ms.frames, s_ms.frozen, !(s_ms.frozen && s_ms.since < 30));
}

} // namespace

// The sequence's new game is about to make the stage of chapter 1, mission 1: the pick instead
void PortMissionNewGame() {
	unsigned id;
	int cans;
	if (g_lpActMan->GetGlobal(eGLOBAL_CHAPTER) != 1 || g_lpActMan->GetGlobal(eGLOBAL_MISSIONDIGITS34) != 1)
		return;
	if (!port_mission_take(&id, &cans))
		return;
	unsigned c = id / 100, m = id % 100;
	memset(&s_ms, 0, sizeof s_ms);
	s_ms.pick = id;
	s_ms.live = 1;
	s_ms.cans = cans;
	port_mission_timer(0, 0, 0);
	// the chapter's character select first, for a pick in chapters 1-9
	if (c >= 1 && c <= 9 && m != 0 && !(m >= 94 && m <= 97) && port_mission_exists(c * 100 + 95)) {
		s_ms.charSelect = id;
		m = 95;
	}
	// a chapter change: the chapter, its flags and its counter
	g_SaveData.m_SaveData.m_dwReturnChapterNo = c;
	g_SaveData.ClearStateFlags(eFLAGLIST_CHAPTER);
	g_SaveData.ResetTimer((eTIMER)1);
	if (c == 1 && m != 1) {   // what the new game's opening (0101) leaves, which chapter 1's hub tests
		static const DWORD words[] = {
			(1u << 19) | (0u << 3) | 1, (1u << 3) | 1, (1u << 19) | (2u << 3) | 1, (1u << 19) | (1u << 3) | 2,
			(20u << 3) | 2, (1u << 19) | (450u << 3) | 3, (1u << 19) | (455u << 3) | 3,
		};
		for (UINT k = 0; k < sizeof words / sizeof *words; k++) g_SaveData.WriteStateFlag(words[k]);
	}
	if (c == 7 && m != 0 && m != 94 && m != 95 && m != 96)   // what chapter 7's hub (0700) clears
		g_SaveData.ClearHeldSouls();
	g_lpActMan->SetGlobal(eGLOBAL_CHAPTER, c);
	g_lpActMan->SetGlobal(eGLOBAL_MISSIONDIGITS34, m);
	if (!s_ms.charSelect) Setup(id);
	for (int k = 0; k < 24; k++) g_SaveData.UnlockCharacter((ePLAYERCHARID)k);
	port_log("mission select: the new game starts mssn%02u%02u%s, every character unlocked, %s\n", c, m,
	         s_ms.charSelect ? " (the character select first)" : "", cans == 0 ? "no cans" : cans == 1 ? "20 cans" : "max cans");
}

// A mission's script, just loaded and its offsets made pointers (FileManager)
void PortMissionLoaded(MissionBin * bin, DWORD missionId) {
	unsigned id = MissionId(missionId >> 16, missionId & 0xFFFF);
	if (!s_ms.live || id != s_ms.pick || bin == NULL) return;
	s_ms.bin = bin;
	Cmd * blocking = (Cmd *)bin->blockingCmds.offset.p;
	Cmd * immediate = (Cmd *)bin->immediateCmds.offset.p;
	int spawn = (int)g_lpActMan->GetGlobal(eGLOBAL_SPAWNPOSINDEX_BASE);
	if (spawn < 0 || (UINT)spawn >= bin->coordinates.count) spawn = 0;
	int changed = 0;
	for (UINT i = 0; i < sizeof kConvs / sizeof *kConvs; i++) {
		const Conv & v = kConvs[i];
		if (v.id != id || v.index >= bin->blockingCmds.count) continue;
		Cmd & cmd = blocking[v.index];
		if (cmd.header.opcode != v.op) continue;
		cmd.header.opcode = 0xE5;   // mission_cleared: player 0, the spawn, the managed action, the exit, music 10
		cmd.args[0].i = 0;
		cmd.args[1].i = v.spawn >= 0 ? v.spawn : spawn;
		cmd.args[2].i = v.managed;
		cmd.args[3].i = v.exit;
		cmd.args[4].i = 0xA;
		cmd.args[5].i = 0;
		changed++;
	}
	for (UINT i = 0; i < sizeof kSkips / sizeof *kSkips; i++) {
		const Skip & k = kSkips[i];
		if (k.id != id || k.index >= bin->immediateCmds.count) continue;
		Cmd & cmd = immediate[k.index];
		if (cmd.header.opcode != 0xE3 || cmd.args[0].i != k.event) continue;
		cmd.header.conditions.offset.p = &s_never;   // never holds: the cutscene doesn't play
		cmd.header.conditions.count = 1;
		port_log("mission select: mssn%04u: start cutscene 0x%X skipped\n", id, k.event);
	}
	for (UINT i = 0; i < sizeof kWrites / sizeof *kWrites; i++) {
		const Write & w = kWrites[i];
		OffCnt * list = &bin->immediateCmds + w.list;
		if (w.id != id || w.index >= list->count) continue;
		Cmd & cmd = ((Cmd *)list->offset.p)[w.index];
		if (cmd.header.opcode != w.op) continue;
		DWORD * words = (DWORD *)cmd.header.writes.offset.p;
		for (UINT k = 0; k < cmd.header.writes.count; k++)
			if (words[k] == w.from) {
				words[k] = w.to;
				port_log("mission select: mssn%04u: command %u writes %08X now\n", id, w.index, w.to);
			}
	}
	if (s_ms.placeId == id && bin->coordinates.count > 0) {   // the start spot chosen by hand
		Coordinates * r = (Coordinates *)bin->coordinates.offset.p + spawn;
		const PortMissionPlan * p = &s_ms.plan;
		float a = p->yaw * 3.14159265f / 180.0f;
		r->startPos.x = p->place[0];
		r->startPos.y = p->place[1];
		r->startPos.z = p->place[2];
		r->startAngles[0] = 0;
		r->startAngles[1] = (int)(p->yaw * 65536.0f / 360.0f);
		r->startAngles[2] = 0;
		if (r->type == 2) {   // a pose and a target: the target 100 ahead
			r->endPos.x = p->place[0] + 100.0f * sinf(a);
			r->endPos.y = p->place[1];
			r->endPos.z = p->place[2] + 100.0f * cosf(a);
		}
		port_log("mission select: mssn%04u: the player starts at %.1f, %.1f, %.1f (spawn %d)\n", id, p->place[0],
		         p->place[1], p->place[2], spawn);
	}
	for (UINT i = 0; i < sizeof kTurned / sizeof *kTurned; i++) {
		if (kTurned[i] != id || (UINT)spawn >= bin->coordinates.count) continue;
		Coordinates * r = (Coordinates *)bin->coordinates.offset.p + spawn;
		int was = r->startAngles[1] & 0xFFFF;
		r->startAngles[1] = (was + 0x8000) & 0xFFFF;
		port_log("mission select: mssn%04u: spawn %d (kind %d) turned about, from %04X to %04X\n", id, spawn, (int)r->type,
		         was, r->startAngles[1]);
		if (r->type == COORDTYPE_STARTDEST) r->type = COORDTYPE_START;   // no skating off to a place now behind
	}
	if (changed) port_log("mission select: mssn%04u: %d ending command(s) now the cleared animation\n", id, changed);
}

// The mission's update (CMission::Exec0Default), before (0) and after (1) it: the exit is set
// from inside it
void PortMissionUpdate(CMission * m, int after) {
	if (!s_ms.live && !s_ms.charSelect) return;
	if (!after) {
		if (MissionId(m->chapter, m->idDigits34) == s_ms.pick) {
			Cans(m);
			if (s_ms.live) Timer(m);
		}
	}
	ExitCheck(m);
}

// Each step of the sequence: back at the title, nothing picked runs
void PortMissionSequence(UINT method) {
	if (method == eSEQUENCE_PrepareTitle || method == eSEQUENCE_WaitEndTitle) {
		if (s_ms.pick) {
			memset(&s_ms, 0, sizeof s_ms);
			port_mission_timer(0, 0, 0);
		}
		if (g_lpActMan->GetGlobal((eGLOBAL)0x1B4)) {   // a countdown's hold, left by a quit during it
			port_log("mission select: the countdown's hold on the players let go at the title\n");
			g_lpActMan->SetGlobal((eGLOBAL)0x1B4, 0);
		}
	}
	if (method == eSEQUENCE_WaitEndTitle)
		port_mission_title_offer();
	if (method == eSEQUENCE_WaitEndStoryOrVsMission)
		port_mission_disarm();   // a game started some other way (LOAD GAME): the pick no longer waits
}

// The game's clock (CMissionClock) in a picked race: the mission timer counts instead
BOOL PortMissionHideClock(int type) {
	if (!s_ms.live || (type != 3 && type != 6)) return FALSE;
	for (UINT i = 0; i < sizeof kRaces / sizeof *kRaces; i++)
		if (kRaces[i] == s_ms.pick) return TRUE;
	return FALSE;
}
#endif
