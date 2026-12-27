/* JSRF Rewired (port only, not part of the original game): slips in the game's model files, put right as a
file is read; the file itself stays as it is.

Clutch's right ear (Clutch.dat, model 1, the resting face): its 4 triangles are a part of their own with
material 0xFFFFFF, an exporter's default, drawn without a light; the same triangles in his blinking faces
(models 2 and 3) have the face's material. The ear was one flat colour, and with the original's pixel shader
for such parts a graffiti lay over it (CLayeredProgress_MAYBE::DrawPartsByMaterial). */
#ifdef JSRF_PORT
#include "PlayerFileLoaders.hpp"
#include "../Effect/CLensFlare.hpp"
#include "SaveData.hpp"

// One of a player's models, its pointers relocated and nothing made from it yet: model is its place in the
// .dat's section 1. A file changed by a mod is left alone unless it has the very same slip.
void PortFixPlayerModel(UINT characterId, UINT model, ProgressNode * nodes, UINT count) {
	if ((characterId & 0xFF) != ePLAYERCHARID_CLUTCH || model != 1 || count == 0) return;
	ProgressNode * face = &nodes[count - 1];   // the skinned mesh, after the bones
	if (face->parts == NULL || face->textures == NULL || face->partCount != 3) return;
	ProgressMeshPart * skin = &face->parts[1];
	ProgressMeshPart * ear = &face->parts[2];
	if (ear->triangles != 4 || (UINT)ear->texture >= face->textureCount || (UINT)skin->texture >= face->textureCount) return;
	if ((face->textures[ear->texture].specular & 0xFFFFFF) == 0xFFFFFF) ear->texture = skin->texture;
}
#endif
