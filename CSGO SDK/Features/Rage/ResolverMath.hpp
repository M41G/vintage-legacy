#pragma once
#include <cmath>

namespace Engine {
	// Standing brute-force yaw for the given miss count. Order: backwards from us (the usual 180 anti-aim
	// facing us), their current LBY (no breaker), the common breaker deltas off it (+110, -110, +180),
	// last-move LBY +-35 when known, then facing us. A guess within 35 degrees of an earlier one is
	// dropped so no shot repeats an angle. On a known LBY breaker the raw LBY is the broken angle by
	// definition, so it is left out. Result in [-180, 180].
	inline float StandBruteYaw(int misses, float awayYaw, float lby, bool hasLastMove, float lastMoveLby, bool lbyBroken = false) {
		float raw[8];
		int rawCount = 0;
		raw[rawCount++] = awayYaw + 180.f;
		if (!lbyBroken)
			raw[rawCount++] = lby;
		raw[rawCount++] = lby + 110.f;
		raw[rawCount++] = lby - 110.f;
		raw[rawCount++] = lby + 180.f;
		if (hasLastMove) {
			raw[rawCount++] = lastMoveLby + 35.f;
			raw[rawCount++] = lastMoveLby - 35.f;
		}
		raw[rawCount++] = awayYaw;

		float picked[8];
		int count = 0;
		for (int i = 0; i < rawCount; ++i) {
			bool repeat = false;
			for (int j = 0; j < count; ++j)
				repeat |= std::abs(std::remainder(raw[i] - picked[j], 360.f)) < 35.f;
			if (!repeat)
				picked[count++] = raw[i];
		}
		return std::remainder(picked[(misses < 0 ? 0 : misses) % count], 360.f);
	}
}
