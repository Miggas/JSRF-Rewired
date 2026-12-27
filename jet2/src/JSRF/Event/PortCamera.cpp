/* JSRF Rewired (port only, not part of the original game): the camera on the right stick and the
camera kept out of walls, as JSRF-Recomp has them (its v265-v306 and v312z).

The right stick. The way of it is JuMatt's JetSetRadioFuture-Unleashed's ("the camera on the right
stick"; Copyright (c) 2026 sp00nz, MIT licence, the notice in NOTICE); the behaviour is
JSRF-Recomp's. After the camera is published for drawing (PlayerCamera::Exec1Default) the eye
(cameraPosition) is turned about the point looked at (cameraTarget), and the heading the skater's
controls go by (viewYaw) with it, so "up" on the left stick goes where the camera looks. Before the
camera's next update and publication both are put back, so the game's camera moves exactly as it
always did (if something else moved the eye in between, an event placing the camera, the turn is
dropped). The right stick turns it, moving or standing still (the game doesn't see the stick while
the camera has it, so its first-person look isn't used). Let go while moving, the view stays where it
was turned (the left / right turn is handed to the game's camera itself) and its height eases back;
standing still it stays turned until the skater moves. Setting off, the view follows the skater's way.
L puts it behind. Only the game's follow camera (modes 3, 4, 5, 9): not the cameras the stage places
(near a passage), conversations, the first-person look or split screen.
  RECOMP_CAM_ORBIT=0 the original camera; RECOMP_CAM_INVERT_X / _Y=1 inverted; RECOMP_CAM_SENS speed.

The walls (the findings are JSRF-PC's "default cam fix", spriteice/JSRF-PC, GPL: no code taken).
The game keeps its eye out of walls with one line, from the point it looks at to the eye. But the
picture starts at the near plane, a little ahead of the eye and as wide as the view, so a wall along
the view, the ground under it or a half pipe's curve can cut into the picture while the line stays
clear. In the follow modes the rectangle where the view starts is tested with the game's own line
test: lines from its middle to its corners. When a surface cuts across it the eye first moves
sideways, away from the surface, and if that doesn't clear it, comes in towards the point looked at
until the corners are clear. The eye's own line is tested too: for the right stick's eye always, for
the game's only where what it meets hides the whole view. Coming in is at once; going back out waits
a third of a second and then eases. Only the drawn eye is moved, after the game is done with it; the
distance the skater's fade reads (eyeDistance) goes with it.
  RECOMP_CAM_WALLS=0 off. */
#ifdef JSRF_PORT
#include "PlayerCameraModes.hpp"
#include "../Player/CPlayer.hpp"
#include "../Stage/CSysColiManager.hpp"
#include "../../MUSASHI/CMGameGL.hpp"
#include "port_screen.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

extern "C" void port_log(const char * fmt, ...);
extern "C" void __cdecl port_cam_stick(float * rx, float * ry, int * lt);   // host/xbox_xapi.cpp
extern "C" void __cdecl port_cam_take(unsigned ms);

/* ---- the right stick -------------------------------------------------------------------------- */

#define RCAM_CURVE(x) ((x) * sqrtf(fabsf(x)))
#define RCAM_YAW     2.6f       // radians a second at full deflection
#define RCAM_PITCH   1.4f
#define RCAM_PMAX    0.6f
#define RCAM_EL_MIN  -0.30f
#define RCAM_EL_MAX  1.2f
#define RCAM_HOLD    1.0f       // seconds after the stick is let go
#define RCAM_TAU     0.4f       // then eased back: e-fold time
#define RCAM_MOVING  4.0f       // units a second: the skater counts as moving
#define RCAM_PI      3.14159265f

static struct {
	int on, invX, invY;
	float sens;
	float rx, ry;
	int lt;
	float yaw, pitch, idle;
	float followT;              // seconds left of following the skater's way
	float mvx, mvz;             // the skater's movement, smoothed (units a second)
	float view;                 // the view's direction while following, radians
	int haveView;
	int commit;                 // hand the left / right turn to the game's camera
	float setoffT;              // seconds since setting off, counting down
	int wasTurning, wasMoving;
	unsigned frames, lastFrame;
	PlayerCamera * cam;
	float gameEye[3], ourEye[3];
	DWORD gameHd, ourHd;
	int applied;
	float ppos[3], speed;
	int havePos;
} s_rcam = { -1 };

static int Single() {
	return g_lpActMan->GetGlobal(eGLOBAL_NUMBEROFPLAYERCAMERASALLOCATED) <= 1;
}

static void RcamOnRead();

// photo mode's turn is inverted as the right stick's camera is (PortPhoto.cpp)
void PortCameraInvert(int * x, int * y) {
	RcamOnRead();
	*x = s_rcam.invX;
	*y = s_rcam.invY;
}

// the settings menu's (host/settings_menu.cpp): taken at once; turned off, the turn goes at the
// camera's next update
extern "C" void __cdecl port_camera_set(int on, int invertX, int invertY, float speed) {
	RcamOnRead();
	s_rcam.on = on;
	s_rcam.invX = invertX;
	s_rcam.invY = invertY;
	s_rcam.sens = speed > 0.0f && speed < 20.0f ? speed : 1.0f;
}

static int RcamOn() {
	RcamOnRead();
	return s_rcam.on;
}

static void RcamOnRead() {
	if (s_rcam.on < 0) {
		const char * e = getenv("RECOMP_CAM_ORBIT");
		const char * ix = getenv("RECOMP_CAM_INVERT_X");
		const char * iy = getenv("RECOMP_CAM_INVERT_Y");
		const char * se = getenv("RECOMP_CAM_SENS");
		s_rcam.on = !(e && e[0] == '0');
		s_rcam.invX = ix && ix[0] == '1';
		s_rcam.invY = iy && iy[0] == '1';
		s_rcam.sens = se ? (float)atof(se) : 1.0f;
		if (!(s_rcam.sens > 0.0f && s_rcam.sens < 20.0f)) s_rcam.sens = 1.0f;
		port_log("camera on the right stick: %s (jsrf_rewired.ini camera)\n", s_rcam.on ? "on" : "off");
	}
}

static DWORD Heading(DWORD hd, float yaw) {
	return (DWORD)(int)(short)(unsigned short)((int)hd + (int)lrintf(yaw * (65536.0f / (2.0f * RCAM_PI))));
}

// Before the camera's update and its publication: what it published, back
static void RcamRestore(PlayerCamera * cam) {
	if (!s_rcam.applied) return;
	s_rcam.applied = 0;
	if (cam != s_rcam.cam) return;
	if (memcmp(cam->cameraPosition, s_rcam.ourEye, 12)) {   // something else placed the camera
		s_rcam.yaw = s_rcam.pitch = 0.0f;
		return;
	}
	memcpy(cam->cameraPosition, s_rcam.gameEye, 12);
	if (cam->viewYaw == s_rcam.ourHd)
		cam->viewYaw = s_rcam.gameHd;
}

static void Turn(D3DVECTOR * eye, D3DVECTOR * at, float c, float sn) {
	float vx = eye->x - at->x, vz = eye->z - at->z;
	eye->x = at->x + vx * c + vz * sn;
	eye->z = at->z + vz * c - vx * sn;
}

// Right after the publication: the turn worked out from the stick, and made
static void RcamApply(PlayerCamera * cam) {
	float rx, ry, dt, e[3], t[3], v[3], h, len, ca, sa;
	unsigned frames;
	int ok, moving, lt;
	port_cam_stick(&rx, &ry, &lt);
	s_rcam.rx = s_rcam.invX ? -rx : rx;
	s_rcam.ry = s_rcam.invY ? -ry : ry;
	s_rcam.lt = lt;
	frames = s_rcam.lastFrame ? s_rcam.frames - s_rcam.lastFrame : 0u;
	if (frames > 6u) frames = 6u;
	s_rcam.lastFrame = s_rcam.frames;
	dt = (float)frames * (1.0f / 60.0f);

	// the skater's speed, from the character the camera follows
	moving = 0;
	CPlayer * who = (CPlayer *)cam->getParentAction();
	if (who != NULL) {
		float p[3] = { who->position.x, who->position.y, who->position.z };
		if (s_rcam.havePos && dt > 0.0f) {
			float dx = p[0] - s_rcam.ppos[0], dy = p[1] - s_rcam.ppos[1], dz = p[2] - s_rcam.ppos[2];
			float sp = sqrtf(dx * dx + dy * dy + dz * dz) / dt, a = dt * 6.0f;
			if (sp > 2000.0f) { sp = 0.0f; dx = dz = 0.0f; }   // a teleport, a respawn
			if (a > 1.0f) a = 1.0f;
			s_rcam.speed += (sp - s_rcam.speed) * a;
			s_rcam.mvx += (dx / dt - s_rcam.mvx) * a;
			s_rcam.mvz += (dz / dt - s_rcam.mvz) * a;
		}
		memcpy(s_rcam.ppos, p, 12);
		s_rcam.havePos = 1;
		moving = s_rcam.speed > RCAM_MOVING;
	}

	// setting off from standing still: the left / right turn is handed to the game's camera, up /
	// down eases back quicker
	if (moving && !s_rcam.wasMoving && s_rcam.rx == 0.0f && s_rcam.ry == 0.0f) {
		s_rcam.idle = RCAM_HOLD;
		s_rcam.commit = s_rcam.yaw != 0.0f;
		s_rcam.setoffT = 0.6f;
	}
	s_rcam.wasMoving = moving;
	// only the game's follow camera (modes 3, 4, 5, 9); not the cameras placed in the stage (mode
	// 10, near a passage), the big graffiti's (13), conversations (12), the first-person look (14)
	// and the rest
	ok = cam->mode == 3 || cam->mode == 4 || cam->mode == 5 || cam->mode == 9;
	port_cam_take(ok ? 250 : 0);
	if (!ok || s_rcam.lt) {
		s_rcam.yaw = s_rcam.pitch = 0.0f;
		s_rcam.idle = 0.0f;
		s_rcam.followT = 0.0f;
		s_rcam.commit = 0;
	} else if (s_rcam.rx != 0.0f || s_rcam.ry != 0.0f) {
		s_rcam.yaw += RCAM_CURVE(s_rcam.rx) * RCAM_YAW * s_rcam.sens * dt;
		s_rcam.pitch += RCAM_CURVE(s_rcam.ry) * RCAM_PITCH * s_rcam.sens * dt;
		s_rcam.idle = 0.0f;
		s_rcam.followT = 0.0f;
		s_rcam.commit = 0;
	} else if (moving) {
		// the stick let go while moving: the view stops where it is (the turn handed to the game's
		// camera at once); up / down eases back to the game's height
		if (s_rcam.wasTurning) {
			s_rcam.commit = s_rcam.yaw != 0.0f;
			s_rcam.followT = 0.0f;
			s_rcam.idle = RCAM_HOLD;
		}
		s_rcam.idle += dt;
		if (s_rcam.followT > 0.0f) {
			// the view along the skater's way, once he is clearly going somewhere
			float hs = sqrtf(s_rcam.mvx * s_rcam.mvx + s_rcam.mvz * s_rcam.mvz);
			if (hs > 8.0f) {
				float way = atan2f(s_rcam.mvx, s_rcam.mvz);
				float camd = atan2f(cam->cameraTarget[0] - cam->cameraPosition[0], cam->cameraTarget[2] - cam->cameraPosition[2]);
				float d, gap;
				if (!s_rcam.haveView) { s_rcam.view = camd + s_rcam.yaw; s_rcam.haveView = 1; }
				d = way - s_rcam.view;
				while (d > RCAM_PI) d -= 2.0f * RCAM_PI;
				while (d < -RCAM_PI) d += 2.0f * RCAM_PI;
				s_rcam.view += d * (1.0f - expf(-dt / 0.2f));
				gap = s_rcam.view - camd;
				while (gap > RCAM_PI) gap -= 2.0f * RCAM_PI;
				while (gap < -RCAM_PI) gap += 2.0f * RCAM_PI;
				s_rcam.yaw = gap;
				if (fabsf(gap) < 0.05f) { s_rcam.yaw = 0.0f; s_rcam.followT = 0.0f; }   // caught up
			}
			s_rcam.followT -= dt;
			if (s_rcam.followT < 0.0f) s_rcam.followT = 0.0f;
		}
		if (s_rcam.idle > RCAM_HOLD) {
			float k = expf(-dt / RCAM_TAU), kp = s_rcam.setoffT > 0.0f ? expf(-dt / 0.1f) : k;
			if (s_rcam.followT <= 0.0f && !s_rcam.commit) s_rcam.yaw *= k;
			s_rcam.pitch *= kp;
		}
		if (s_rcam.setoffT > 0.0f) s_rcam.setoffT -= dt;
	}                                           // standing still: kept
	s_rcam.wasTurning = ok && !s_rcam.lt && (s_rcam.rx != 0.0f || s_rcam.ry != 0.0f);
	while (s_rcam.yaw > RCAM_PI) s_rcam.yaw -= 2.0f * RCAM_PI;
	while (s_rcam.yaw < -RCAM_PI) s_rcam.yaw += 2.0f * RCAM_PI;
	if (s_rcam.pitch > RCAM_PMAX) s_rcam.pitch = RCAM_PMAX;
	if (s_rcam.pitch < -RCAM_PMAX) s_rcam.pitch = -RCAM_PMAX;
	if (fabsf(s_rcam.yaw) < 1e-4f && fabsf(s_rcam.pitch) < 1e-4f) s_rcam.yaw = s_rcam.pitch = 0.0f;

	if (ok && s_rcam.commit) {
		// the game's camera takes the left / right turn as its own: its follow mode keeps where it
		// is in pos (eye) and target, eases them towards where it wants to be and copies them to
		// trackingCameraPos / fpCameraPos, which the publication copies to cameraPosition /
		// cameraTarget. Turning pos about target turns the camera itself, so it carries on
		// following the skater from the new angle; the copies are turned too, for this frame.
		float c = cosf(s_rcam.yaw), sn = sinf(s_rcam.yaw);
		Turn(&cam->pos, &cam->target, c, sn);
		Turn(&cam->trackingCameraPos, &cam->fpCameraPos, c, sn);
		Turn((D3DVECTOR *)cam->cameraPosition, (D3DVECTOR *)cam->cameraTarget, c, sn);
		cam->viewYaw = Heading(cam->viewYaw, s_rcam.yaw);
		s_rcam.yaw = 0.0f;
		s_rcam.commit = 0;
		s_rcam.followT = 0.0f;
	}
	if (!ok || (s_rcam.yaw == 0.0f && s_rcam.pitch == 0.0f))
		return;

	// the eye about the point looked at: turned so the view turns right for a positive yaw, then
	// raised or lowered (looking up lowers it), never past where the game put it
	memcpy(e, cam->cameraPosition, 12);
	memcpy(t, cam->cameraTarget, 12);
	memcpy(s_rcam.gameEye, e, 12);
	v[0] = e[0] - t[0]; v[1] = e[1] - t[1]; v[2] = e[2] - t[2];
	ca = cosf(s_rcam.yaw); sa = sinf(s_rcam.yaw);
	{
		float x = v[0] * ca + v[2] * sa, z = v[2] * ca - v[0] * sa;
		v[0] = x; v[2] = z;
	}
	h = sqrtf(v[0] * v[0] + v[2] * v[2]);
	len = sqrtf(h * h + v[1] * v[1]);
	if (s_rcam.pitch != 0.0f && h > 1e-3f && len > 1e-3f) {
		float el = atan2f(v[1], h), lo = el < RCAM_EL_MIN ? el : RCAM_EL_MIN,
		      hi = el > RCAM_EL_MAX ? el : RCAM_EL_MAX, el2 = el - s_rcam.pitch;
		if (el2 < lo) el2 = lo;
		if (el2 > hi) el2 = hi;
		v[1] = len * sinf(el2);
		v[0] *= len * cosf(el2) / h;
		v[2] *= len * cosf(el2) / h;
	}
	e[0] = t[0] + v[0]; e[1] = t[1] + v[1]; e[2] = t[2] + v[2];
	memcpy(cam->cameraPosition, e, 12);
	memcpy(s_rcam.ourEye, e, 12);
	s_rcam.gameHd = cam->viewYaw;
	s_rcam.ourHd = Heading(s_rcam.gameHd, s_rcam.yaw);
	cam->viewYaw = s_rcam.ourHd;
	s_rcam.cam = cam;
	s_rcam.applied = 1;
}

/* ---- the walls -------------------------------------------------------------------------------- */

#define CW_HOLD  20             // frames before going back out
#define CW_EASE  0.1            // then this share of the way a frame
#define CW_TRIES 3

static int g_cwOn = -1;

// How much of the line from a to b is open: 1 clear, else the share up to the nearest surface
static double CwLine(PlayerCamera * cam, const double a[3], const double b[3]) {
	D3DVECTOR pa, pb;
	SegmentHits hits;
	void * found;
	pa.x = (float)a[0]; pa.y = (float)a[1]; pa.z = (float)a[2];
	pb.x = (float)b[0]; pb.y = (float)b[1]; pb.z = (float)b[2];
	if (!g_collisionManager.TraceSegment(&cam->stageQuery.results, &pa, &pb, &hits, 0x33B7, -1))
		return 1.0;
	const D3DVECTOR * p;
	if (g_collisionManager.NearestContact(&hits, &found))
		p = found != NULL ? &((SegmentObjectHit *)found)->point : NULL;
	else
		p = found != NULL ? &((SegmentStageHit *)found)->point : NULL;
	if (p == NULL)
		return 1.0;
	double ab2 = 0, along = 0, q[3] = { p->x, p->y, p->z };
	for (int k = 0; k < 3; k++) {
		ab2 += (b[k] - a[k]) * (b[k] - a[k]);
		along += (q[k] - a[k]) * (b[k] - a[k]);
	}
	if (!(ab2 > 0))
		return 1.0;
	along /= ab2;
	return along < 0 ? 0 : along > 1 ? 1 : along;
}

struct CwView {
	double tgt[3], u[3], d;     // the point looked at; eye - tgt; its length
	double f[3], r[3], up[3];   // forward, right, up
	double ahead, hw, hh;       // where the view starts: that far ahead, that wide and high
};

static int CwFrame(CwView * v, const float tgt[3], const float eye[3]) {
	for (int k = 0; k < 3; k++) {
		v->tgt[k] = tgt[k];
		v->u[k] = eye[k] - tgt[k];
	}
	v->d = sqrt(v->u[0] * v->u[0] + v->u[1] * v->u[1] + v->u[2] * v->u[2]);
	if (!(v->d > 1e-3))
		return 0;
	for (int k = 0; k < 3; k++) v->f[k] = -v->u[k] / v->d;
	double rl = sqrt(v->f[0] * v->f[0] + v->f[2] * v->f[2]);
	if (!(rl > 1e-6))
		return 0;               // looking straight up or down
	v->r[0] = v->f[2] / rl; v->r[1] = 0; v->r[2] = -v->f[0] / rl;
	v->up[0] = v->f[1] * v->r[2] - v->f[2] * v->r[1];
	v->up[1] = v->f[2] * v->r[0] - v->f[0] * v->r[2];
	v->up[2] = v->f[0] * v->r[1] - v->f[1] * v->r[0];
	// the near plane, as wide as the view on the screen (wider than 4:3 on a wide one)
	float n = g_pMGameGLInterface->nearZ, t = g_pMGameGLInterface->halfFovTangent;
	if (!(n > 0.001f && n < 100.0f && t > 0.05f && t < 10.0f))
		return 0;
	v->ahead = n;
	v->hw = n * t * (double)port_screen_width() / 640.0;
	v->hh = n * t * 0.75;
	return 1;
}

// A point of the view's start: the eye at share s of its distance, moved across by p, then `ahead`
// forward and (x, y) of the rectangle; with front 0, at the eye's own place instead
static void CwPoint(const CwView * v, double s, const double p[3], int front, double x, double y, double out[3]) {
	for (int k = 0; k < 3; k++)
		out[k] = v->tgt[k] + s * v->u[k] + (p ? p[k] : 0) + (front ? v->ahead * v->f[k] : 0)
		         + x * v->r[k] + y * v->up[k];
}

static const double g_cwX[4] = { -1, 1, -1, 1 }, g_cwY[4] = { -1, -1, 1, 1 };

// Lines from the middle of the view's start to its corners: the least of them, each kept in t
static double CwCuts(PlayerCamera * cam, const CwView * v, double s, const double p[3], double t[4]) {
	double mid[3], cor[3], least = 1.0;
	CwPoint(v, s, p, 1, 0, 0, mid);
	for (int i = 0; i < 4; i++) {
		CwPoint(v, s, p, 1, g_cwX[i] * v->hw, g_cwY[i] * v->hh, cor);
		t[i] = CwLine(cam, mid, cor);
		if (t[i] < least) least = t[i];
	}
	return least;
}

// How far out the eye may be (a share of its distance) and how far across it moves there. ownLine:
// test the eye's line as it is (the right stick's eye); else only when what it meets hides the view
static double CwClear(PlayerCamera * cam, const CwView * v, int ownLine, double push[3]) {
	double t[4], p[3] = { 0, 0, 0 }, end[3], s0, floor_, reach;
	int i, k, n;
	push[0] = push[1] = push[2] = 0;
	for (k = 0; k < 3; k++) end[k] = v->tgt[k] + v->u[k];
	s0 = CwLine(cam, v->tgt, end);
	if (s0 < 1 && !ownLine) {
		// the game put the eye here with its own test: left unless no line beside the eye's, a
		// view's width across, gets through either (the eye behind a surface wider than the view)
		for (i = 0; i < 4 && s0 < 1; i++) {
			double a[3], b[3];
			for (k = 0; k < 3; k++) {
				double side = g_cwX[i] * v->hw * v->r[k] + g_cwY[i] * v->hh * v->up[k];
				a[k] = v->tgt[k] + side;
				b[k] = end[k] + v->ahead * v->f[k] + side;
			}
			if (CwLine(cam, a, b) >= 1)
				s0 = 1;
		}
	}
	// never so near that the view starts at or behind the point looked at
	reach = sqrt(v->ahead * v->ahead + v->hw * v->hw + v->hh * v->hh);
	floor_ = (v->ahead + reach) / v->d;
	if (floor_ >= 1)
		return 1;               // the game's own eye that near: left
	if (s0 < floor_)
		return floor_;
	if (CwCuts(cam, v, s0, NULL, t) >= 1)
		return s0;
	// across: away from each corner that is cut, by how far short of it the surface is
	for (n = 0; n < CW_TRIES; n++) {
		double step[3] = { 0, 0, 0 }, mid[3];
		for (i = 0; i < 4; i++)
			if (t[i] < 1)
				for (k = 0; k < 3; k++)
					step[k] -= (1 - t[i]) * (g_cwX[i] * v->hw * v->r[k] + g_cwY[i] * v->hh * v->up[k]);
		if (step[0] == 0 && step[1] == 0 && step[2] == 0)
			break;              // cut alike on both sides
		for (k = 0; k < 3; k++) p[k] += step[k];
		CwPoint(v, s0, p, 1, 0, 0, mid);
		if (CwLine(cam, v->tgt, mid) < 1)
			break;              // the move itself goes into something
		if (CwCuts(cam, v, s0, p, t) >= 1) {
			memcpy(push, p, sizeof p);
			return s0;
		}
	}
	// in: until lines from the point looked at to the corners are clear
	{
		double s = s0;
		for (n = 0; n < CW_TRIES && s >= floor_; n++) {
			double open = 1.0, cor[3];
			for (i = 0; i < 4; i++) {
				CwPoint(v, s, NULL, 1, g_cwX[i] * v->hw, g_cwY[i] * v->hh, cor);
				double o = CwLine(cam, v->tgt, cor);
				if (o < open) open = o;
			}
			if (open >= 1)
				return s;
			s = s * open - (1 - open) * reach / v->d;
		}
	}
	return s0;
}

// From frame to frame, per camera
struct CwKeep {
	PlayerCamera * cam;
	UINT mode;
	unsigned seen;
	double share, push[3];
	int shareWait, pushWait;
};
static CwKeep g_cwKeep[4];

static CwKeep * CwState(PlayerCamera * cam, UINT mode) {
	static unsigned now;
	int i, old = 0;
	now++;
	for (i = 0; i < 4; i++) {
		if (g_cwKeep[i].cam == cam && g_cwKeep[i].seen) break;
		if (g_cwKeep[i].seen < g_cwKeep[old].seen) old = i;
	}
	if (i == 4) {
		i = old;
		g_cwKeep[i].cam = cam;
		g_cwKeep[i].mode = ~mode;
	}
	if (g_cwKeep[i].mode != mode || now - g_cwKeep[i].seen > 30) {
		// a new mode, or not seen for half a second: start again
		g_cwKeep[i].mode = mode;
		g_cwKeep[i].share = 1;
		g_cwKeep[i].shareWait = CW_HOLD;
		memset(g_cwKeep[i].push, 0, sizeof g_cwKeep[i].push);
		g_cwKeep[i].pushWait = CW_HOLD;
	}
	g_cwKeep[i].seen = now;
	return &g_cwKeep[i];
}

// In at once; out after the hold, by degrees
static double CwEaseShare(CwKeep * w, double want) {
	if (want < w->share) {
		w->share = want;
		w->shareWait = 0;
	} else if (w->shareWait < CW_HOLD) {
		w->shareWait++;
	} else {
		w->share += (want - w->share) * CW_EASE;
		if (want - w->share < 1e-4) w->share = want;
	}
	return w->share;
}

// Across the same way: last frame's move kept while it still clears the view (or what is needed
// now, when it doesn't), then eased to what is needed
static void CwEasePush(PlayerCamera * cam, CwKeep * w, const CwView * v, double s, const double need[3], double out[3]) {
	double t[4], diff = 0;
	int k, needed = need[0] != 0 || need[1] != 0 || need[2] != 0;
	for (k = 0; k < 3; k++) diff += fabs(need[k] - w->push[k]);
	if (diff < 1e-6) {
		w->pushWait = CW_HOLD;
	} else if (needed && CwCuts(cam, v, s, w->push, t) < 1) {
		memcpy(w->push, need, sizeof w->push);   // last frame's no longer clears it
		w->pushWait = 0;
	} else if (w->pushWait < CW_HOLD) {
		w->pushWait++;
	} else {
		for (k = 0; k < 3; k++) w->push[k] += (need[k] - w->push[k]) * CW_EASE;
		if (fabs(w->push[0]) + fabs(w->push[1]) + fabs(w->push[2]) < 1e-4 && !needed)
			memset(w->push, 0, sizeof w->push);
	}
	memcpy(out, w->push, sizeof w->push);
}

// After the publication (and the right stick's turn): the drawn eye kept out of walls. Returns 1
// when the eye moved.
static int CwApply(PlayerCamera * cam, int ownLine) {
	if (g_cwOn < 0) {
		const char * e = getenv("RECOMP_CAM_WALLS");
		g_cwOn = !(e && e[0] == '0');
		port_log("camera kept out of walls: %s (jsrf_rewired.ini camera_walls)\n", g_cwOn ? "on" : "off");
	}
	if (!g_cwOn)
		return 0;
	UINT mode = cam->mode;
	if (mode != 3 && mode != 4 && mode != 5 && mode != 9)
		return 0;               // the follow camera's modes only
	float * eye = cam->cameraPosition, * tgt = cam->cameraTarget;
	CwView v;
	if (!CwFrame(&v, tgt, eye))
		return 0;
	CwKeep * w = CwState(cam, mode);
	double need[3], push[3];
	double open = CwClear(cam, &v, ownLine, need);
	double s = CwEaseShare(w, open);
	if (s < open) {
		// still in from before: what the view needs there
		double scaled[3];
		CwView vs = v;
		for (int k = 0; k < 3; k++) vs.u[k] = v.u[k] * s;
		vs.d = v.d * s;
		double there = CwClear(cam, &vs, 1, scaled);
		if (there < 1) s = CwEaseShare(w, s * there);
		memcpy(need, scaled, sizeof need);
	}
	CwEasePush(cam, w, &v, s, need, push);
	if (s >= 1 && push[0] == 0 && push[1] == 0 && push[2] == 0)
		return 0;
	for (int k = 0; k < 3; k++)
		eye[k] = (float)(v.tgt[k] + v.u[k] * s + push[k]);
	double dx = eye[0] - tgt[0], dy = eye[1] - tgt[1], dz = eye[2] - tgt[2];
	cam->eyeDistance = (float)sqrt(dx * dx + dy * dy + dz * dz);
	return 1;
}

/* ---- the hooks -------------------------------------------------------------------------------- */

// At the start of the camera's update (Exec0Default)
void PortCameraUpdate(PlayerCamera * cam) {
	if (RcamOn() && Single()) {
		s_rcam.frames++;
		RcamRestore(cam);
	} else if (s_rcam.applied) {   // turned off in the settings menu: the game's camera back
		RcamRestore(cam);
		s_rcam.yaw = s_rcam.pitch = 0.0f;
	}
}

// Before the publication (Exec1Default)
void PortCameraBeforePublish(PlayerCamera * cam) {
	if (RcamOn() && Single())
		RcamRestore(cam);
}

// After the publication
void PortCameraAfterPublish(PlayerCamera * cam) {
	int on = RcamOn() && Single();
	if (on) RcamApply(cam);
	else port_cam_take(0);
	// the right stick's eye, when it turned it, is the one kept, so the turn is put back as it
	// should be next frame
	int turned = on && s_rcam.applied && s_rcam.cam == cam;
	if (CwApply(cam, turned) && turned)
		memcpy(s_rcam.ourEye, cam->cameraPosition, 12);
}
#endif
