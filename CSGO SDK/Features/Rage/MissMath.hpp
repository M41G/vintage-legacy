#pragma once

// Was a miss our side's doing: did the bullet leave from where we aimed from, and go where we aimed it? None: it did, so
// the reason is theirs (the yaw guess, another record), a wall or spread
enum class OurFault { None, HitFirst, Position, EyeHeight, Aim };

// what the server's answer shows about a shot
struct ShotFacts {
	float movedFlat = 0.f, movedUp = 0.f; // its origin for us minus ours once it had run the shot's packet (0: not measured)
	bool hitFirst = false;             // the server ran a hit on us before the shot, too late for our prediction to count it in
	bool offAim = false;               // the bullet went outside the spread cone, units off at the target
	float offRight = 0.f, offUp = 0.f; // by how much, seen along the aim
	bool eyeMoving = false;            // landing, ducking or in the air: the server draws the eye toward the head bone
	float eyeOff = 0.f;                // our eye height minus the server's, from two impacts (0: not measured)
};

constexpr float MISS_UNITS = 2.5f; // a smaller error still hits a head

// The server's answer shows us at the END of the shot's packet: a hit's drag after the shot moved us there, not the bullet.
// So where it had us counts only when the bullet itself ended beside the aim line by more than its spread there
constexpr bool LeftAimLine(float unitsOff, float cone, float distance) { return unitsOff > MISS_UNITS + cone * distance; }
// logged: we were 3.7 units off by the packet's end, the bullet 3.0 after 1557 units; hit first, the bullet 16.0 off after 97
static_assert(!LeftAimLine(3.f, 0.0033f, 1557.f) && LeftAimLine(16.f, 0.0033f, 97.f));

constexpr bool MovedFrom(const ShotFacts& facts) {
	return facts.movedFlat > MISS_UNITS || facts.movedUp > MISS_UNITS || facts.movedUp < -MISS_UNITS;
}

constexpr OurFault JudgeOurSide(const ShotFacts& facts) {
	const auto size = [](float value) { return value < 0.f ? -value : value; };
	// the hit alone, too: it slows us (walked back by the end of the packet, the position reads right again) and kicks the aim
	if (facts.hitFirst && (MovedFrom(facts) || facts.offAim))
		return OurFault::HitFirst;
	if (MovedFrom(facts))
		return OurFault::Position;
	if (facts.eyeMoving && (size(facts.eyeOff) > MISS_UNITS || (facts.offAim && size(facts.offUp) > size(facts.offRight))))
		return OurFault::EyeHeight;
	return facts.offAim ? OurFault::Aim : OurFault::None;
}

// logged shots of 2026-12-23. Slowed by a hit the server saw first, the bullet went into the corner: it read "occlusion"
static_assert(JudgeOurSide({ .movedFlat = 24.8f, .hitFirst = true }) == OurFault::HitFirst);
// hit while the shot waited in a held packet, back at the spot by its end (0.0 off there): the bullet went 16.8 units right
static_assert(JudgeOurSide({ .hitFirst = true, .offAim = true, .offRight = 16.8f }) == OurFault::HitFirst);
// standing up: the server fired from 53.9, we aimed from 46.4
static_assert(JudgeOurSide({ .eyeMoving = true, .eyeOff = -7.5f }) == OurFault::EyeHeight);
// a hit that changed nothing we can measure leaves the other reasons, and so does a bullet that went where we aimed
static_assert(JudgeOurSide({ .movedFlat = 1.f, .hitFirst = true }) == OurFault::None);
static_assert(JudgeOurSide({ .offRight = 9.f, .eyeMoving = true, .eyeOff = 0.6f }) == OurFault::None);
