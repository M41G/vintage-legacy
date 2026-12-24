#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

// How much of a finish is left at a spot of the texture, 1 all of it .. 0 bare metal: chips and long scratches that start
// at a few places and spread with the wear, the same ones for the same seed.
inline float paint_left(float u, float v, float wear, std::int32_t seed) noexcept
{
	const auto hash = [seed](int x, int y, int layer) {
		std::uint32_t h = std::uint32_t(x) * 374761393u + std::uint32_t(y) * 668265263u + std::uint32_t(layer) * 2246822519u + std::uint32_t(seed) * 3266489917u;
		h = (h ^ h >> 13) * 1274126177u;
		return float((h ^ h >> 16) & 0xFFFF) / 65535.0f;
	};
	const auto noise = [&](float x, float y, int layer) {
		const float left = std::floor(x), top = std::floor(y);
		float a = x - left, b = y - top;
		a = a * a * (3.0f - 2.0f * a), b = b * b * (3.0f - 2.0f * b);
		const int i = int(left), j = int(top);
		const float upper = hash(i, j, layer) + (hash(i + 1, j, layer) - hash(i, j, layer)) * a;
		const float lower = hash(i, j + 1, layer) + (hash(i + 1, j + 1, layer) - hash(i, j + 1, layer)) * a;
		return upper + (lower - upper) * b;
	};
	if (wear < 0.01f)
		return 1.0f;
	const float chips = 0.55f * noise(u * 9, v * 9, 0) + 0.28f * noise(u * 27, v * 27, 1) + 0.17f * noise(u * 90, v * 90, 2);
	const float scratches = noise((u + v * 0.35f) * 14, (v - u * 0.35f) * 170, 3) * 0.75f + noise(u * 11, v * 11, 4) * 0.25f;
	const float gone = (std::max)((chips - (0.80f - wear * 0.42f)) * 14.0f, (scratches - (0.93f - wear * 0.24f)) * 12.0f);
	return 1.0f - std::clamp(gone, 0.0f, 0.92f);
}
