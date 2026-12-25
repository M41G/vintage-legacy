#pragma once
#include <cmath>
#include <initializer_list>

// CS:GO air movement adds at most AIR_WISH_SPEED u/s along the wish direction (sv_air_max_wishspeed).
// When a tick can add all of it, a wish direction perpendicular to the velocity gains the most speed. With less (slow
// guns, and near the top of a jump) pointing it a little forward gains more. So that is the strafe: toward the target
// side while off course, and alternating sides (a tight zig-zag that keeps gaining speed) once on course.
constexpr float AIR_WISH_SPEED = 30.f;

// the most speed one air tick can add. While rising at 140 u/s or less the game cuts it to a quarter (server.dll 0x1027331b).
// It decides that at the end of the tick before, with half that tick's gravity still to come: hand it SpeedWhenJudged
inline float SpeedWhenJudged(float verticalSpeed, float gravity, float interval) { return verticalSpeed + gravity * interval * 0.5f; }
inline float AirAccel(float airAccelerate, float maxSpeed, float verticalSpeed, float interval) {
	return airAccelerate * maxSpeed * interval * (verticalSpeed > 0.f && verticalSpeed <= 140.f ? 0.25f : 1.f);
}

inline float StrafeWishYaw(float velocityYaw, float speed, float targetYaw, float airAccel, bool& flip) {
	constexpr float RAD_TO_DEG = 57.2957795f;
	const float offCourse = std::remainder(targetYaw - velocityYaw, 360.f);
	const float added = std::fmin(airAccel, AIR_WISH_SPEED);
	// speed along the wish that leaves room for all of it; none when turning back, where it would only push the old way
	const float forward = std::fabs(offCourse) < 90.f ? std::fmin((AIR_WISH_SPEED - added) / speed, 1.f) : 0.f;
	const float sideways = std::sqrt(1.f - forward * forward);
	const float turnPerTick = std::atan2(added * sideways, speed + added * forward) * RAD_TO_DEG;

	float side;
	if (std::fabs(offCourse) > turnPerTick) {
		side = offCourse > 0.f ? 1.f : -1.f;
	}
	else {
		flip = !flip;
		side = flip ? 1.f : -1.f;
	}
	return velocityYaw + side * std::atan2(sideways, forward) * RAD_TO_DEG;
}

// CS:GO's ground acceleration: each tick adds min(accelerate * interval * maxSpeed * surfaceFriction,
// wish - speed along the wish), whatever the wish speed is (Quake scaled it by the wish). Logs: from 7.9 u/s
// a 77 u/s wish pushed back 21.05 u/s (5.5 * 245 / 64), to -13.1.
inline float GroundAccel(float accelerate, float interval, float maxSpeed, float surfaceFriction) {
	return accelerate * interval * maxSpeed * surfaceFriction;
}

// One ground tick as the game runs it: friction first, then acceleration against the velocity.
// Returns the wish speed to push straight back so the tick ends at targetSpeed (0 = full stop).
// Pushing back adds min(accel, wish + speed), so a push smaller than one tick's accel can't stop on a
// speed above 0: it stops (ends at -wish), which is what a brake wants.
inline float BrakeWishSpeed(float speed, float targetSpeed, float friction, float stopSpeed,
	float accelerate, float surfaceFriction, float interval, float maxSpeed) {
	const float control = std::fmax(speed, stopSpeed);
	const float afterFriction = std::fmax(speed - control * friction * interval * surfaceFriction, 0.f);
	const float excess = afterFriction - targetSpeed;
	if (excess <= 0.f)
		return 0.f;
	return excess >= GroundAccel(accelerate, interval, maxSpeed, surfaceFriction) ? maxSpeed : 0.1f;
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

// One ground tick solved exactly: the wish vector (world x, y; its length is the wish speed) that makes the
// velocity after friction and acceleration equal (tx, ty), or the most the game allows toward it.
inline void WishForVelocity(float vx, float vy, float tx, float ty, float friction, float stopSpeed, float accelerate,
	float surfaceFriction, float interval, float maxSpeed, float& wishX, float& wishY) {
	const float speed = std::hypot(vx, vy);
	const float kept = speed < 0.1f ? 0.f : std::fmax(speed - std::fmax(speed, stopSpeed) * friction * interval * surfaceFriction, 0.f) / speed;
	const float fx = vx * kept, fy = vy * kept;
	const float ex = tx - fx, ey = ty - fy, change = std::hypot(ex, ey);
	wishX = wishY = 0.f;
	if (change < 1e-4f)
		return;
	const float dx = ex / change, dy = ey / change;
	const float along = fx * dx + fy * dy;          // speed already along the change
	// the game adds min(accel, wish - along): within one tick's accel, wish = change + along adds exactly
	// `change`; past it, push all out. A wish can't be negative, so a smaller change than -along is out of reach
	float wish = maxSpeed;
	if (change <= GroundAccel(accelerate, interval, maxSpeed, surfaceFriction))
		wish = std::fmin(std::fmax(change + along, 0.1f), maxSpeed);
	wishX = dx * wish;
	wishY = dy * wish;
}

// One ground tick as the game runs it: friction, then acceleration along the wish (its length is the wish speed).
inline void StepGroundVelocity(float& vx, float& vy, float wishX, float wishY, float friction, float stopSpeed,
	float accelerate, float surfaceFriction, float interval, float maxSpeed) {
	const float speed = std::hypot(vx, vy);
	const float kept = speed < 0.1f ? 0.f : std::fmax(speed - std::fmax(speed, stopSpeed) * friction * interval * surfaceFriction, 0.f) / speed;
	vx *= kept;
	vy *= kept;
	float wish = std::hypot(wishX, wishY);
	if (wish <= 0.f)
		return;
	const float dx = wishX / wish, dy = wishY / wish;
	wish = std::fmin(wish, maxSpeed);
	const float add = wish - (vx * dx + vy * dy);
	if (add <= 0.f)
		return;
	const float step = std::fmin(GroundAccel(accelerate, interval, maxSpeed, surfaceFriction), add);
	vx += dx * step;
	vy += dy * step;
}

// How far Brake carries us from `speed` until we are at or under `targetSpeed`: each tick pushes straight back
// as BrakeWishSpeed asks, friction then acceleration, and the move uses the speed after both, as the game does.
// `ticks`, when given, gets how many ticks that takes.
inline float BrakeDistance(float speed, float targetSpeed, float friction, float stopSpeed, float accelerate,
	float surfaceFriction, float interval, float maxSpeed, int* ticks = nullptr) {
	float distance = 0.f;
	int tick = 0;
	for (; tick < 128 && speed > targetSpeed; ++tick) {
		const float wish = BrakeWishSpeed(speed, targetSpeed, friction, stopSpeed, accelerate, surfaceFriction, interval, maxSpeed);
		float vx = speed, vy = 0.f;
		StepGroundVelocity(vx, vy, -wish, 0.f, friction, stopSpeed, accelerate, surfaceFriction, interval, maxSpeed);
		speed = std::fmax(vx, 0.f);
		distance += speed * interval;
	}
	if (ticks)
		*ticks = tick;
	return distance;
}

// Fake walk: may this command still push? The packet must END standing still (the server animates us on the next
// packet's first command, and reads "standing" there), so a command pushes only if, after one more tick of
// acceleration, Brake can still bring us to a stop in the commands left after it. Braking as late as that allows
// is the fastest cycle the rule permits; it used to brake for the whole second half and stood still for the last ticks.
// `speed` is along the push, `commandsAfter` how many commands of this packet come after this one.
inline bool FakeWalkMayPush(float speed, int commandsAfter, float friction, float stopSpeed, float accelerate,
	float surfaceFriction, float interval, float maxSpeed) {
	float vx = speed, vy = 0.f;
	StepGroundVelocity(vx, vy, maxSpeed, 0.f, friction, stopSpeed, accelerate, surfaceFriction, interval, maxSpeed);
	int ticks = 0;
	BrakeDistance(std::fmax(vx, 0.f), 0.f, friction, stopSpeed, accelerate, surfaceFriction, interval, maxSpeed, &ticks);
	return ticks <= commandsAfter;
}

// The velocity to have after this tick on the way to a spot (dx, dy) away: the braking curve
// speed^2 = 2 * brake * distance, capped at max speed, and close in a fraction (`gain`) of what would land on
// it next tick; less than all of it keeps a reading a few ticks old from swinging us across the spot.
inline void ApproachVelocity(float dx, float dy, float brake, float gain, float maxSpeed, float interval, float& tx, float& ty) {
	const float distance = std::hypot(dx, dy);
	tx = ty = 0.f;
	if (distance < 1e-4f)
		return;
	const float speed = std::fmin(std::fmin(maxSpeed, std::sqrt(2.f * brake * distance)), gain * distance / interval);
	tx = dx / distance * speed;
	ty = dy / distance * speed;
}

// Walks onto a spot from position and velocity readings that may trail the game by a few ticks (prediction
// restored, choke): from how each reading follows its own past inputs it works out that lag, steps the reading
// forward over the inputs not in it yet, then asks for the next tick's velocity. Set the physics fields each tick.
struct SpotWalker {
	static constexpr int MAX_LAG = 3;
	float friction = 5.2f, stopSpeed = 80.f, accelerate = 5.5f, surfaceFriction = 1.f, interval = 1.f / 64.f, maxSpeed = 250.f;
	float brake = 1400.f, gain = 0.6f;
	float arrive = 0.f; // this close, ask to stand still: a nudge toward the spot under friction's 6.5 u/s floor never settles
	int lag = 2;

	// reading: (dx, dy) from us to the spot and our velocity. Out: this tick's wish, and the present distance
	// to the spot and speed once the lag is stepped over
	void Next(float dx, float dy, float vx, float vy, float& wishX, float& wishY, float& distanceNow, float& speedNow) {
		if (hasPrev) {
			for (int k = 0; k <= MAX_LAG; ++k) {
				float px = prevVx, py = prevVy;
				Step(px, py, wish[MAX_LAG - k][0], wish[MAX_LAG - k][1]);
				error[k] = error[k] * 0.8f + std::hypot(vx - px, vy - py);
			}
			for (int k = 0; k <= MAX_LAG; ++k)
				if (error[k] < error[lag])
					lag = k;
		}
		prevVx = vx;
		prevVy = vy;
		hasPrev = true;

		for (int k = MAX_LAG - lag + 1; k <= MAX_LAG; ++k) {
			Step(vx, vy, wish[k][0], wish[k][1]);
			dx -= vx * interval;
			dy -= vy * interval;
		}
		distanceNow = std::hypot(dx, dy);
		speedNow = std::hypot(vx, vy);

		float tx = 0.f, ty = 0.f;
		if (distanceNow >= arrive)
			ApproachVelocity(dx, dy, brake, gain, maxSpeed, interval, tx, ty);
		WishForVelocity(vx, vy, tx, ty, friction, stopSpeed, accelerate, surfaceFriction, interval, maxSpeed, wishX, wishY);
		for (int k = 0; k < MAX_LAG; ++k) {
			wish[k][0] = wish[k + 1][0];
			wish[k][1] = wish[k + 1][1];
		}
		wish[MAX_LAG][0] = wishX;
		wish[MAX_LAG][1] = wishY;
	}

private:
	float wish[MAX_LAG + 1][2] = {}; // inputs sent, newest last
	float error[MAX_LAG + 1] = {};
	float prevVx = 0.f, prevVy = 0.f;
	bool hasPrev = false;

	void Step(float& vx, float& vy, float wx, float wy) const {
		StepGroundVelocity(vx, vy, wx, wy, friction, stopSpeed, accelerate, surfaceFriction, interval, maxSpeed);
	}
};
