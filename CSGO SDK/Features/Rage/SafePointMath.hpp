#pragma once
#include <cmath>

namespace Engine {
	// How far either way of the resolved yaw a safe point must still hit. Guessed modes are often a breaker
	// delta off, but a margin that wide leaves nothing safe; solace uses 30 standing and 50 walking.
	constexpr float SAFE_POINT_YAW = 45.f;

	// Turns (x, y) by `degrees` about (ox, oy). Turning the model by d about its origin is the same, for a
	// ray test, as turning the ray by -d.
	inline void RotateAboutYaw(float& x, float& y, float ox, float oy, float degrees) {
		const float r = degrees * 3.14159265f / 180.f, c = std::cos(r), s = std::sin(r);
		const float dx = x - ox, dy = y - oy;
		x = ox + dx * c - dy * s;
		y = oy + dx * s + dy * c;
	}
}
