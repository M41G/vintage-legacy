#pragma once
#include "../../SDK/Classes/Player.hpp"

// The looks: our own model posed differently on our own screen. The real poses, layers and bones stay what they are for
// everything else (the shot's eye height reads the head bone): a second skeleton is built next to them and stands in the
// bone cache only from Show (InterpolateServerEntities, before anything is drawn) to Hide (the frame's end). The attachment
// points move in the same window, also for another model's (ShownModel.hpp)
namespace ShownPose {
	void Build(C_CSPlayer* local); // on a sent command, right after the real bones are built
	void Show(C_CSPlayer* local, const matrix3x4_t& world);
	void Hide();
	const matrix3x4_t* RealBones(const void* entity); // while shown: the bones logic must read; else null
}
