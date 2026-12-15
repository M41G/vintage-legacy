#pragma once
#include <cmath>

// The fake pushed clear of the real and the LBY: the first of fake, real + 180, real + 180 +- gap that sits at
// least `gap` from both, so a resolver reading the fake or the LBY never lands on the real head.
inline float SeparateYaw(float fake, float real, float lby, float gap) {
	const auto clear = [&](float yaw) {
		return std::abs(std::remainder(yaw - real, 360.f)) >= gap && std::abs(std::remainder(yaw - lby, 360.f)) >= gap;
	};
	const float candidates[] = { fake, real + 180.f, real + 180.f + gap, real + 180.f - gap };
	for (float yaw : candidates)
		if (clear(yaw))
			return std::remainder(yaw, 360.f);
	return std::remainder(real + 180.f, 360.f);
}
