#pragma once
#include <algorithm>
#include <cmath>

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

// ---- anti-brute: keep the head where an enemy's shots haven't been going ----

// Across a shooter's view, how far to the side our head sits (+ their right, units) with the real at `yaw`: a pitched
// down model's head sits about HEAD_OUT out along its yaw. Facing them or away puts it in the middle
constexpr float HEAD_OUT = 10.f;
inline float HeadSide(float yaw, float shooterYaw) {
	return HEAD_OUT * std::sin((yaw - shooterYaw) * 0.0174532925f);
}

// The head side furthest from every side an enemy shot at lately (misses where the bullet passed, hits where our
// head was). Sides within half a unit of the best tie, and `pick` (0..1, random) chooses among them, so the same
// shots don't always lead to the same answer. Never past 5 units: that is 30 off facing them or away. Further out the
// head is sideways to them, the easiest head to hit (logs: picked -10, headshot square to them)
inline float PickHeadSide(const float* shots, int count, float pick) {
	static constexpr float CANDIDATES[] = { -5.f, -3.f, -1.f, 1.f, 3.f, 5.f };
	// two passes: the best first, then every side within half a unit of it (one pass dropped earlier near-ties)
	float nearest[6], best = -1.f, tied[6];
	for (int c = 0; c < 6; ++c) {
		nearest[c] = count > 0 ? 1e9f : 0.f;
		for (int i = 0; i < count; ++i)
			nearest[c] = std::min(nearest[c], std::fabs(CANDIDATES[c] - shots[i]));
		best = std::max(best, nearest[c]);
	}
	int ties = 0;
	for (int c = 0; c < 6; ++c)
		if (best - nearest[c] <= 0.5f)
			tied[ties++] = CANDIDATES[c];
	return tied[std::min(int(pick * ties), ties - 1)];
}

// Never sideways to an enemy: a real 45-135 off the way to them (either side) has the head out to the side, where
// we kept being hit (logs: headshots with the real 82 and 106 off them). Turned to the nearer edge of facing them
// (45) or facing away (135); anything else is left as it is
constexpr float SIDEWAYS_FROM = 45.f, SIDEWAYS_TO = 135.f;
inline float NotSideways(float yaw, float enemyYaw) {
	const float rel = std::remainder(yaw - enemyYaw, 360.f);
	const float off = std::fabs(rel);
	if (off <= SIDEWAYS_FROM || off >= SIDEWAYS_TO)
		return yaw;
	const float edge = off - SIDEWAYS_FROM < SIDEWAYS_TO - off ? SIDEWAYS_FROM : SIDEWAYS_TO;
	return std::remainder(enemyYaw + (rel < 0.f ? -edge : edge), 360.f);
}

// The fake's head off the shooter's line to the real head. A fake straight behind or in front of the real, as they see
// it (the real facing away, the fake 180 from it), puts both heads on one line from their eye, and a bullet at the fake
// went on into the real. Closer than two head widths across their view, the fake goes fully out to the side away from
// the real: 90 off their line, which keeps it at least 90 from a real that isn't sideways
constexpr float FAKE_HEAD_GAP = 8.f;
inline float FakeOffLine(float fakeYaw, float realYaw, float shooterYaw) {
	const float real = HeadSide(realYaw, shooterYaw);
	if (std::fabs(HeadSide(fakeYaw, shooterYaw) - real) >= FAKE_HEAD_GAP)
		return std::remainder(fakeYaw, 360.f);
	return std::remainder(shooterYaw + (real >= 0.f ? -90.f : 90.f), 360.f);
}

// The two reals that put the head at `side`: one facing the shooter, one facing away
inline void YawsForSide(float side, float shooterYaw, float& toward, float& away) {
	const float turn = std::asin(std::clamp(side / HEAD_OUT, -1.f, 1.f)) * 57.2957795f;
	toward = std::remainder(shooterYaw + turn, 360.f);
	away = std::remainder(shooterYaw + 180.f - turn, 360.f);
}

// A breaker delta for this flick, `pick` (0..1, random) across 40-82, 98-112 and 128-170: clear of the 90, 120 and 180
// the resolvers in the collected configs brute-force, and never under the 35 the server needs to move the LBY
inline float RandomBreakDelta(float pick) {
	static constexpr float RANGES[][2] = { { 40.f, 82.f }, { 98.f, 112.f }, { 128.f, 170.f } };
	float total = 0.f;
	for (const auto& range : RANGES)
		total += range[1] - range[0];
	float at = std::clamp(pick, 0.f, 0.9999f) * total;
	for (const auto& range : RANGES) {
		if (at < range[1] - range[0])
			return range[0] + at;
		at -= range[1] - range[0];
	}
	return RANGES[0][0];
}

// ---- LBY breaker: the server's standing feet (1.36.2.9 server.dll, CCSGOPlayerAnimState::SetupVelocity 0x104377D0) ----
// Once per packet, on its first command (eye = that command's yaw, dt = time since the last update): the feet are pulled
// to within maxYaw of the eye, then turn toward the LBY at 100 deg/s. A due LBY update moves the LBY onto the eye only
// when the eye is then more than 35 from the feet

constexpr float FEET_TURN_RATE = 100.f;
constexpr float LBY_UPDATE_DELTA = 35.f;
// shortcut: the standing max body yaw is taken as 58 (no duck, no speed); read the anim state's if crouched flicks fall short
constexpr float STANDING_MAX_YAW = 58.f;

inline float StandingFeet(float feet, float eye, float lby, float dt, float maxYaw = STANDING_MAX_YAW) {
	const float eyeToFeet = std::remainder(feet - eye, 360.f);
	if (eyeToFeet > maxYaw)
		feet = eye + maxYaw;
	else if (eyeToFeet < -maxYaw)
		feet = eye - maxYaw;
	const float toLby = std::remainder(lby - feet, 360.f), step = FEET_TURN_RATE * std::max(dt, 0.f);
	feet += std::clamp(toLby, -step, step);
	return std::remainder(feet, 360.f);
}

// would a first command with yaw `eye` move a due LBY
inline bool FlickMovesLby(float feet, float eye, float lby, float dt) {
	return YawDistance(eye, StandingFeet(feet, eye, lby, dt)) > LBY_UPDATE_DELTA;
}

// the flick yaw nearest `wanted` that still moves the LBY (FamilyHook's flick search, solved instead of swept): past
// the 35 by a margin and by what the feet can turn toward it this update (Vintage compared with the last LBY, and a
// flick just over 35 from it could land inside 35 of the feet and move nothing)
inline float ClearFlick(float wanted, float feet, float lby, float dt) {
	if (FlickMovesLby(feet, wanted, lby, dt))
		return std::remainder(wanted, 360.f);
	const float need = std::min(LBY_UPDATE_DELTA + 2.f + FEET_TURN_RATE * std::max(dt, 0.f), STANDING_MAX_YAW - 1.f);
	const float side = std::remainder(wanted - feet, 360.f) >= 0.f ? 1.f : -1.f;
	// nearest first; then past the 58 (the feet are pulled to 58 from the eye and turn back from there), then the
	// other side. Capped at 57 alone it fell short on a long packet with the LBY on the flick's side (audit)
	for (const float offset : { side * need, side * (STANDING_MAX_YAW + 2.f), -side * need, -side * (STANDING_MAX_YAW + 2.f) }) {
		const float flick = std::remainder(feet + offset, 360.f);
		if (FlickMovesLby(feet, flick, lby, dt))
			return flick;
	}
	return std::remainder(feet + side * (STANDING_MAX_YAW + 2.f), 360.f);
}

// ---- distortion: the real moved about, only where the server reads it and only where it stays hidden ----
// Applied on a packet's first command (the one the server builds our hitbox from), standing. `phase` is 0..1: Sway's
// position in its cycle, or Hop's random pick. The offset from `base` is tried at full size, then shrunk toward the
// base until `allowed` (cover, not sideways, clear of the LBY) takes it; nothing allowed leaves the base as it was
enum DistortMode { DISTORT_OFF = 0, DISTORT_SWAY, DISTORT_HOP, DISTORT_DODGE };

template <class Allowed>
inline float DistortYaw(int mode, float base, float range, float phase, Allowed allowed) {
	if (mode == DISTORT_OFF || range <= 0.f)
		return std::remainder(base, 360.f);
	range = std::min(range, 90.f); // old configs saved up to 360: the full circle faced the enemy (audit)
	const float offset = mode == DISTORT_SWAY ? range * std::sin(phase * 6.28318531f) : range * (2.f * phase - 1.f);
	for (const float scale : { 1.f, 0.75f, 0.5f, 0.25f }) {
		const float yaw = std::remainder(base + offset * scale, 360.f);
		if (allowed(yaw))
			return yaw;
	}
	return std::remainder(base, 360.f);
}

// ---- misdirection: the real away from every angle a resolver tries first ----
// Standing, resolvers (ours: ResolverMath.hpp, StandBruteYaw) try backwards from the shooter first, then the side with
// the most cover, the LBY, LBY +-120 and +180, the last moving LBY +-35, then facing the shooter. Backwards and the
// covered side are exactly where a plain 180 and freestanding put the real. Among the allowed yaws (cover, not
// sideways, clear of the LBY) within `searchRange` of `base`, the one whose nearest guess is furthest; a head is about
// 30 degrees wide at its distance from the origin, so 30 clear of every guess is a miss. Nearer `base` wins near-ties
// `previous`: last packet's pick, held unless another is clearly better (10 degrees clearer): two edges scoring the same
// (never-sideways leaves +-45 off backwards) otherwise traded places with every jitter step and mouse twitch (audit)
template <class Allowed>
inline float MisdirectionYaw(float base, const float* guesses, int count, float searchRange, Allowed allowed, float previous = 1e9f) {
	float best = std::remainder(base, 360.f), bestScore = -1.f;
	for (float offset = -searchRange; offset <= searchRange + 0.01f; offset += 5.f) {
		const float yaw = std::remainder(base + offset, 360.f);
		if (!allowed(yaw))
			continue;
		float nearest = 180.f;
		for (int i = 0; i < count; ++i)
			nearest = std::min(nearest, YawDistance(yaw, guesses[i]));
		float score = std::min(nearest, 45.f) - std::fabs(offset) * 0.02f; // past 45 clear, closer to base is better
		// held only while still a head's width clear of every guess: a flick moving the LBY guesses next to it otherwise
		// kept a pick they now cover (audit)
		if (previous < 1e8f && YawDistance(yaw, previous) <= 5.f && nearest >= 30.f)
			score += 10.f;
		if (score > bestScore)
			bestScore = score, best = yaw;
	}
	return best;
}
