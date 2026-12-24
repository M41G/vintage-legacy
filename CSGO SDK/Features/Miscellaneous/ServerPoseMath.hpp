#pragma once

// What the server decides about our legs without telling us in time (server.dll 1.36.2.9), and the check of our own run
// of them against what it networks. Pure, so the asserts below run at compile time
namespace ServerPoseMath {
	// Whether the legs swap the run cycle for the strafe-change pose (0x104350a3 to 0x10435344): a direction key held against
	// the way we move. `share` of walk top speed; the movement's direction along our feet's right and forward
	constexpr bool Strafes(float share, float alongRight, float alongForward, bool right, bool left, bool forward, bool back) {
		const bool sideways = (right && !left && alongRight < -.63f) || (left && !right && alongRight > .63f);
		const bool lengthways = (forward && !back && alongForward < -.55f) || (back && !forward && alongForward > .55f);
		return (share >= .73f && sideways) || (share >= .65f && lengthways);
	}
	static_assert(Strafes(.8f, 1.f, 0.f, false, true, false, false));   // running right with the left key held
	static_assert(!Strafes(.7f, 1.f, 0.f, false, true, false, false));  // the same, too slow for sideways
	static_assert(Strafes(.7f, 0.f, 1.f, false, false, false, true));   // forward with back held needs less speed
	static_assert(!Strafes(1.f, 1.f, 0.f, true, false, false, false));  // the key we really move with
	static_assert(!Strafes(1.f, .6f, .8f, true, true, true, true));     // both of a pair cancel out
	static_assert(!Strafes(1.f, 1.f, 0.f, false, false, false, false)); // no keys sent: never

	// the landing it plays, by seconds in the air. The "moving" ones pose the same but keep their full weight longer (they
	// fade out from 80% and 70% on, the others from 50%); a heavy landing has none
	constexpr const char* LandName(float airTime, bool crouched, bool moving) {
		if (airTime > 1.f)
			return crouched ? "land_heavy_crouch" : "land_heavy";
		return crouched ? (moving ? "land_light_crouch_moving" : "land_light_crouch") : moving ? "land_light_moving" : "land_light";
	}

	// our legs after one packet: what moves the head while we land
	struct Legs {
		float landRate = 0.f, landCycle = 0.f, landWeight = 0.f; // the rate tells the landing animations apart
		float runWeight = 0.f, strafeWeight = 0.f;
		// for the log, why the server's differ: share of walk top speed, crouch, the direction keys it was sent, the last landing
		float share = 0.f, duck = 0.f;
		int keys = 0, landCommand = 0;
		float airTime = 0.f;
	};
	constexpr float LANDING_WEIGHT = .1f; // from here on a landing shows

	constexpr bool Agree(const Legs& ours, const Legs& server) {
		const auto within = [](float a, float b, float off) { return a - b <= off && b - a <= off; };
		// fading in, it climbs by up to half a tick: the rate and cycle below decide
		const bool bothFadingIn = ours.landCycle < .07f && server.landCycle < .07f;
		if ((!bothFadingIn && !within(ours.landWeight, server.landWeight, .15f)) || !within(ours.runWeight, server.runWeight, .2f)
			|| !within(ours.strafeWeight, server.strafeWeight, .2f))
			return false;
		return server.landWeight < LANDING_WEIGHT
			|| (within(ours.landRate, server.landRate, server.landRate * .02f) && within(ours.landCycle, server.landCycle, .1f));
	}
	// a light landing ten ticks in: rates are cycles a second
	constexpr Legs LIGHT_LANDING { 1.304f, .20f, 1.f, .5f, 0.f };
	static_assert(Agree(LIGHT_LANDING, { 1.303f, .22f, .98f, .6f, .1f }));  // a tick apart, as networked
	static_assert(Agree({ .638f, .03f, .84f, 0.f, .35f }, { .638f, .02f, .50f, 0.f, .16f })); // the same while it fades in (cmd 3165)
	static_assert(!Agree(LIGHT_LANDING, { 1.111f, .20f, 1.f, .5f, 0.f }));  // it plays the crouched one
	static_assert(!Agree(LIGHT_LANDING, { 1.304f, .45f, 1.f, .5f, 0.f }));  // it landed 12 ticks before us
	static_assert(!Agree(LIGHT_LANDING, { 1.304f, .20f, 1.f, .5f, 1.f }));  // it has us strafing
	static_assert(!Agree(LIGHT_LANDING, { 0.f, 0.f, 0.f, .5f, 0.f }));      // it isn't landing us
	static_assert(Agree({ 1.304f, .97f, .05f, 0.f, 0.f }, { .638f, 0.f, 0.f, 0.f, 0.f })); // over: the old rate says nothing
}
