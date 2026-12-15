#pragma once
#include <cmath>

// CS:GO air movement adds at most AIR_WISH_SPEED u/s along the wish direction (sv_air_max_wishspeed).
// A wish direction perpendicular to the velocity gains the most speed and turns the velocity by
// atan(30 / speed) per tick, so that is the strafe: toward the target side while off course, and
// alternating sides (a tight zig-zag that keeps gaining speed) once on course.
// shortcut: assumes air acceleration can add the full 30 u/s each tick (true for anything with
// max speed >= 160 at sv_airaccelerate 12 and 64 tick); heavy guns get slightly less than ideal.
constexpr float AIR_WISH_SPEED = 30.f;

inline float StrafeWishYaw(float velocityYaw, float speed, float targetYaw, bool& flip) {
	constexpr float RAD_TO_DEG = 57.2957795f;
	const float turnPerTick = std::atan2(AIR_WISH_SPEED, speed) * RAD_TO_DEG;
	const float offCourse = std::remainder(targetYaw - velocityYaw, 360.f);

	float side;
	if (std::fabs(offCourse) > turnPerTick) {
		side = offCourse > 0.f ? 1.f : -1.f;
	}
	else {
		flip = !flip;
		side = flip ? 1.f : -1.f;
	}
	return velocityYaw + side * 90.f;
}

// One ground tick as the game runs it: friction first, then acceleration against the velocity.
// Returns the wish speed to push straight back so the tick ends at targetSpeed (0 = full stop).
inline float BrakeWishSpeed(float speed, float targetSpeed, float friction, float stopSpeed,
	float accelerate, float surfaceFriction, float interval, float maxSpeed) {
	const float control = std::fmax(speed, stopSpeed);
	const float afterFriction = std::fmax(speed - control * friction * interval * surfaceFriction, 0.f);
	const float excess = afterFriction - targetSpeed;
	if (excess <= 0.f)
		return 0.f;
	return std::fmin(excess / (accelerate * interval * surfaceFriction), maxSpeed);
}

// Ideal tick: of `ticks` ground ticks that run back toward a spot `distance` ahead (starting at `speed`
// along that line, negative = moving away), how many may push before friction alone would slide us past
// it. The rest coast. Friction then acceleration per tick, as the game runs it.
// shortcut: 1D along the line, sideways velocity ignored; fine after auto stop, upgrade if it overshoots.
inline int PushTicksToReach(float distance, float speed, int ticks, float friction, float stopSpeed,
	float accelerate, float surfaceFriction, float interval, float maxSpeed) {
	const auto applyFriction = [&](float v) {
		const float drop = std::fmax(std::fabs(v), stopSpeed) * friction * interval * surfaceFriction;
		return std::copysign(std::fmax(std::fabs(v) - drop, 0.f), v);
	};
	const auto slide = [&](float v) {
		float d = 0.f;
		for (int i = 0; i < 256 && std::fabs(v) > 0.1f; ++i) {
			v = applyFriction(v);
			d += v * interval;
		}
		return d;
	};

	float traveled = 0.f;
	for (int pushed = 0; pushed < ticks; ++pushed) {
		float v = applyFriction(speed);
		v += std::fmin(accelerate * interval * maxSpeed * surfaceFriction, std::fmax(maxSpeed - v, 0.f));
		if (traveled + v * interval + slide(v) > distance)
			return pushed;
		speed = v;
		traveled += v * interval;
	}
	return ticks;
}
