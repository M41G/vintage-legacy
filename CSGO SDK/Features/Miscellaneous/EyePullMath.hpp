#pragma once
#include <algorithm>

// The game's eye pull (ModifyEyePosition): landing, ducking or in the air the eye is drawn down toward the head bone
// (+1.7, already in `head`): nothing within 4 units of it, all the way from 10. Heights above the origin.
inline float PulledEyeHeight(float eye, float head) {
	if (eye <= head)
		return eye;
	const float blend = std::clamp((eye - head - 4.f) / 6.f, 0.f, 1.f);
	return eye + (head - eye) * (blend * blend * (3.f - 2.f * blend));
}

// While landing, the server's head is behind ours in time: a third of the way from our pose now back toward our pose at
// the packet's first command. Early in a landing the head drops, so the server's sits higher than ours; late in a long
// one it rises again, so the server's sits lower (an 86-ticks-in landing after a big drop: server eye 48.7 under our head
// 50.7, where a constant +6 lag aimed from 59.7).
// The lag grows with time on the ground: a third early on, past half from 12 ticks (logs: 15, 18 and 21 ticks needed 0.58,
// 0.54 and 0.61; under 12, 0.11 to 0.46 around 0.3).
// shortcut: fitted to the 68 standing landing shots measured from two impacts (2026-12-20, six batches): mean -0.4 units,
// mean |off| 1.75 (one fraction for all: 2.0). Late landings (40+ ticks, head rising again) still miss by up to 7; re-fit
// from the shot report's "eye:" lines
constexpr float LAND_HEAD_LAG_EARLY = 0.30f, LAND_HEAD_LAG_LATE = 0.54f;
constexpr int LAND_HEAD_LAG_LATE_TICKS = 12;
inline float LandingEyeHeight(float eye, float headNow, float headAtPacketStart, int groundTicks) {
	const float fraction = groundTicks < LAND_HEAD_LAG_LATE_TICKS ? LAND_HEAD_LAG_EARLY : LAND_HEAD_LAG_LATE;
	return PulledEyeHeight(eye, headNow + fraction * (headAtPacketStart - headNow));
}
