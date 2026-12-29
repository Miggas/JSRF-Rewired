/* Port only: the sounds a player makes stay with them. The game moves a player's loops along (grinding, boosting)
but leaves the rest, voices and tricks, at the spot where they began, which with the sounds placed to the side as they
are now would swing away as the player skates on. A sound started at a player's own position is moved with it each frame
while it plays. */

#include "TrtSoundXbox.hpp"
#include "../Player/CPlayer.hpp"

struct FollowingSound {
	int     handle;   // -1: none
	eACTID  player;
};
static FollowingSound s_following[32];
static UINT s_next;

// A sound was started: kept if its place is a player's position itself
void PortSoundStarted(int handle, const D3DVECTOR * position) {
	static bool ready;
	if (!ready) {
		for (int i = 0; i < 32; i++) s_following[i].handle = -1;
		ready = true;
	}
	if (handle < 0) return;
	for (int i = 0; i < 32; i++) {   // the same sound begun again, perhaps by another
		if (s_following[i].handle == handle) s_following[i].handle = -1;
	}
	if (position == NULL) return;
	for (int id = eACTID_PLAYER_MIN; id <= eACTID_PLAYER_MAX; id++) {
		CPlayer * player = (CPlayer *)g_lpActMan->GetAction((eACTID)id);
		if (player == NULL || position != &player->position) continue;
		s_following[s_next].handle = handle;
		s_following[s_next].player = (eACTID)id;
		s_next = (s_next + 1) % 32;
		return;
	}
}

void PortPlayerSoundsFollow() {
	for (int i = 0; i < 32; i++) {
		FollowingSound * sound = &s_following[i];
		if (sound->handle < 0) continue;
		CPlayer * player = (CPlayer *)g_lpActMan->GetAction(sound->player);
		if (player == NULL || !IsSoundPlaying(sound->handle)) {
			sound->handle = -1;
			continue;
		}
		SetSoundPosition3D(sound->handle, &player->position);
	}
}
