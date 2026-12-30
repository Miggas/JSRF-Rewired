/* JSRF Rewired: says in the log when a stage asks more of the collision tables than the game's own had
(PortCollisionTables.hpp): the same stage would crash the original game, or be close to it. */
#include "PortCollisionTables.hpp"

extern "C" void port_log(const char * fmt, ...);

static unsigned s_faces = 1500;   // the most so far
static unsigned s_rails = 600;

void PortCollisionCount(unsigned faces, unsigned rails) {
	if (faces <= s_faces && rails <= s_rails) return;
	port_log("collision: %u faces and %u rails near the players and the crowd in one frame (the original game has room for 1500 and 600, this one for %u and %u)\n",
		faces, rails, (unsigned)STAGE_FACES, (unsigned)STAGE_RAILS);
	// again only when it has grown by a quarter
	if (faces > s_faces) s_faces = faces + faces / 4;
	if (rails > s_rails) s_rails = rails + rails / 4;
}
