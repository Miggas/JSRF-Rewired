/* JSRF Decompilation: JSRF/Hud/MessageWindowCalls.cpp
Object 0x000FEA80-0x000FEC5F: eight global functions that find one of the
mission manager's drawing children by its id (0x1165 or 0x1163) and call a
method of it.

*/

#include "MessageWindowCalls.hpp"

#ifdef JSRF_PORT
// port: a text ends with "$r" and a zero; every reader goes on until it finds the two (printableStrLen).
// One of the missions' texts has no such end (mssn0514, Professor K on the terror drone, in English: its last
// page is "...on it.$a$r "), and what lies behind it, the same line in French, was read on into. Such a text
// is given the end the others have, "$r$e$r", in `out` (six more have it with a space behind: that goes);
// any other is returned as it is. Not one with an
// answer's codes ($s, $j): the line numbers behind those are plain bytes, which may be zero.
static char * EndedText(char * str, char * out, UINT size) {
	if (str == NULL) return str;
	UINT n = 0;
	for (; str[n] != 0; n++) {
		if (str[n] == '$' && (str[n + 1] == 's' || str[n + 1] == 'j')) return str;
	}
	if (n >= 2 && str[n - 2] == '$' && str[n - 1] == 'r') return str;
	while (n > 0 && str[n - 1] == ' ') n--;
	if (n + 7 > size) return str;
	memcpy(out, str, n);
	out[n] = 0;
	if (n >= 4 && memcmp(str + n - 4, "$e$r", 4) == 0) return out;
	if (n >= 2 && str[n - 2] == '$' && str[n - 1] == 'r') n -= 2;   // the last page's own end...
	if (n >= 2 && str[n - 2] == '$' && str[n - 1] == 'a') n -= 2;   // ...and its going on to a next one
	memcpy(out + n, "$r$e$r", 7);
	return out;
}
#endif

// Address: 0x000FEA80
// Status: matching
void setShowText(int kind, int iconCharacter, UINT charDelay, char * str, int canSkip) {
	CMessageWindowManager * manager = (CMessageWindowManager *)g_lpActMan->GetAction(eACTID_MISSIONMANAGERCHILD_0x1165);
	if (manager != NULL) {
#ifdef JSRF_PORT
		char ended[1024];   // the window copies its text
		str = EndedText(str, ended, sizeof(ended));
#endif
		manager->ShowKindMessage(kind, iconCharacter, charDelay, str, canSkip, NULL);
	}
}

// Address: 0x000FEAC0
// Status: matching
void ShowMessageWithResponses(int kind, int iconCharacter, UINT charDelay, char * str, BOOL canSkip, int * choices) {
	CMessageWindowManager * manager = (CMessageWindowManager *)g_lpActMan->GetAction(eACTID_MISSIONMANAGERCHILD_0x1165);
	if (manager != NULL) {
		manager->ShowKindMessage(kind, iconCharacter, charDelay, str, canSkip, choices);
	}
}

// Address: 0x000FEB00
// Status: matching
void SetManagerObjects(int kinds, DWORD unused, int make) {
	CMissionOverlay * manager = (CMissionOverlay *)g_lpActMan->GetAction(eACTID_MISSIONOVERLAY);
	if (manager != NULL) {
		manager->SetObjects(kinds, unused, make);
	}
}

// Address: 0x000FEB30
// Status: matching
void SetManagerKinds(UINT kinds, int on) {
	CMissionOverlay * manager = (CMissionOverlay *)g_lpActMan->GetAction(eACTID_MISSIONOVERLAY);
	if (manager != NULL) {
		manager->SetKinds(kinds, on);
	}
}

// Address: 0x000FEB60
// Status: matching
void ShowOverlay2Sub(eOVERLAY2 Type, UINT unused1, UINT unused2, int unused3) {
	CMissionOverlay * manager = (CMissionOverlay *)g_lpActMan->GetAction(eACTID_MISSIONOVERLAY);
	if (manager != NULL) {
		manager->ShowOverlay2(Type, unused1, unused2, unused3);
	}
}

// Address: 0x000FEB90
// Status: matching
// Makes the action 0x1168 (the pause window) as a child of the drawing child
// 0x1163 and covers the pause for the next frame.
void MakePauseWindow(int kind_MAYBE) {
	CActBase * manager = g_lpActMan->GetAction(eACTID_MISSIONOVERLAY);
	if (manager != NULL) {
		g_lpActMan->setCoveredPauseNextFrame(TRUE);
		new CPauseWindow(manager, eACTID_PAUSEWINDOW, (eACTFLAG)0x100, kind_MAYBE, 0);
	}
}

// Address: 0x000FEC10
// Status: matching
DWORD uncoveredPauseClosed_MAYBE() {
	CMissionOverlay * manager = (CMissionOverlay *)g_lpActMan->GetAction(eACTID_MISSIONOVERLAY);
	if (manager != NULL) {
		return manager->pauseWindowClosed;
	}
	return 0;
}

// Address: 0x000FEC30
// Status: matching
void AddManagerPoint(int pointId_MAYBE, D3DVECTOR * position) {
	CMissionOverlay * manager = (CMissionOverlay *)g_lpActMan->GetAction(eACTID_MISSIONOVERLAY);
	if (manager != NULL) {
		manager->AddPoint(pointId_MAYBE, position);
	}
}
