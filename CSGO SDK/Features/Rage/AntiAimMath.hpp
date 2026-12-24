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

// the "Half down" pitch. Enemies who see a pitch past 45 take us for faking and resolve us; at 45 or less they take us for
// a legit player and shoot the yaw we send, the fake (FamilyHook's test, 0x1007EB76, needs it on two packets in a row).
// As close under 45 as rounds safely: the head still reaches most of the way out (14.8 units of 18.7 at 89, sniper, CT)
constexpr float HALF_DOWN_PITCH = 44.f;
constexpr float DOWN_PITCH = 89.f;

// the "Auto" pitch, one enemy: their shots at our head while the server hid our real, per pitch. Half down until it gets us
// headshot more than Down does; eight made-up shots a side make it start there and take more than one lucky hit to leave
struct PitchMemory {
	int userId = 0;
	int hits[2] = {}, misses[2] = {}; // [0] half down, [1] down
	void Add(float pitch, bool hit) {
		const int side = std::fabs(pitch - DOWN_PITCH) < 1.f ? 1 : std::fabs(pitch - HALF_DOWN_PITCH) < 1.f ? 0 : -1;
		if (side >= 0)
			++(hit ? hits : misses)[side];
	}
	bool PrefersDown() const {
		return (hits[0] + 2.f) / (hits[0] + misses[0] + 8.f) > (hits[1] + 2.8f) / (hits[1] + misses[1] + 8.f);
	}
};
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

// misdirection's fake: a random yaw from `draw`, taken again while its head sits on the shooter's line to the real one,
// so an enemy who believes the fake shoots past the real. Not parked at 90 as FakeOffLine does: that gave the real's
// side away. (Some fake always fits: a real in the middle leaves both far sides, one at a side everything past the middle)
template <class Draw>
inline float RandomFake(float realYaw, float shooterYaw, Draw draw) {
	const float real = HeadSide(realYaw, shooterYaw);
	float fake = draw();
	for (int tries = 0; tries < 16 && std::fabs(HeadSide(fake, shooterYaw) - real) < FAKE_HEAD_GAP; ++tries)
		fake = draw();
	return fake;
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

// Whether a packet's first command puts the LBY and feet on its own yaw (and re-arms 0.22 s). The ground flag is the one
// from the previous packet's pose: the server tests it (0x10437EF2) before it updates it (0x10435532). So a running
// jump's first pose in the air still writes the LBY, which then stays frozen until landing, and a landing's first pose
// writes nothing. A standing update (1.1 s) goes by the same flag
inline bool LbyFollowsEyes(bool lastPoseOnGround, float speed) {
	return lastPoseOnGround && speed > 0.1f;
}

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

// ---- misdirection: the real drawn anew for every packet ----
// Across a shooter's view the head has three places to be (HeadSide): out to our left, out to our right, or the middle,
// facing them or away. The middle is where most guesses aim, so it gets the smallest share. Only spots that are
// `allowed` (freestanding's cover) are drawn, sharing out what the others leave; none allowed: `coverYaw`.
// `pick` (0..1) and `jitter` (degrees) are random; a jitter that would leave the cover is dropped
enum HeadSpot { SPOT_NONE, SPOT_LEFT, SPOT_MIDDLE, SPOT_RIGHT, SPOT_COVER };
struct SpotDraw { float yaw; HeadSpot spot; };
constexpr float SPOT_JITTER = 8.f;
struct HeadSpotShare { float offset, share; HeadSpot spot; };
constexpr HeadSpotShare HEAD_SPOTS[] = { { 90.f, 0.425f, SPOT_LEFT }, { -90.f, 0.425f, SPOT_RIGHT },
	{ 0.f, 0.075f, SPOT_MIDDLE }, { 180.f, 0.075f, SPOT_MIDDLE } };

template <class Allowed>
inline SpotDraw DrawHeadSpot(float enemyYaw, float coverYaw, float pick, float jitter, Allowed allowed) {
	float total = 0.f;
	for (const HeadSpotShare& spot : HEAD_SPOTS)
		if (allowed(enemyYaw + spot.offset))
			total += spot.share;

	SpotDraw drawn = { std::remainder(coverYaw, 360.f), SPOT_COVER };
	float at = pick * total;
	for (const HeadSpotShare& spot : HEAD_SPOTS) {
		const float centre = enemyYaw + spot.offset;
		if (!allowed(centre))
			continue;
		const float jittered = centre + std::clamp(jitter, -SPOT_JITTER, SPOT_JITTER);
		drawn = { std::remainder(allowed(jittered) ? jittered : centre, 360.f), spot.spot };
		if (at < spot.share)
			break;
		at -= spot.share;
	}
	return drawn;
}

// In the air enemies' first guesses are our LBY (frozen until we land) and straight behind our movement: a spot within a
// head's width of either is drawn again (simulated over full jumps: about one head hit in 65 fewer on average). `draw`
// makes one random spot. Nothing clear of both in that many tries (cover leaves one spot): the last one drawn
constexpr float AIR_GUESS_CLEAR = 35.f;
constexpr float AIR_MOVE_SPEED = 45.f; // under this our direction says nothing, and resolvers don't guess from it
constexpr int AIR_SPOT_TRIES = 30;

template <class Draw>
inline SpotDraw DrawAirSpot(float lby, float moveYaw, float speed, Draw draw) {
	SpotDraw spot = draw();
	for (int i = 1; i < AIR_SPOT_TRIES && (YawDistance(spot.yaw, lby) < AIR_GUESS_CLEAR
		|| (speed >= AIR_MOVE_SPEED && YawDistance(spot.yaw, moveYaw + 180.f) < AIR_GUESS_CLEAR)); ++i)
		spot = draw();
	return spot;
}

// ---- takeoff: the real on the first air packet of a running jump, with misdirection ----
// The server still writes the LBY from this packet's first command (LbyFollowsEyes) and then freezes it until we land:
// this yaw is the LBY enemies read for the whole jump. The running yaw is what last-moving-LBY resolvers aim at for the
// next 0.75 s or more, and a side spot is where the later air reals go (DrawHeadSpot), so neither. Instead:
// - cover leaves out some of the spots and straight away from the enemy is covered: straight away, which shows no side
// - else the head half way from the middle to a side spot, as they see it, facing them or away: of the four such yaws
//   the `allowed` ones that put the head a head's width or more from where the running yaw had it. Of those, the ones
//   whose head slides back to the middle as our movement turns their line to us (simulated: the others slide out onto
//   a side spot, where the air reals are, and resolvers aiming at the LBY gained); `pick` (0..1, random) among them
// - none of them: the running yaw
constexpr float TAKEOFF_TURN = 30.f;    // off facing them or away: HeadSide is then half of HEAD_OUT
constexpr float TAKEOFF_HEAD_GAP = 4.f; // a head's width across their view (FAKE_HEAD_GAP is two)

template <class Allowed>
inline float TakeoffYaw(float enemyYaw, float runYaw, float moveYaw, float pick, Allowed allowed) {
	constexpr float TO_RADIANS = 0.0174532925f;
	bool spotsLeftOut = false;
	for (const HeadSpotShare& spot : HEAD_SPOTS)
		spotsLeftOut |= !allowed(enemyYaw + spot.offset);
	if (spotsLeftOut && allowed(enemyYaw + 180.f))
		return std::remainder(enemyYaw + 180.f, 360.f);

	float fitting[4], sliding[4]; // sliding: the fitting ones whose head moves toward the middle
	int fittingCount = 0, slidingCount = 0;
	const float runSide = HeadSide(runYaw, enemyYaw);
	// the head's side goes as sin(turn) and their line turns against sin(moveYaw - enemyYaw): it shrinks when
	// sin(turn) * cos(turn) * sin(moveYaw - enemyYaw) is negative
	const float lineTurn = std::sin((moveYaw - enemyYaw) * TO_RADIANS);
	for (const float turn : { TAKEOFF_TURN, -TAKEOFF_TURN, 180.f - TAKEOFF_TURN, TAKEOFF_TURN - 180.f }) {
		const float yaw = enemyYaw + turn;
		if (!allowed(yaw) || std::fabs(HeadSide(yaw, enemyYaw) - runSide) < TAKEOFF_HEAD_GAP)
			continue;
		fitting[fittingCount++] = yaw;
		if (std::sin(2.f * turn * TO_RADIANS) * lineTurn < 0.f)
			sliding[slidingCount++] = yaw;
	}
	const float* yaws = slidingCount > 0 ? sliding : fitting;
	const int count = slidingCount > 0 ? slidingCount : fittingCount;
	if (count == 0)
		return std::remainder(runYaw, 360.f);
	return std::remainder(yaws[std::min(int(pick * count), count - 1)], 360.f);
}
