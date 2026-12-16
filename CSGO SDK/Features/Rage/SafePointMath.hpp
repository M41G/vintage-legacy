#pragma once
#include <cmath>
#include <initializer_list>

namespace Engine {
	// A safe point is where the models they could be showing overlap (the HvH meaning): it must still hit
	// with the model turned from our resolved yaw to their LBY and to the yaw they sent (the fake). Writes
	// those turns, wrapped to -180..180 and skipping any under a degree (same model), and returns how many.
	inline int SafePointTurns(float resolved, float lby, float sent, float (&turns)[2]) {
		int count = 0;
		for (float other : { lby, sent }) {
			const float turn = std::remainder(other - resolved, 360.f);
			if (std::fabs(turn) >= 1.f)
				turns[count++] = turn;
		}
		return count;
	}

	// Turns (x, y) by `degrees` about (ox, oy). Turning the model by d about its origin is the same, for a
	// ray test, as turning the ray by -d.
	inline void RotateAboutYaw(float& x, float& y, float ox, float oy, float degrees) {
		const float r = degrees * 3.14159265f / 180.f, c = std::cos(r), s = std::sin(r);
		const float dx = x - ox, dy = y - oy;
		x = ox + dx * c - dy * s;
		y = oy + dx * s + dy * c;
	}
}
