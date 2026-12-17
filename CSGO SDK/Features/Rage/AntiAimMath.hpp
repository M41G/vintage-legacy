#pragma once
#include <algorithm>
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

// ---- freestanding: which scored head yaws are covered, and which one the real takes ----

inline float YawDistance(float a, float b) {
	return std::fabs(std::remainder(a - b, 360.f));
}

// Covered yaws. While every yaw can be hit (open ground) the ones within `tie` damage of the least exposed all
// count: the differences are noise there. Once any yaw is hidden, only yaws that take no damage count.
inline void FreestandSafeYaws(const float* exposure, int count, float tie, bool* safe) {
	const float safest = *std::min_element(exposure, exposure + count);
	const float limit = safest > 0.f ? safest + tie : 0.f;
	for (int i = 0; i < count; ++i)
		safe[i] = exposure[i] <= limit;
}

// How deep in cover a yaw sits: steps to the nearest uncovered yaw either way round (`count` when all are covered)
inline int FreestandDepth(const bool* safe, int count, int index) {
	for (int step = 1; step < count; ++step)
		if (!safe[(index + step) % count] || !safe[(index - step + count) % count])
			return step;
	return count;
}

// Real: the covered yaw deepest inside the covered arc; of equally deep ones those within `tie` of the best
// `preference` (exposure with the wall bonus taken off: a wall beside the head is cover too); of those the nearest
// `preferredYaw` (straight back). Nearest-to-back alone put the head on the edge of the cover, one enemy step or
// one sway from being seen. `previousReal` is kept while it stays as good and as near. Fake: the most exposed yaw
// at least 90 degrees from the real (ties go to the one furthest from it), so the head enemies see sits in the open.
struct FreestandPick { int real; int fake; };

inline FreestandPick PickFreestandYaws(const float* exposure, const float* preference, const float* yaws, int count, float preferredYaw,
	int previousReal, float tie) {
	constexpr int MAX_YAWS = 32;
	count = std::min(count, MAX_YAWS);
	bool safe[MAX_YAWS];
	int depth[MAX_YAWS];
	FreestandSafeYaws(exposure, count, tie, safe);

	int deepest = 0;
	for (int i = 0; i < count; ++i) {
		depth[i] = safe[i] ? FreestandDepth(safe, count, i) : 0;
		deepest = std::max(deepest, depth[i]);
	}
	float best = 0.f;
	bool any = false;
	for (int i = 0; i < count; ++i)
		if (depth[i] == deepest && (!any || preference[i] < best)) {
			best = preference[i];
			any = true;
		}
	const auto eligible = [&](int i) { return depth[i] == deepest && preference[i] <= best + tie; };

	int real = -1;
	for (int i = 0; i < count; ++i)
		if (eligible(i) && (real < 0 || YawDistance(yaws[i], preferredYaw) < YawDistance(yaws[real], preferredYaw)))
			real = i;

	// left/right mirror images tie: the last pick stays rather than the head flipping sides every scan
	if (previousReal >= 0 && previousReal < count && eligible(previousReal)
		&& YawDistance(yaws[previousReal], preferredYaw) <= YawDistance(yaws[real], preferredYaw) + 1.f)
		real = previousReal;

	int fake = -1;
	for (int i = 0; i < count; ++i) {
		const float away = YawDistance(yaws[i], yaws[real]);
		if (away < 90.f)
			continue;

		const bool moreExposed = fake < 0 || exposure[i] > exposure[fake];
		const bool tieButFurther = fake >= 0 && exposure[i] == exposure[fake] && away > YawDistance(yaws[fake], yaws[real]);
		if (moreExposed || tieButFurther)
			fake = i;
	}

	return { real, fake < 0 ? real : fake };
}

// Whether a head at `yaw` is covered: both scored yaws it lies between must be. Testing only the nearest one let
// a sway or jitter run half a step (15 degrees) out past the last covered sample. `yaws` are evenly spaced going
// up from yaws[0]; within a degree of a scored yaw only that one counts.
inline bool FreestandYawSafe(const float* yaws, const bool* safe, int count, float yaw) {
	const float step = 360.f / count;
	float offset = std::fmod(yaw - yaws[0], 360.f);
	if (offset < 0.f)
		offset += 360.f;
	const int below = std::min(int(offset / step), count - 1);
	const float into = offset - below * step;
	if (into < 1.f)
		return safe[below];
	if (into > step - 1.f)
		return safe[(below + 1) % count];
	return safe[below] && safe[(below + 1) % count];
}
