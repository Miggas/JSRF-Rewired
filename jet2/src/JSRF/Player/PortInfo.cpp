/* JSRF Rewired (port only, not part of the original game): what the debug menu's information box says
of the game: the mission and the first player, handed to the host once a frame (host/info_view.cpp,
which writes the lines). */
#ifdef JSRF_PORT
#include "PlayerHelpers.hpp"
#include "../Mission/CMission.hpp"
#include "../Stage/PortZones.hpp"
#include "port_info.h"
#include "port_mission.h"

void PortInfoUpdate(CPlayer * player) {
	if (!port_info_shown() || player == NULL || player->controllerIndex != 0) {
		return;
	}
	PortInfo info;
	CMission * mission = (CMission *)g_lpActMan->GetAction(eACTID_MISSION);
	info.mission = mission != NULL ? port_mission_id(mission->missionId >> 16, mission->missionId) : 0;
	info.x = player->position.x;
	info.y = player->position.y;
	info.z = player->position.z;
	info.heading = (float)(player->angleY & 0xFFFF) * (360.0f / 65536.0f);
	info.state = player->movementState;
	info.surface = player->surfaceFlags;
	info.rail = player->railFlags;
	info.inside = PortZonesAt(&player->position);
	info.crossed = PortGatesCrossed(player);
	port_info_set(&info);
}
#endif
