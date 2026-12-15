/* JSRF Rewired (port only, not part of the original game): photo mode's side in the game, as
JSRF-Recomp's v313 (the game's holds and the camera's draw as JSRF-PC's photo mode found them,
spriteice/JSRF-PC: its findings only, no code taken). The controls, the legend and the photo are the
host's (port/host/photo_mode.cpp).

Asked for from the pause menu, it starts at the player camera's next draw (PlayerCamera::
DrawListDefault, phase 0x13), when that camera follows the one player and the game holds nothing (no
pause, event or frozen shot). Then:
  - The world is held by the game itself: its uncovered pause (CActMan::setUncoveredPauseNextFrame,
    the hold it takes at a mission's start), in which every object runs and draws its held ways, so
    nothing moves and the frame is still drawn. Should the game let it go, it is asked for again.
  - The camera flies: before the draw builds the view from the eye (cameraPosition) and the point
    looked at (cameraTarget), both are placed from photo mode's own eye and direction (the point 64
    ahead, so the view never turns over), and the skater's fade distance (eyeDistance) is set far,
    so the skater is drawn whole wherever the camera is. The stage's regions drawn are worked out
    from that eye by the same draw.
  - The 2D (the HUD, message windows, fades) is left out: the frame's draw skips its sorted 2D
    cameras (CActMan::drawSub, PortPhotoHides2D); the boost's effect is left out (host/boost.cpp).
Leaving puts the camera's eye, point and distance back as the game had them and lets the hold go. */
#ifdef JSRF_PORT
#include "PlayerCameraModes.hpp"
#include "port_play.h"
#include <math.h>
#include <string.h>

namespace {

enum { IDLE, HOLDING };
const float kLookAhead = 64.0f;
const float kSpeed = 2.0f;   // units a frame at full tilt

struct {
	int state;
	PlayerCamera * cam;
	float gameEye[3], gameLook[3], gameDistance;
	float pos[3], yaw, pitch;
	float startPos[3], startYaw, startPitch;
	unsigned askedAt, frames;
} s_ph;

void Direction(float yaw, float pitch, float * f) {
	f[0] = cosf(pitch) * sinf(yaw);
	f[1] = sinf(pitch);
	f[2] = cosf(pitch) * cosf(yaw);
}

int Free() {   // the game holds nothing, one player
	CActMan * m = g_lpActMan;
	return !m->m_bCoveredPause && !m->m_bEvent && !m->m_bFreezeCam && !m->m_bUncoveredPause
	    && m->GetGlobal(eGLOBAL_NUMBEROFPLAYERCAMERASALLOCATED) <= 1;
}

void Start(PlayerCamera * cam) {
	memcpy(s_ph.gameEye, cam->cameraPosition, sizeof s_ph.gameEye);
	memcpy(s_ph.gameLook, cam->cameraTarget, sizeof s_ph.gameLook);
	s_ph.gameDistance = cam->eyeDistance;
	float d[3];
	for (int k = 0; k < 3; k++) {
		s_ph.pos[k] = cam->cameraPosition[k];
		d[k] = cam->cameraTarget[k] - cam->cameraPosition[k];
	}
	float h = sqrtf(d[0] * d[0] + d[2] * d[2]);
	s_ph.yaw = atan2f(d[0], d[2]);
	s_ph.pitch = atan2f(d[1], h > 1e-6f ? h : 1e-6f);
	memcpy(s_ph.startPos, s_ph.pos, sizeof s_ph.pos);
	s_ph.startYaw = s_ph.yaw;
	s_ph.startPitch = s_ph.pitch;
	s_ph.cam = cam;
	s_ph.state = HOLDING;
	s_ph.askedAt = s_ph.frames;
	g_lpActMan->setUncoveredPauseNextFrame(TRUE);
	port_photo_started(1);
}

void Stop() {
	PlayerCamera * cam = s_ph.cam;
	memcpy(cam->cameraPosition, s_ph.gameEye, sizeof s_ph.gameEye);
	memcpy(cam->cameraTarget, s_ph.gameLook, sizeof s_ph.gameLook);
	cam->eyeDistance = s_ph.gameDistance;
	g_lpActMan->setUncoveredPauseNextFrame(FALSE);
	s_ph.state = IDLE;
	s_ph.cam = NULL;
	port_photo_stopped();
}

void Fly() {
	float lx, ly, rx, ry, up, speed, f[3], r[3];
	int reset, ix, iy;
	port_photo_input(&lx, &ly, &rx, &ry, &up, &speed, &reset);
	if (reset) {
		memcpy(s_ph.pos, s_ph.startPos, sizeof s_ph.pos);
		s_ph.yaw = s_ph.startYaw;
		s_ph.pitch = s_ph.startPitch;
		return;
	}
	PortCameraInvert(&ix, &iy);
	s_ph.yaw += rx * (ix ? -0.045f : 0.045f);
	s_ph.pitch += ry * (iy ? -0.035f : 0.035f);
	if (s_ph.pitch > 1.48f) s_ph.pitch = 1.48f;
	if (s_ph.pitch < -1.48f) s_ph.pitch = -1.48f;
	Direction(s_ph.yaw, s_ph.pitch, f);
	r[0] = cosf(s_ph.yaw); r[1] = 0.0f; r[2] = -sinf(s_ph.yaw);
	for (int k = 0; k < 3; k++)
		s_ph.pos[k] += (f[k] * ly + r[k] * lx) * kSpeed * speed;
	s_ph.pos[1] += up * kSpeed * speed;
}

void Place(PlayerCamera * cam) {
	float f[3];
	Direction(s_ph.yaw, s_ph.pitch, f);
	for (int k = 0; k < 3; k++) {
		cam->cameraPosition[k] = s_ph.pos[k];
		cam->cameraTarget[k] = s_ph.pos[k] + f[k] * kLookAhead;
	}
	cam->eyeDistance = 100.0f;   // the skater drawn whole
}

} // namespace

// At the camera's draw, before it builds the view (phase 0x13)
void PortPhotoCamera(PlayerCamera * cam) {
	s_ph.frames++;
	if (s_ph.state == IDLE) {
		if (!port_photo_want())
			return;
		if (!Free()) {
			port_photo_started(0);
			return;
		}
		Start(cam);
	} else if (cam != s_ph.cam) {
		return;
	} else if (!port_photo_want()) {
		Stop();
		return;
	} else {
		CActMan * m = g_lpActMan;
		// the game let the hold go (a fade of its own ending): asked for again
		if (!m->m_bUncoveredPause && !m->m_bUncoveredPauseNextFrame && s_ph.frames - s_ph.askedAt > 2u) {
			m->setUncoveredPauseNextFrame(TRUE);
			s_ph.askedAt = s_ph.frames;
		}
		Fly();
	}
	Place(cam);
}

// The frame's draw leaves out its sorted 2D cameras while photo mode holds the world
BOOL PortPhotoHides2D() {
	return s_ph.state == HOLDING;
}
#endif
