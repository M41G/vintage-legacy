#pragma once
#include <cmath>

namespace Engine {
	// How far out our shoulder and leg are. Round a corner an enemy reaches that side of us first, often through the corner's
	// edge. (simulated on the owner's 80 logged scout peeks, how many stayed hidden until our shot had run: choking from 12
	// units out 72%, from 8 or 16 61%, from our middle 7%)
	constexpr float PEEK_BODY_SIDE = 12.f;

	struct FlatOffset { float x, y; };

	// the side of us an enemy reaches first, as an offset from our middle: across his line to us, the way we are moving
	inline FlatOffset LeadingSide(float toUsX, float toUsY, float velocityX, float velocityY) {
		const float distance = std::sqrt(toUsX * toUsX + toUsY * toUsY);
		if (distance < 1.f)
			return { 0.f, 0.f };
		const float acrossX = -toUsY / distance, acrossY = toUsX / distance;
		const float out = acrossX * velocityX + acrossY * velocityY < 0.f ? -PEEK_BODY_SIDE : PEEK_BODY_SIDE;
		return { acrossX * out, acrossY * out };
	}
}
