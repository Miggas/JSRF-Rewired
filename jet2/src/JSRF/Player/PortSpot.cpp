/* JSRF Rewired (port only, not part of the original game): the debug menu's Save Spot and Jump Back
(host/spot.cpp). Called by CPlayerInput::Exec0Default where the first player's pad is read, so the
player has control. The player is put at a spot as the game's teleporters and the respawn after a
fall do it: the start of its per-player block set and CPlayer::ResetAtStart. That stops it, ends
whatever it was doing, puts the camera behind it and forgets where it was, so that no gate between
the two places counts as crossed. */
#ifdef JSRF_PORT
#include "PlayerHelpers.hpp"
#include "../Mission/CMission.hpp"
#include "port_mission.h"
#include "port_spot.h"

void PortSpotUpdate(CPlayerInput * input) {
	CPlayer * player = (CPlayer *)g_lpActMan->GetAction(input->childActID);
	if (input->controllerIndex != 0 || player == NULL) {
		return;
	}
	PortSpot here, to;
	CMission * mission = (CMission *)g_lpActMan->GetAction(eACTID_MISSION);
	here.x = player->position.x;
	here.y = player->position.y;
	here.z = player->position.z;
	here.heading = player->angleY & 0xFFFF;
	here.mission = mission != NULL ? port_mission_id(mission->missionId >> 16, mission->missionId) : 0;
	here.section = player->racePathMember != NULL ? player->racePathMember->section : -1;
	// not in the second the screen fades out for the respawn (13 is the fall that starts the mission's
	// spot again), nor dead, winning or in an event
	UINT state = player->movementState;
	int canGo = state != MOVESTATE_DROWN && state != 13 && state != MOVESTATE_PIT && state != MOVESTATE_EVENT
	            && player->movementStateInSomeRange();
	if (!port_spot_update(&here, canGo, &to)) {
		return;
	}
	SomePerPlayerObjMember * start = input->playerMember;
	start->startSpeed = 0.0f;
	start->startPosMaybe.x = to.x;
	start->startPosMaybe.y = to.y;
	start->startPosMaybe.z = to.z;
	start->startAngleX = 0;
	start->startAngleMaybe = to.heading;
	start->startAngleZ = 0;
	player->ResetAtStart(start, input->willPlayVictoryDance);
	if (player->racePathMember != NULL && to.section >= 0 && to.mission == here.mission) {
		player->racePathMember->section = to.section;
	}
	player->StopLoopSound();
}
#endif
