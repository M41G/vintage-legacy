#pragma once
#include <algorithm>
#include <cmath>
#include "../Miscellaneous/StrafeMath.hpp"

// How wide a gun shoots over the next ticks, worked out as client.dll does (GetInaccuracy 0x1050f4e0,
// UpdateAccuracyPenalty 0x10513e30). Cones are in radians: inaccuracy + spread.
struct SpreadGun {
	float spread = 0.f, settled = 0.f, move = 0.f, maxSpeed = 250.f; // settled: what the penalty wears off to (stance, + jump in the air)
	float landing = 0.f; // added to the penalty per u/s of fall
	float jumpInitial = 0.f, jumpImpulse = 301.993377f, airScale = 1.f;
	float recovery = 0.1f; // seconds for the penalty to lose 90%
	float airAccelerate = 12.f, gravity = 800.f, interval = 1.f / 64.f;
	float AccurateSpeed() const { return 0.33f * maxSpeed; } // no movement spread under 34%, as RageStop
};

struct SpreadState { float speed = 0.f, verticalSpeed = 0.f, penalty = 0.f; };

inline float SpreadCone(const SpreadGun& gun, const SpreadState& now, bool onGround) {
	const float running = std::clamp((now.speed / gun.maxSpeed - 0.34f) / (0.95f - 0.34f), 0.f, 1.f);
	float cone = now.penalty + gun.move * std::pow(running, 0.25f) + gun.spread;
	if (!onGround) {
		const float initial = gun.jumpInitial * gun.airScale, top = std::sqrt(gun.jumpImpulse);
		cone += std::clamp((std::sqrt(std::fabs(now.verticalSpeed)) - 0.25f * top) / (0.75f * top) * initial, 0.f, 2.f * initial);
	}
	return cone;
}

inline void WearOffPenalty(const SpreadGun& gun, SpreadState& now) {
	now.penalty = now.penalty <= gun.settled ? gun.settled
		: gun.settled + (now.penalty - gun.settled) * std::pow(10.f, -gun.interval / gun.recovery);
}

// one tick in the air, pushing back against the speed until `slowTo`
inline void AirBrakeTick(const SpreadGun& gun, SpreadState& now, float slowTo) {
	const float push = (std::min)(AirAccel(gun.airAccelerate, gun.maxSpeed,
		SpeedWhenJudged(now.verticalSpeed, gun.gravity, gun.interval), gun.interval), AIR_WISH_SPEED + now.speed);
	if (now.speed > slowTo)
		now.speed = (std::max)(now.speed - push, slowTo);
	now.verticalSpeed -= gun.gravity * gun.interval;
	WearOffPenalty(gun, now);
}

// the narrowest cone left in this jump when braking from now on, that holds for two ticks: a shot can be put off by one
// (hide shots chokes first), and with a single good tick that lost the jump's only shot. A gun ready in N ticks can first fire on
// tick N + 1, the command after; `countNow`: the state given is itself a tick that can fire. The descent is followed until
// we fall as fast as we jumped: about where the ground is again
inline float BestAirCone(const SpreadGun& gun, SpreadState now, int readyIn, bool countNow) {
	constexpr int LONGEST_JUMP = 64;
	float best = 1.f, before = countNow && readyIn < 0 ? SpreadCone(gun, now, false) : 1.f;
	for (int tick = 1; tick <= LONGEST_JUMP && now.verticalSpeed > -gun.jumpImpulse; ++tick) {
		AirBrakeTick(gun, now, gun.AccurateSpeed());
		if (tick > readyIn) {
			const float cone = SpreadCone(gun, now, false);
			best = (std::min)(best, (std::max)(before, cone));
			before = cone;
		}
	}
	return best;
}

// Brake in the air this tick? Only when the jump still has a shot worth it, and only once waiting a tick longer would
// widen it, so as much speed as possible is kept. `start`: before this command, `end`: after it with our own keys
inline bool ShouldAirBrake(const SpreadGun& gun, const SpreadState& start, const SpreadState& end, int readyIn, float distance, float neededHitchance) {
	constexpr float TARGET_RADIUS = 8.f; // a chest, about
	constexpr float WIDER = 1.03f;
	const float brakingNow = BestAirCone(gun, start, readyIn, false);
	return brakingNow * distance * neededHitchance <= TARGET_RADIUS * 100.f && BestAirCone(gun, end, readyIn - 1, true) > brakingNow * WIDER;
}

// Our spread over the next ticks: the rest of the jump, the landing, then the brake on the ground, or the next hop
struct SpreadForecast {
	SpreadGun air, ground;
	SpreadState now;
	bool onGround = true, hopping = false, stops = false; // hopping: jump is held, so every landing takes off again
	float height = 0.f; // of our feet above the ground below; later hops are taken as level
	float distance = 0.f, neededHitchance = 0.f; // for the air stop, as ShouldAirBrake
	float friction = 5.2f, stopSpeed = 80.f, accelerate = 5.5f;

	// one tick on; the cone of a shot fired there
	float Next() {
		constexpr float CANT_FIRE = 1.f;
		constexpr int LAND_SETTLE_TICKS = 2; // as IsPointAccurate holds
		if (!onGround) {
			height += SpeedWhenJudged(now.verticalSpeed, -air.gravity, air.interval) * air.interval; // half a tick of gravity, then the move
			SpreadState coasting = now;
			AirBrakeTick(air, coasting, now.speed);
			// the air stop brakes as late as it can: counting on it from now on held rifles for a cone 20 ticks off
			braking = braking || (stops && ShouldAirBrake(air, now, coasting, 0, distance, neededHitchance));
			if (braking)
				AirBrakeTick(air, now, air.AccurateSpeed());
			else
				now = coasting;
			if (height > 0.f || now.verticalSpeed > 0.f)
				return SpreadCone(air, now, false);
			now.penalty -= air.landing * now.verticalSpeed; // client.dll 0x10514370
			now.verticalSpeed = hopping ? air.jumpImpulse : 0.f;
			height = 0.f;
			onGround = !hopping;
			braking = false;
			landed = LAND_SETTLE_TICKS;
			return CANT_FIRE;
		}
		if (stops && !hopping && now.speed > ground.AccurateSpeed()) {
			float sideways = 0.f;
			const float wish = BrakeWishSpeed(now.speed, ground.AccurateSpeed(), friction, stopSpeed, accelerate, 1.f, ground.interval, ground.maxSpeed);
			StepGroundVelocity(now.speed, sideways, -wish, 0.f, friction, stopSpeed, accelerate, 1.f, ground.interval, ground.maxSpeed);
			now.speed = std::fabs(now.speed);
		}
		WearOffPenalty(ground, now);
		return landed-- > 0 ? CANT_FIRE : SpreadCone(ground, now, true);
	}

private:
	bool braking = false;
	int landed = 0;
};

// Automatic hit chance: any chance at all is taken, unless a clearly better one is close. Shots per second count, so
// `wait` ticks more must raise chance / (ticks between shots + wait): a scout (80 ticks) waits for the top of a jump, a
// rifle (6) barely. And they may be gone by then, or have shot first
template <typename Forecast>
bool WorthWaiting(float chance, float cone, float ticksBetweenShots, Forecast coneNext) {
	constexpr int LONGEST_WAIT = 48;
	constexpr float STILL_THERE = 0.98f; // per tick; shortcut: a guess, not measured; lower it to shoot sooner
	float stillThere = 1.f;
	for (int wait = 1; wait <= LONGEST_WAIT; ++wait) {
		stillThere *= STILL_THERE;
		if ((std::min)(chance * cone / coneNext(), 100.f) * stillThere * ticksBetweenShots > chance * (ticksBetweenShots + wait))
			return true;
	}
	return false;
}
