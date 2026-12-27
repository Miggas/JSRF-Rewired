/* JSRF Rewired (port only, not part of the original game): textures with the same key. The game knows a
texture by the key in its file alone: a key that is loaded already is taken to be the same texture and
gains a reference, whatever the new file holds (CTextureSlots::ParseTexture). Two different textures
with one key, in files loaded together, show as whichever came first. Told in the log, with the two
files, once for each (the file is the one last opened, so a name can be off where two loads overlap).
The 500 slots running out is told too: such a texture is never set, and what it is on is drawn with the
texture set before it. */
#ifdef JSRF_PORT
#include "CTextureSlots.hpp"
#include "../../MUSASHI/MGameGL.hpp"
#include "port_textures.h"
#include <string.h>

extern "C" void port_log(const char * fmt, ...);

namespace {

struct Seen { UINT key, dimensions, flags, sum; char file[56]; };
Seen s_seen[0x400];                  // one for each node of the pool
struct Told { UINT key, sum; } s_told[64];
int s_tolds;

UINT Sum(const TextureDesc * desc) {
	// the start of its texels: a square of 4 bits a texel, the least a format takes, at most 4 KB
	UINT n = desc->dimensions * desc->dimensions / 2, h = 2166136261u;
	const BYTE * p = (const BYTE *)(desc + 1);
	if (n > 4096) n = 4096;
	for (UINT i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u;
	return h;
}

} // namespace

// a texture asked for: node is the pool's place for its key, fresh when it was not loaded yet
void PortTextureAsked(UINT node, UINT key, const TextureDesc * desc, BOOL fresh) {
	if (node >= 0x400) return;
	Seen & s = s_seen[node];
	Seen now;
	memset(&now, 0, sizeof now);
	now.key = key;
	now.dimensions = desc->dimensions;
	now.flags = desc->flags;
	now.sum = Sum(desc);
	strncpy(now.file, port_last_file(), sizeof now.file - 1);
	if (fresh) {
		s = now;
		return;
	}
	if (s.key != key || (s.dimensions == now.dimensions && s.sum == now.sum)) return;
	for (int i = 0; i < s_tolds; i++)
		if (s_told[i].key == key && s_told[i].sum == now.sum) return;
	if (s_tolds == 64) return;
	s_told[s_tolds].key = key;
	s_told[s_tolds++].sum = now.sum;
	port_log("textures: id %u (0x%X) is two different ones: %ux%u in %s, shown in place of %ux%u in %s\n", key, key,
	         s.dimensions, s.dimensions, s.file, now.dimensions, now.dimensions, now.file);
}
// no node or slot left for a texture
void PortTextureNoSlot(UINT key) {
	static int told;
	if (told++ < 8) port_log("textures: no slot left for id %u (0x%X) in %s\n", key, key, port_last_file());
}
#endif
