/* os/linux/folded.cpp -- the folded names (src/folded.c) that can't share a body on Linux. The original's
   linker, and Windows' build with it, gives a class method the body of a function that takes its arguments
   off the stack itself (__stdcall): on Windows methods do too. On Linux they don't, so each of these has
   its own here, doing what the shared one does; the rest are jumps (build_port.sh). */
#include <xtl.h>
#include "../../jet2/src/MUSASHI/CDrawFactory.hpp"
#include "../../jet2/src/MUSASHI/CMGameGL.hpp"
#include "../../jet2/src/JSRF/Mission/CMissionGeometry.hpp"
#include "../../jet2/src/JSRF/Files/CXboxSaveManager.hpp"

#define RELEASE(n) void __stdcall ReleaseDrawPart##n##_MAYBE(CDrawFactory * self) { (void)self; }
RELEASE(2) RELEASE(4) RELEASE(5) RELEASE(6) RELEASE(7) RELEASE(8)

BOOL CMissionGeometry::IsSphereInView_MAYBE(D3DVECTOR4 *, float) { return FALSE; }
void CXboxSaveManager::Nop3Arg(int, int, char *) {}
HRESULT CMGameGL::resetDiffuseVertexData(MGLCLASS *) { return this->resetDiffuseVertexData(); }
