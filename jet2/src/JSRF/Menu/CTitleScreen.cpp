/* JSRF Decompilation: JSRF/Menu/CTitleScreen.cpp
Object 0x0007D5D0-0x0007E00F: the title screen action
CTitleScreen. The draw-tree action CTitleScreenHost that makes it is the next
object (CTitleScreenHost.cpp).

Order. The state methods are defined in the order of the two tables. What
uses nothing defined behind it comes out first; the rest waited and follows in
source order behind the scalar deleting destructor (which waits for the
destructor): the draw function (it calls SetView, defined at the end), the
four exec states that call UpdateControllerConnections, the draw state made of two smaller
ones (inline, the second defined behind it) and the one that calls
DrawMenuItems.
*/

#include "CTitleScreen.hpp"
#ifdef JSRF_PORT
#include "port_screen.h"   // port: a screen wider than 640 (host/screen.cpp)
#include "../Core/KeyframeAnimation.hpp"
#endif
#include "../Sound/CTrtADXStreamManagerXbox.hpp"
#include "../Event/CFadeManager.hpp"
#include "../Mission/CProgress.hpp"
#include "../../MUSASHI/MMatrix.hpp"
#include "../Files/CXboxSaveManager.hpp"
#include "../Files/Files.hpp"
#include "../Input/PadHost.hpp"
#include "../Sound/TrtSoundXbox.hpp"
#include "../../MUSASHI/CMGameGL.hpp"

extern BOOL g_fogEnable;
extern UINT g_activeController_MAYBE;
int getSomeUnknownAllocated_0x6Field();
void setMusic(int id, UINT mode);

// Exec and draw methods of CTitleScreen by state (the tables are in .data in
// front of the vectors below; entry 8 is a method with no code, folded into
// 0x00011C90, and entry 9 is not set)
static void (CTitleScreen::*g_titleStateExecs[])() = {
	&CTitleScreen::WaitOneSecond,
	&CTitleScreen::PlayAnimationForward,
	&CTitleScreen::WaitForPress,
	&CTitleScreen::PulsePressStart,
	&CTitleScreen::RunTitleMenu,
	&CTitleScreen::PlayAnimationBackward,
	&CTitleScreen::PulseUntilPress,
	&CTitleScreen::DeleteDemoWhenReady,
	&CTitleScreen::nop,
	NULL
};

static void (CTitleScreen::*g_titleStateDraws[])() = {
	&CTitleScreen::nop,
	&CTitleScreen::DrawAnimationFrame,
	&CTitleScreen::DrawAnimationFrame,
	&CTitleScreen::DrawPressStartScreen,
	&CTitleScreen::DrawMenuScreen,
	&CTitleScreen::DrawAnimationFrame,
	&CTitleScreen::DrawLogoParts,
	&CTitleScreen::DrawAnimationAtStart,
	&CTitleScreen::nop,
	NULL,
	&CTitleScreen::DrawPressStart,
	&CTitleScreen::DrawMenuItems
};

// The two ends of the line handed to LookAt, then a value for the graphics
// interface (-5.0) and twelve bytes that no code in this object reads
static D3DVECTOR g_titleEye = { 32.0f, -24.0f, -3900.0f };
static D3DVECTOR g_titleTarget = { 32.0f, -24.0f, 0.0f };
static float g_titleDepthBias[4] = { -5.0f, 0.0f, 0.0f, -50.0f };

// Address: 0x0007D5D0
// Status: matching
CTitleScreen::CTitleScreen(CActBase * lpParent, eACTID ActID, eACTFLAG ActFlag) :
	CActBase(lpParent, ActID, ActFlag) {
	this->state = 0;
	this->frameCount = 0;
	this->stateFrames = 0;
	this->pressSeen_MAYBE = 0;
	this->menuCursor = 0;
	this->fadeAmount_MAYBE = 0;
	this->animFrame = 0;
	this->lastDirection = 0;
	this->directionFrames = 0;
	this->menuFrames = 0;
	this->chosen = 0;
	this->padConnected = 0;
	this->saveExists = g_XboxSaveManager.SaveDataExists(NULL);
	TitleFile * file = (TitleFile *)FileGet(eFILETYPE_TITLE, 0, 0, 0);
	this->titleSprites = file->sprites;
	this->animation = file->animation;
	g_lpProgress->Hide();
}

// Address: 0x0007D680
// Status: matching
CTitleScreen::~CTitleScreen() {
	if (this->chosen == 0) {
		FadeOutMusic(0);
	}
}

// Address: 0x0007D6E0
// Status: matching
void CTitleScreen::Exec0Default() {
	(this->*g_titleStateExecs[this->state])();
	this->frameCount++;
}

// Address: 0x0007DA30
// Status: matching
void CTitleScreen::DrawListDefault(unsigned) {
	BOOL fog = g_fogEnable;
	if (g_fogEnable) {
		g_fogEnable = FALSE;
		g_pMGameGLInterface->setFogEnable(FALSE);
	}
	this->SetView();
	(this->*g_titleStateDraws[this->state])();
	g_pMGameGLInterface->SetDepthBias(0);
	if (g_fogEnable != fog) {
		g_fogEnable = fog;
		g_pMGameGLInterface->setFogEnable(fog);
	}
}

// Address: 0x0007D700
// Status: matching
void CTitleScreen::WaitOneSecond() {
	if (this->stateFrames++ >= 60) {
		this->state = 1;
		this->stateFrames = 0;
		this->animFrame = 0;
		this->fadeStep = 1.0f / 60.0f;
		this->titleSprites->sprites[2]->alphaOverride = 0;
	}
}

// Address: 0x0007D730
// Status: matching
void CTitleScreen::PlayAnimationForward() {
	float frame = this->animFrame + 1.0f;
	this->animFrame = frame;
	if (!(g_inputs[0].pressedButtonMask & 5) && !(g_inputs[1].pressedButtonMask & 5) &&
		!(g_inputs[2].pressedButtonMask & 5) && !(g_inputs[3].pressedButtonMask & 5)) {
		float last = (float)(*this->animation)->frames - 1.0f;
		if (last <= frame) {
			this->state = 2;
			this->stateFrames = 0;
			this->animFrame = (float)(*this->animation)->frames - 1.0f;
		}
	} else {
		this->state = 3;
		this->stateFrames = 0;
		this->animFrame = (float)(*this->animation)->frames - 1.0f;
	}
}

// Address: 0x0007D7F0
// Status: matching
void CTitleScreen::WaitForPress() {
	if (!(g_inputs[0].pressedButtonMask & 1) && !(g_inputs[1].pressedButtonMask & 1) &&
		!(g_inputs[2].pressedButtonMask & 1) && !(g_inputs[3].pressedButtonMask & 1)) {
		if (this->stateFrames++ >= 180) {
			this->stateFrames = 0;
			this->state = 3;
			this->pressSeen_MAYBE = 0;
		}
	} else {
		this->stateFrames = 0;
		this->state = 3;
		this->pressSeen_MAYBE = 1;
	}
}

// Address: 0x0007DAE0
// Status: matching
void CTitleScreen::PulsePressStart() {
	if (!(g_inputs[0].pressedButtonMask & 1) && !(g_inputs[1].pressedButtonMask & 1) &&
		!(g_inputs[2].pressedButtonMask & 1) && !(g_inputs[3].pressedButtonMask & 1)) {
		if (this->stateFrames++ >= 420) {
			this->state = 5;
			this->UpdateControllerConnections();
			this->stateFrames = 0;
			this->pressSeen_MAYBE = 1;
			this->animFrame = (float)(*this->animation)->frames - 1.0f;
		}
	} else {
		this->state = 4;
		this->stateFrames = 0;
		this->pressSeen_MAYBE = 1;
		playSound(eSFXFILE_SYS, 0, NULL);
	}
	this->titleSprites->sprites[2]->alphaOverride = this->fadeStep + this->titleSprites->sprites[2]->alphaOverride;
	if (this->titleSprites->sprites[2]->alphaOverride > 1.0f) {
		this->titleSprites->sprites[2]->alphaOverride = 1.0f;
		this->fadeStep = -1.0f / 60.0f;
	}
	if (this->titleSprites->sprites[2]->alphaOverride < 0.0f) {
		this->titleSprites->sprites[2]->alphaOverride = 0;
		this->fadeStep = 1.0f / 60.0f;
	}
}

// Address: 0x0007DBD0
// Status: matching
// Up (a held 0x1000 or a stick pushed up) wins over down (0x2000 or the stick down); with neither, a press of A or
// Start chooses the item, and 600 idle frames run the animation backward (state 5). The stick searches set flags,
// tested behind them (the compiler threads them into jumps).
void CTitleScreen::RunTitleMenu() {
	this->menuFrames++;
	BOOL up = FALSE;
	BOOL down = FALSE;
	if ((g_inputs[0].heldButtonMask & 0x1000) || (g_inputs[1].heldButtonMask & 0x1000) ||
		(g_inputs[2].heldButtonMask & 0x1000) || (g_inputs[3].heldButtonMask & 0x1000)) {
		up = TRUE;
	} else {
		for (UINT i = 0; i < 4; i++) {
			if (g_inputs[i].lStickY <= -0.5f) {
				up = TRUE;
				break;
			}
		}
	}
	if (!up) {
		if ((g_inputs[0].heldButtonMask & 0x2000) || (g_inputs[1].heldButtonMask & 0x2000) ||
			(g_inputs[2].heldButtonMask & 0x2000) || (g_inputs[3].heldButtonMask & 0x2000)) {
			down = TRUE;
		} else {
			for (UINT i = 0; i < 4; i++) {
				if (g_inputs[i].lStickY >= 0.5f) {
					down = TRUE;
					break;
				}
			}
		}
	}
	if (!up && !down) {
		if ((g_inputs[0].pressedButtonMask & 5) || (g_inputs[1].pressedButtonMask & 5) ||
			(g_inputs[2].pressedButtonMask & 5) || (g_inputs[3].pressedButtonMask & 5)) {
			for (UINT i = 0; i < 4; i++) {
				if (g_inputs[i].pressedButtonMask & 5) {
					g_activeController_MAYBE = i;
					break;
				}
			}
			this->state = 7;
			g_lpActMan->SetGlobal(eGLOBAL_NEXTSEQUENCEMETHOD, 14);
			g_lpActMan->SetGlobal(eGLOBAL_TITLEMENUSELECTION, this->menuCursor);
			this->lastDirection = 0;
			SetFadeEndColour(0xFF000000, 1.0f / 60.0f);
			playSound(eSFXFILE_SYS, 0, NULL);
			this->chosen = 1;
			setMusic(0x1E, 0);
		} else {
			if (this->stateFrames++ >= 600) {
				this->state = 5;
				this->UpdateControllerConnections();
				this->stateFrames = 0;
				this->animFrame = (float)(*this->animation)->frames - 1.0f;
			}
			this->lastDirection = 0;
		}
		return;
	}
	if (down) {
		if (this->lastDirection != 2 || ++this->directionFrames > 10) {
			this->menuCursor++;
			if (this->menuCursor >= 3) {
				this->menuCursor = 0;
			}
			if (this->saveExists == 0 && this->menuCursor == 1) {
				this->menuCursor = 2;
			}
			this->stateFrames = 0;
			this->lastDirection = 2;
			this->directionFrames = 0;
			playSound(eSFXFILE_SYS, 3, NULL);
		}
	} else {
		if (this->lastDirection != 1 || ++this->directionFrames > 10) {
			this->menuCursor--;
			if (this->menuCursor < 0) {
				this->menuCursor = 2;
			}
			if (this->saveExists == 0 && this->menuCursor == 1) {
				this->menuCursor = 0;
			}
			this->stateFrames = 0;
			this->lastDirection = 1;
			this->directionFrames = 0;
			playSound(eSFXFILE_SYS, 3, NULL);
		}
	}
}

// Address: 0x0007DE20
// Status: matching
void CTitleScreen::PlayAnimationBackward() {
	this->animFrame -= 1.0f;
	if (!(g_inputs[0].pressedButtonMask & 0xFFF) && !(g_inputs[1].pressedButtonMask & 0xFFF) &&
		!(g_inputs[2].pressedButtonMask & 0xFFF) && !(g_inputs[3].pressedButtonMask & 0xFFF) &&
		!this->UpdateControllerConnections()) {
		if (this->animFrame <= 0.0f) {
			this->state = 6;
			this->stateFrames = 0;
			this->animFrame = 0;
			this->titleSprites->sprites[1]->alphaOverride = 0;
			this->fadeStep = 1.0f / 60.0f;
		}
	} else {
		this->state = 3;
		this->stateFrames = 0;
		this->animFrame = (float)(*this->animation)->frames - 1.0f;
		this->titleSprites->sprites[2]->alphaOverride = 0;
	}
}

// Address: 0x0007DED0
// Status: matching
void CTitleScreen::PulseUntilPress() {
	if ((g_inputs[0].pressedButtonMask & 0xFFF) || (g_inputs[1].pressedButtonMask & 0xFFF) ||
		(g_inputs[2].pressedButtonMask & 0xFFF) || (g_inputs[3].pressedButtonMask & 0xFFF) ||
		this->UpdateControllerConnections()) {
		this->state = 3;
		this->titleSprites->sprites[2]->alphaOverride = 0;
		this->stateFrames = 0;
		this->animFrame = (float)(*this->animation)->frames - 1.0f;
	}
	this->titleSprites->sprites[1]->alphaOverride = this->fadeStep + this->titleSprites->sprites[1]->alphaOverride;
	if (this->titleSprites->sprites[1]->alphaOverride > 1.0f) {
		this->titleSprites->sprites[1]->alphaOverride = 1.0f;
		this->fadeStep = -1.0f / 60.0f;
	}
	if (this->titleSprites->sprites[1]->alphaOverride < 0.0f) {
		this->titleSprites->sprites[1]->alphaOverride = 0;
		this->fadeStep = 1.0f / 60.0f;
	}
}

// Address: 0x0007D850
// Status: matching
void CTitleScreen::DeleteDemoWhenReady() {
	if (getSomeUnknownAllocated_0x6Field()) {
		CActBase * demo = g_lpActMan->GetAction(eACTID_DEMOINITIALIZER);
		if (demo != NULL) {
			demo->SetDelete(demo);
			demo->SetDeleteChild(demo->m_lpChild);
		}
		this->state = 9;
	}
}

// Address: 0x0007D890
// Status: matching
inline void CTitleScreen::DrawAnimationFrame() {
#ifdef JSRF_PORT
	this->DrawAnimationStretched(*this->animation, this->animFrame);
#else
	this->titleSprites->sprites[3]->Draw(*this->animation, this->animFrame);
#endif
}

// Address: 0x0007DFA0
// Status: matching
void CTitleScreen::DrawPressStartScreen() {
	this->DrawAnimationFrame();
	this->DrawPressStart();
}

// Address: 0x0007DFD0
// Status: matching
void CTitleScreen::DrawMenuScreen() {
#ifdef JSRF_PORT
	this->DrawAnimationStretched(*this->animation, (float)(*this->animation)->frames - 1.0f);
#else
	this->titleSprites->sprites[3]->Draw(*this->animation, (float)(*this->animation)->frames - 1.0f);
#endif
	this->DrawMenuItems();
}

// Address: 0x0007D8B0
// Status: matching
void CTitleScreen::DrawLogoParts() {
	this->titleSprites->sprites[0]->Draw(NULL, 0);
	this->titleSprites->sprites[1]->Draw(NULL, 0);
}

// Address: 0x0007D8E0
// Status: matching
void CTitleScreen::DrawAnimationAtStart() {
#ifdef JSRF_PORT
	this->DrawAnimationStretched(NULL, 0);
#else
	this->titleSprites->sprites[3]->Draw(NULL, 0);
#endif
}

#ifdef JSRF_PORT
// port: the title animation on a wide screen. Its black bars sweep across and come to rest just
// past the 4:3 picture's edges, inside a wider one. The animation is laid out in a 64 x 48 plane
// whose parts all hang from its corner (their nodes and bounding spheres say nothing of where
// they are drawn), so the bars are told by their size: they are the screen's height, the largest
// parts by far (bounding radius 29.5; the radio's and the logo's at most 12.8). Those are drawn
// with their view x spread across the wide screen the whole time, so they cross all of it and
// rest past its edges at any width; every other part keeps its shape.
extern "C" void port_log(const char * fmt, ...);
static ProgressMesh * g_titleParts[128];
static float g_titlePartRadius[128];
static int g_titlePartCount;
static ProgressMesh * g_titleWideParts[64];
static int g_titleWidePartCount = -1;
static float g_titleWide = 1.0f;
static ProgressMesh * g_titleWideOf;   // the animation's meshes the parts were found in

// (the drawn parts with nothing hanging from them)
static void CollectTitleParts(ProgressMesh * mesh, void *) {
	if (mesh->entry != NULL && mesh->child == NULL && g_titlePartCount < 128) {
		g_titleParts[g_titlePartCount] = mesh;
		g_titlePartRadius[g_titlePartCount++] = mesh->sphere.w;
	}
}

static void SpreadWideParts(ProgressMesh * mesh) {
	for (int i = 0; i < g_titleWidePartCount; i++) {
		if (g_titleWideParts[i] == mesh) {
			float m[16];
			StoreMatrix(m);
			m[0] *= g_titleWide;   // view x, about the screen's middle
			m[4] *= g_titleWide;
			m[8] *= g_titleWide;
			m[12] *= g_titleWide;
			LoadMatrix(m);
			return;
		}
	}
}

// The bars among the animation's parts (found again for each title screen: returning to the title
// loads its file again, at other addresses)
static void FindTitleBars(Progress * sprite, Motion * anim) {
	if (g_titleWidePartCount >= 0 && g_titleWideOf == sprite->meshes)
		return;
	float largest = 0.0f;
	g_titleWideOf = sprite->meshes;
	g_titleWidePartCount = 0;
	g_titlePartCount = 0;
	PortVisitAnimated(sprite->meshes, anim, 0.0f, CollectTitleParts, NULL);
	for (int i = 0; i < g_titlePartCount; i++)
		if (g_titlePartRadius[i] > largest) largest = g_titlePartRadius[i];
	for (int i = 0; i < g_titlePartCount && g_titleWidePartCount < 64; i++)
		if (g_titlePartRadius[i] >= 0.75f * largest)
			g_titleWideParts[g_titleWidePartCount++] = g_titleParts[i];
	port_log("title: %d of the animation's %d parts are the bars (radius %.1f), spread across the screen\n",
	         g_titleWidePartCount, g_titlePartCount, largest);
}

void CTitleScreen::DrawAnimationStretched(Motion * anim, float frame) {
	Progress * sprite = this->titleSprites->sprites[3];
	g_titleWide = (float)port_screen_width() / 640.0f;
	if (g_titleWide == 1.0f) {
		sprite->Draw(anim, frame);
		return;
	}
	if (anim == NULL) {
		// drawn at rest (when a menu item is chosen): the bars found on the animated frames before,
		// spread the same (their own frame's matrix is the current one: Progress::Animate)
		if (*this->animation != NULL)
			FindTitleBars(sprite, *this->animation);
		g_portMeshAdjust = SpreadWideParts;
		sprite->Draw(NULL, frame);
		g_portMeshAdjust = NULL;
		return;
	}
	FindTitleBars(sprite, anim);
	g_portMeshAdjust = SpreadWideParts;
	sprite->Draw(anim, frame);
	g_portMeshAdjust = NULL;
}
#endif

// Address: 0x0007D8F0
// Status: matching
inline void CTitleScreen::DrawPressStart() {
	this->titleSprites->sprites[2]->Draw(NULL, 0);
}

// Address: 0x0007D900
// Status: matching
void CTitleScreen::DrawMenuItems() {
	for (int i = 0; i < 3; i++) {
		if (i != this->menuCursor) {
			this->titleSprites->sprites[4 + i]->SetPartColour(0xFF646464);
		} else {
			this->titleSprites->sprites[4 + i]->SetPartColour(0xFFFFA000);
		}
	}
	this->titleSprites->sprites[4]->Draw(NULL, 0);
	this->titleSprites->sprites[5]->Draw(NULL, 0);
	this->titleSprites->sprites[6]->Draw(NULL, 0);
}

// Address: 0x0007D970
// Status: matching
BOOL CTitleScreen::UpdateControllerConnections() {
	BOOL changed = FALSE;
	for (int i = 0; i < 4; i++) {
		UINT bit = 1 << i;
		if (g_inputs[i].connected) {
			if (!(this->padConnected & bit)) {
				changed = TRUE;
			}
			this->padConnected |= bit;
		} else {
			this->padConnected &= ~bit;
		}
	}
	return changed;
}

// The view of the title screen.
inline void CTitleScreen::SetView() {
	g_pMGameGLInterface->SetDepthBias(g_titleDepthBias[0]);
	g_pMGameGLInterface->SetProjection(0xB6, 1.0f, 4000.0f);
	LookAt((float *)&g_titleEye, (float *)&g_titleTarget, 0);
}

// Address: 0x0007DA10
// Status: matching
// CTitleScreen::`scalar_deleting_destructor', generated here with the vtable
// by the constructor 0x0007D5D0.

// Eliminated by link time code generation (aliased with 0x00011C90)
void CTitleScreen::nop() {
}
