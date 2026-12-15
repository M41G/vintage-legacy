#pragma once
#include <algorithm>
#include <cmath>

namespace Engine {
	// Stepping an enemy through the ticks they choked: the server simulated each of them, so we animate each
	// one too instead of a single step at the start of the choke.

	// Which choked tick (1..ticks) the server landed them on, from the landing layer's start time; 0 when the
	// landing didn't happen inside this choke window.
	inline int LandTick(float landTime, float previousSimTime, float interval, int ticks) {
		if (ticks < 1 || interval <= 0.f || landTime <= previousSimTime)
			return 0;
		const int tick = static_cast<int>(std::ceil((landTime - previousSimTime) / interval - 0.001f));
		return tick >= 1 && tick <= ticks ? tick : 0;
	}

	// On the ground at choked tick `tick` (1..ticks)? From the landing tick when we know it; otherwise they
	// keep the previous update's state until the last tick, which is the current update's.
	inline bool GroundAt(int tick, int ticks, int landTick, bool previousOnGround, bool currentOnGround) {
		if (landTick > 0)
			return tick >= landTick;
		return tick >= ticks ? currentOnGround : previousOnGround;
	}

	// Fraction of the way from the previous update to the current one at choked tick `tick`.
	inline float StepFraction(int tick, int ticks) {
		return ticks > 0 ? std::clamp(static_cast<float>(tick) / ticks, 0.f, 1.f) : 1.f;
	}
}
