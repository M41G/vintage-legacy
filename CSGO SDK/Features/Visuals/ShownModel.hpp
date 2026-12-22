#pragma once
#include "../../SDK/Classes/Player.hpp"

// The agent changer: our own player drawn as another of the game's player models, on our own screen. The entity keeps the
// server's model, bones, hitboxes, sequences and eye; only the draw call gets the other mesh, with the same pose carried
// over (ShownModelMath.hpp). So nothing is left to undo when it goes off
namespace ShownModel {
	void Update(C_CSPlayer* local); // each frame before anything is drawn: finds the model, loads it the first time
	bool Shown();                   // a model is picked for our team, and loaded

	// Whether this draw is of us or our body with a model to show instead. If so the copies `state` and `info` are made
	// to draw it, posed as `real` into `bones` (MAXSTUDIOBONES of them)
	bool Replace(DrawModelState_t& state, ModelRenderInfo_t& info, const matrix3x4_t* real, matrix3x4_t* bones);

	// gloves worn by us or our body: the bare skin in them as the shown model's (the game takes the real model's)
	void MatchGloveSkin(const DrawModelState_t& state, ModelRenderInfo_t& info);

	// the bomb, kit, grenades and holsters on the shown model's places for them. `slots`: our attachments, `stride` bytes each
	void PlaceAttachments(C_CSPlayer* local, uint8_t* slots, int count, int stride);
}
