/* port/src/D3D/d3d_check.cpp -- step 5's checks on the port's side: while the library is still built,
   the port's results are compared with what the library gives for the same call; a difference is
   logged the first time for each kind and the library's result is used for that call. Goes with the
   library. */
#include "d3d_device.h"
#include <string.h>

extern "C" void port_log(const char * fmt, ...);

namespace PortD3D {

namespace {
DWORD s_calls, s_differ, s_next = 1000;
BOOL s_this;   // the call being compared differed
const char * s_seen[64];
int s_seenCount;
}

void Differ(const char * what, DWORD library, DWORD port) {
	s_this = TRUE;
	for (int i = 0; i < s_seenCount; i++)
		if (s_seen[i] == what) return;
	if (s_seenCount < 64) s_seen[s_seenCount++] = what;
	port_log("d3d check: resources: %s: library 0x%x, port 0x%x (call %u)\n", what, library, port, s_calls + 1);
}

void Checked(const char * group) {
	s_calls++;
	if (s_this) s_differ++;
	s_this = FALSE;
	if (s_calls == s_next) {
		port_log("d3d check: %s: %u calls compared, %u differ\n", group, s_calls, s_differ);
		s_next = s_next < 1000000 ? s_next * 10 : s_next + 1000000;
	}
}

} // namespace PortD3D
