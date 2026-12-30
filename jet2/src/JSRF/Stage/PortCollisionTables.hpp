/* JSRF Rewired: how many records the collision manager's tables hold.

Each frame it gathers the stage's faces and rails near whoever asks (the players, the camera, the crowd), and the
hits found among them, in tables the game never checks: past the end it wrote over the next one. The game's own
stages stay far below; a finely made stage from the mod tool doesn't, and the faces' corners then lay where the rails'
addresses were. The port's tables are larger, and a full one takes no more (TABLE_FULL). About 30 MB, of which only
what is filled is touched. */
#ifndef PORT_COLLISION_TABLES_HPP
#define PORT_COLLISION_TABLES_HPP

#ifdef JSRF_PORT
enum {
	STAGE_FACES      = 65536,   // 1500 in the game
	STAGE_RAILS      = 16384,   // 600, as the rest
	STAGE_HITS       = 32768,
	STAGE_RAIL_HITS  = 16384,
	OBJECT_FACES     = 16384,
	OBJECT_RAILS     = 16384,
	OBJECT_HITS      = 16384,
	OBJECT_RAIL_HITS = 16384,
	COLLIDER_HITS    = 16384    // 1000
};
#define TABLE_FULL(count, room) ((count) >= (room))

void PortCollisionCount(unsigned faces, unsigned rails);   // a frame's: in the log when past the game's own room
#else
enum {
	STAGE_FACES = 1499, STAGE_RAILS = 600, STAGE_HITS = 600, STAGE_RAIL_HITS = 600,
	OBJECT_FACES = 599, OBJECT_RAILS = 600, OBJECT_HITS = 600, OBJECT_RAIL_HITS = 600, COLLIDER_HITS = 1000
};
#define TABLE_FULL(count, room) false
#endif

#endif
