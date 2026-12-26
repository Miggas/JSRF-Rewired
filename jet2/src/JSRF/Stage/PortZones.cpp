/* JSRF Rewired (port only, not part of the original game): the debug menu's trigger zones. The
mission makes them (CMission::runNonblockingCmd) and the managers test the players against them
each frame; they are read from the managers' lists as they are now, so a zone shows while it works.

They come in two shapes: a gate of four corners (two triangles) that a player's move crosses, and a
volume of six planes, each a point and an outward normal, that a player is inside of. A volume's
faces are found by cutting each plane down to the part the others leave (Volume).

Drawn see-through over the finished scene (PlayerCamera's phase 0x14), in tiles of the zone's name
(host/collision_view.c), with their edges as lines; hidden behind what is in front of them. */
#ifdef JSRF_PORT
#include "PortDebugDraw.hpp"
#include "PortZones.hpp"
#include "CSysBoxRegionManager.hpp"
#include "CSysChallengeRegionManager.hpp"
#include "CSysDeathWarpManager.hpp"
#include "ExitNameRegionManager.hpp"
#include "PlaneRegionManager.hpp"
#include "../Event/CSysCameraRegionManager.hpp"
#include "../Event/EventPlayerTypes.hpp"
#include "../Hud/Timer.hpp"
#include "../Mission/CTalkRegistry.hpp"
#include "../Mission/RacePathManager.hpp"
#include "../Player/PlayerHelpers.hpp"
#include <math.h>
#include <string.h>

using namespace PortDebug;

namespace {

const float kTile = 64.0f;
const float kFar = 6000.0f;        // half the side of a plane before it is cut: past the far plane
const UINT  kCorners = 16;         // four, and at most one more for each of five cuts

typedef void (*FaceFn)(int zone, const D3DVECTOR * corners, UINT count, const D3DVECTOR & eye);
struct Visit {
	unsigned  zones;               // the kinds wanted, a bit each
	FaceFn    face;
	D3DVECTOR eye;
};

float Dot(const D3DVECTOR & a, const D3DVECTOR & b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
D3DVECTOR Add(const D3DVECTOR & a, const D3DVECTOR & b, float k) {
	D3DVECTOR out = { a.x + b.x * k, a.y + b.y * k, a.z + b.z * k };
	return out;
}
D3DVECTOR Cross(const D3DVECTOR & a, const D3DVECTOR & b) {
	D3DVECTOR out = { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x };
	return out;
}

BOOL Wanted(const Visit & visit, int zone) { return visit.zones >> zone & 1; }

// A gate: its triangles are corners 0 3 2 and 0 2 1, the second and third kept as pointers
void Gate(const Visit & visit, int zone, const TrianglePlane & a, const TrianglePlane & b) {
	D3DVECTOR corners[4] = { a.point, *(D3DVECTOR *)b.unused_0x24, *(D3DVECTOR *)a.unused_0x24, *(D3DVECTOR *)a.unused_0x20 };
	visit.face(zone, corners, 4, visit.eye);
}

// The part of a polygon on the inner side of a plane; returns its corners
UINT Cut(D3DVECTOR * corners, UINT count, const D3DVECTOR & point, const D3DVECTOR & normal) {
	D3DVECTOR out[kCorners];
	UINT n = 0;
	for (UINT i = 0; i < count; i++) {
		const D3DVECTOR & a = corners[i];
		const D3DVECTOR & b = corners[(i + 1) % count];
		float da = Dot(Add(a, point, -1.0f), normal), db = Dot(Add(b, point, -1.0f), normal);
		if (da <= 0.01f && n < kCorners) {
			out[n++] = a;
		}
		if ((da <= 0.01f) != (db <= 0.01f) && n < kCorners) {
			out[n++] = Add(a, Add(b, a, -1.0f), da / (da - db));
		}
	}
	memcpy(corners, out, n * sizeof *out);
	return n;
}

// A volume: six points, then the six outward normals (someVecsDirectionCheck)
void Volume(const Visit & visit, int zone, const D3DVECTOR * volume) {
	for (UINT i = 0; i < 6; i++) {
		D3DVECTOR normal = volume[i + 6];
		float length = sqrtf(Dot(normal, normal));
		if (!(length > 0.0f)) {
			continue;
		}
		D3DVECTOR up = { 0.0f, 1.0f, 0.0f }, side = { 1.0f, 0.0f, 0.0f };
		D3DVECTOR across = Cross(fabsf(normal.y) > 0.9f * length ? side : up, normal);
		across = Add(D3DVECTOR(), across, 1.0f / sqrtf(Dot(across, across)));
		D3DVECTOR along = Cross(normal, across);
		along = Add(D3DVECTOR(), along, 1.0f / length);
		D3DVECTOR corners[kCorners];
		for (UINT c = 0; c < 4; c++) {
			corners[c] = Add(Add(volume[i], across, c == 0 || c == 3 ? -kFar : kFar), along, c < 2 ? -kFar : kFar);
		}
		UINT count = 4;
		for (UINT other = 0; other < 6 && count > 2; other++) {
			if (other != i) {
				count = Cut(corners, count, volume[other], volume[other + 6]);
			}
		}
		if (count > 2) {
			visit.face(zone, corners, count, visit.eye);
		}
	}
}

// The volumes of the step of a challenge the first player is on
const ChallengeStep * Step(const ChallengeRegion * region) {
	const ChallengeProgress * progress = region->progress[0];
	if (progress == NULL || progress->done) {
		return NULL;
	}
	const ChallengeStep * step = &region->data->steps[progress->step];
	return step->kind < 9 ? step : NULL;   // 9 only ends the list
}

void EachZone(const Visit & visit) {
	if (Wanted(visit, PORT_ZONE_PORTAL)) {
		for (Portal * portal = g_PortalManager.portals; portal != NULL; portal = portal->next) {
			Gate(visit, PORT_ZONE_PORTAL, portal->a, portal->b);
		}
	}
	if (Wanted(visit, PORT_ZONE_TELEPORTER)) {
		for (Teleporter * gate = g_TeleporterManager.teleporters; gate != NULL; gate = gate->next) {
			Gate(visit, PORT_ZONE_TELEPORTER, gate->a, gate->b);
		}
	}
	if (Wanted(visit, PORT_ZONE_WARP)) {
		for (DeathWarp * warp = g_DeathWarpManager.warps; warp != NULL; warp = warp->next) {
			for (UINT i = 0; i < warp->count; i++) {
				Gate(visit, PORT_ZONE_WARP, warp->planes[i].a, warp->planes[i].b);
			}
		}
	}
	if (Wanted(visit, PORT_ZONE_NAME)) {
		for (ExitNameRegion * region = g_ExitNameRegionManager.regions; region != NULL; region = region->next) {
			Volume(visit, PORT_ZONE_NAME, region->volume.points);
		}
	}
	if (Wanted(visit, PORT_ZONE_LINE)) {
		for (PlaneRegion * region = g_PlaneRegionManager.regions; region != NULL; region = region->next) {
			Gate(visit, PORT_ZONE_LINE, region->a, region->b);
		}
	}
	if (Wanted(visit, PORT_ZONE_AREA)) {
		for (BoxArea * area = g_BoxRegionManager.regions; area != NULL; area = area->next) {
			for (UINT i = 0; i < area->count; i++) {
				Volume(visit, PORT_ZONE_AREA, area->volumes[i].vectors);
			}
		}
	}
	for (ChallengeRegion * region = g_ChallengeRegionManager.regions; region != NULL; region = region->next) {
		const ChallengeStep * step = Step(region);
		if (step == NULL) {
			continue;
		}
		for (UINT i = 0; Wanted(visit, PORT_ZONE_CHALLENGE) && i < step->volumeCount; i++) {
			Volume(visit, PORT_ZONE_CHALLENGE, step->volumes[i].vectors);
		}
		for (UINT i = 0; Wanted(visit, PORT_ZONE_FAIL) && i < step->failCount; i++) {
			Volume(visit, PORT_ZONE_FAIL, step->failVolumes[i].vectors);
		}
	}
	if (Wanted(visit, PORT_ZONE_TALK)) {
		for (TalkCharacterNode * node = g_talkRegistry.characters; node != NULL; node = node->next) {
			Volume(visit, PORT_ZONE_TALK, node->character.bounds);
			if (!node->character.boundsOnly_MAYBE) {
				Volume(visit, PORT_ZONE_TALK, node->character.bounds2);
			}
		}
	}
	if (Wanted(visit, PORT_ZONE_CAMERA)) {
		for (CameraRegion * region = g_CameraRegionManager.regions; region != NULL; region = region->next) {
			Volume(visit, PORT_ZONE_CAMERA, region->volume.vectors);
		}
	}
}

void Fill(int zone, const D3DVECTOR * corners, UINT count, const D3DVECTOR & eye) {
	for (UINT i = 1; i + 1 < count; i++) {
		D3DVECTOR p[3] = { corners[0], corners[i], corners[i + 1] };
		AddTriangle(p, PORT_COLLISION_KINDS + zone, eye, kTile, 90);
	}
}

void Edges(int zone, const D3DVECTOR * corners, UINT count, const D3DVECTOR & eye) {
	for (UINT i = 0; i < count; i++) {
		AddStrip(corners[i], corners[(i + 1) % count], eye, port_zone_colour(zone), 1.0f, 0.995f);
	}
}

BOOL Inside(const D3DVECTOR * place, const D3DVECTOR * volume) {
	return someVecsDirectionCheck((D3DVECTOR *)place, (D3DVECTOR *)volume);
}

} // namespace

// Called with the view as the current matrix, once the scene is drawn (PlayerCamera::DrawListDefault)
void PortDrawZones() {
	Visit visit;
	visit.zones = port_zones_shown();
	if (visit.zones == 0) {
		return;
	}
	visit.eye = CameraPlace();
	KeptState kept;
	SetStates();
	SetClearStates();
	SetWorldVertices();
	visit.face = Fill;
	EachZone(visit);
	for (int zone = 0; zone < PORT_ZONES; zone++) {
		Flush(PORT_COLLISION_KINDS + zone);
	}
	SetLineStates();
	visit.face = Edges;
	EachZone(visit);
	Flush(kLines);
}

// The kinds of volume a place is inside of, a bit each
unsigned PortZonesAt(const D3DVECTOR * place) {
	unsigned in = 0;
	for (ExitNameRegion * region = g_ExitNameRegionManager.regions; region != NULL; region = region->next) {
		in |= (unsigned)Inside(place, region->volume.points) << PORT_ZONE_NAME;
	}
	for (BoxArea * area = g_BoxRegionManager.regions; area != NULL; area = area->next) {
		for (UINT i = 0; i < area->count; i++) {
			in |= (unsigned)Inside(place, area->volumes[i].vectors) << PORT_ZONE_AREA;
		}
	}
	for (ChallengeRegion * region = g_ChallengeRegionManager.regions; region != NULL; region = region->next) {
		const ChallengeStep * step = Step(region);
		if (step == NULL) {
			continue;
		}
		for (UINT i = 0; i < step->volumeCount; i++) {
			in |= (unsigned)Inside(place, step->volumes[i].vectors) << PORT_ZONE_CHALLENGE;
		}
		for (UINT i = 0; i < step->failCount; i++) {
			in |= (unsigned)Inside(place, step->failVolumes[i].vectors) << PORT_ZONE_FAIL;
		}
	}
	for (TalkCharacterNode * node = g_talkRegistry.characters; node != NULL; node = node->next) {
		in |= (unsigned)Inside(place, node->character.bounds) << PORT_ZONE_TALK;
	}
	for (CameraRegion * region = g_CameraRegionManager.regions; region != NULL; region = region->next) {
		in |= (unsigned)Inside(place, region->volume.vectors) << PORT_ZONE_CAMERA;
	}
	return in;
}

// The kinds of gate a player went through in this frame's move, a bit each
unsigned PortGatesCrossed(CPlayer * player) {
	unsigned crossed = 0;
	crossed |= (unsigned)(player->portalMember->crossed != 0) << PORT_ZONE_PORTAL;
	crossed |= (unsigned)(player->teleporterMember->crossed != 0) << PORT_ZONE_TELEPORTER;
	crossed |= (unsigned)(player->deathWarpMember->crossed != 0) << PORT_ZONE_WARP;
	for (PlaneRegion * region = g_PlaneRegionManager.regions; region != NULL; region = region->next) {
		for (int i = 0; i < region->hitCount; i++) {
			crossed |= (unsigned)(region->hits[i].controllerIndex == player->controllerIndex) << PORT_ZONE_LINE;
		}
	}
	return crossed;
}
#endif
