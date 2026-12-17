/* JSRF Decompilation: JSRF/Stage/CStage.cpp
Object 0x00074BD0-0x00074D5D: CStage, a stage object
that holds a loaded stage file. Functions are in original address order; the
scalar deleting destructor 0x00074D40 is generated with the vtable by the
constructor.
*/

#include "CStage.hpp"
#include "CStageRegions.hpp"
#ifdef JSRF_PORT
#include <string.h>
#include "port_play.h"     // port: the stage's pop-in fix (host/draw_distance.cpp)
#include "../Mission/RacePathManager.hpp"
#endif

UINT getMissionFlags5Inverted();

// Address: 0x00074BD0
// Status: matching
// Sets three flag bits (0x20810C) and takes the stage file; the lookup of the
// file manager (id 7) has no use, and the file's GetVisuals value goes to
// g_stageRegions.
CStage::CStage(CActBase * lpParent, eACTID ActID, eACTFLAG ActFlag, StageBin * stageBin) :
	CActBase(lpParent, ActID, ActFlag) {
	this->m_ActFlag = (eACTFLAG)(this->m_ActFlag | 0x20810C);
#ifdef JSRF_PORT
	// port: also in the world's last pass (0x2000, phase 14), where the transparent objects are drawn
	this->m_ActFlag = (eACTFLAG)(this->m_ActFlag | 0x2000);
#endif
	this->stageFile = stageBin;
	g_lpActMan->GetAction(eACTID_FILEMANAGER);
	g_stageRegions.setFirstMember(this->stageFile->GetVisuals());
}

// Address: 0x00074C60
// Status: matching
// Empty; the compiler stores the vtable and jumps to ~CActBase.
CStage::~CStage() {
}

// Address: 0x00074C70
// Status: matching
// Registers the stage file's collisions and grind paths with the collision
// manager, then calls AddTextureAnimations on the file.
void CStage::Exec0Default() {
	this->collisions.header = (Collisions *)this->stageFile->GetCollisions();
	g_collisionManager.registerStageCollisions(&this->collisions);
	this->grindPaths.header = (GrindPathGroup * *)this->stageFile->GetRails();
	g_collisionManager.registerStageGrindPath(&this->grindPaths);
	this->stageFile->AddTextureAnimations();
}

// Slots 6 and 12: not in this object's code; folded into the identical body
// at 0x000B3DE0 (a virtual call of slot 3), as is slot 15 below.
inline void CStage::DrawListEvent(unsigned phase) {
	this->DrawListDefault(phase);
}

inline void CStage::DrawListFreezeCam(unsigned phase) {
	this->DrawListDefault(phase);
}

// Address: 0x00074CB0
// Status: matching
// Draw phases (the argument) of the stage file: 0 and 1 and 8 call one
// method each, 7 stores the float ListSorted returns in m_fZ, 17 and 18
// call DrawOwnMatrix only when bit 0x100 of getMissionFlags5Inverted is set.
// Other values do nothing.
#ifdef JSRF_PORT
// port: the native path keeps additive layers' depth writes off in the map's passes (d3d_state.c)
extern "C" void __cdecl port_native_map_pass(int on);

// port: the stage's pop-in fix (host/draw_distance.cpp). For the length of a map pass, the regions
// it draws are the game's set widened port_stage_hops() times by the lists of the regions in it,
// then the game's set is put back: collision, objects and lights keep it. The static, transparent
// and sorted objects' passes (the backdrop-like objects with their own matrix are left to the game)
struct PortWideRegions {
	DWORD kept[8];
	BOOL  on;
	explicit PortWideRegions(BOOL pass) : on(FALSE) {
		int hops = pass ? port_stage_hops() : 0;
		StageVisuals * visuals = g_stageRegions.visuals;
		if (hops == 0 || visuals == NULL) {
			return;
		}
		UINT n = visuals->count < 256 ? visuals->count : 256;
		DWORD set[8];
		memcpy(this->kept, g_stageRegions.visible, sizeof this->kept);
		memcpy(set, this->kept, sizeof set);
		for (int h = 0; h < hops; h++) {
			DWORD next[8];
			memcpy(next, set, sizeof next);
			for (UINT i = 0; i < n; i++) {
				if (!(set[i >> 5] & (1u << (i & 31)))) {
					continue;
				}
				StageVisual * region = &((StageVisual *)visuals->regions.p)[i];
				for (UINT j = 0; j < region->visibleCount; j++) {
					UINT id = ((UINT *)region->visible.p)[j];
					if (id < 256) {
						next[id >> 5] |= 1u << (id & 31);
					}
				}
			}
			if (!memcmp(next, set, sizeof set)) {
				break;
			}
			memcpy(set, next, sizeof set);
		}
		memcpy(g_stageRegions.visible, set, sizeof set);
		this->on = TRUE;
	}
	~PortWideRegions() {
		if (this->on) {
			memcpy(g_stageRegions.visible, this->kept, sizeof this->kept);
		}
	}
};
#endif
void CStage::DrawListDefault(unsigned phase) {
#ifdef JSRF_PORT
	port_native_map_pass(1);
	PortWideRegions wide(phase == 0 || phase == 1 || phase == 7 || phase == 14);
#endif
	switch (phase) {
	case 0:
		this->stageFile->DrawStatic();
		break;
	case 1:
#ifndef JSRF_PORT
		this->stageFile->DrawTransparent();
#else
		if (port_glass_mode() == 3) this->stageFile->DrawTransparent();   // p211 test
#endif
		break;
	case 7:
		this->m_fZ = this->stageFile->ListSorted();
		break;
	case 8:
		this->stageFile->DrawSorted();
		break;
#ifdef JSRF_PORT
	case 14:
		// port: the transparent objects (windows, glass) last, after everything else in the world
		// (the characters, the crowd, the walkers, the sorted objects, thrown things), as a modern
		// renderer draws what can be seen through. In pass 1 they were drawn before all of it,
		// blended with depth writes on, so whatever stood behind a window was hidden by it
		if (port_glass_mode() == 0) {
			this->stageFile->DrawTransparent();
		} else if (port_glass_mode() == 2) {   // p211 test
			g_pMGameGLInterface->SetDepthWriteEnable(FALSE);
			this->stageFile->DrawTransparent();
			g_pMGameGLInterface->SetDepthWriteEnable(TRUE);
		}
		break;
#endif
	case 17:
	case 18:
		if (getMissionFlags5Inverted() & 0x100) {
			this->stageFile->DrawOwnMatrix();
		}
		break;
	}
#ifdef JSRF_PORT
	port_native_map_pass(0);
#endif
}

// Slot 15, folded with slots 6 and 12 into 0x000B3DE0.
inline void CStage::DrawListUncoveredPause(unsigned phase) {
	this->DrawListDefault(phase);
}

// Address: 0x00074D40
// Status: matching
// CStage::`scalar_deleting_destructor', generated here with the vtable
// by the constructor 0x00074BD0.
