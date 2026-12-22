#pragma once

// Which of the local player's poses and animation layers the looks change on our own screen (ShownPose.cpp), apart from
// the game so it can be tested alone. Poses are 0..1 as the entity keeps them
namespace LooksMath {
	enum LegSlide { SLIDE_OFF, SLIDE_FORWARD, SLIDE_BACKWARDS };

	struct Options {
		int legSlide = SLIDE_OFF;
		bool staticSlowWalk = false, staticAir = false, leanAir = false, flatLanding = false;

		bool Any() const { return legSlide != SLIDE_OFF || staticSlowWalk || staticAir || leanAir || flatLanding; }
	};

	struct State {
		bool onGround = true;
		bool inAir = false; // jumping or falling: neither on the ground nor on a ladder or in noclip
		bool slowWalk = false;
		bool justLanded = false; // LandingTimer
		float runWeight = 0.f; // the running layer's weight now: 0 standing, 1 at a run
		float duck = 0.f; // 0 standing, 1 crouched
	};

	constexpr float KEEP = -1.f; // as the game has it

	struct Look {
		float runWeight = KEEP, slideWeight = KEEP, leanWeight = KEEP;
		float slideYaw = KEEP, jumpFall = KEEP, bodyPitch = KEEP;

		bool Changes() const {
			return runWeight != KEEP || slideWeight != KEEP || leanWeight != KEEP || slideYaw != KEEP || jumpFall != KEEP || bodyPitch != KEEP;
		}
	};

	inline Look Choose(const Options& options, const State& state) {
		Look look;
		if (state.inAir) {
			if (options.staticAir)
				look.jumpFall = 1.f;
			if (options.leanAir) {
				look.leanWeight = 1.f;
				// running legs would cover the static ones: with both on, the legs stay static and only the lean is added
				if (!options.staticAir)
					look.runWeight = 1.f;
			}
		}
		if (!state.onGround)
			return look;

		if (state.slowWalk && options.staticSlowWalk)
			look.runWeight = look.slideWeight = 0.f; // before the slide: static legs can't also slide
		else if (options.legSlide != SLIDE_OFF && state.runWeight > 0.f && state.duck < 1.f) {
			// the slide is a standing pose: it fades out with the crouch as the game's own does (client.dll 0x103b6a77)
			look.slideWeight = state.runWeight * (1.f - state.duck);
			// the slide's yaw is -180..180: 180 (1) puts the legs out in front, 0 (0.5) lets them trail behind
			look.slideYaw = options.legSlide == SLIDE_FORWARD ? 1.f : 0.5f;
		}
		if (state.justLanded && options.flatLanding)
			look.bodyPitch = 0.5f; // -90..90: straight ahead
		return look;
	}

	// The first second after touching down, from the second tick on the ground (one tick is a bunny hop). Counted in ticks
	// on the ground, so double tap moving the tickbase back can't stretch it; spawning on the ground is no landing
	struct LandingTimer {
		float spawnTime = -1.f;
		int lastGroundTicks = 0;
		bool landed = false; // left the ground in this life

		bool Step(float spawn, int groundTicks, int ticksPerSecond) {
			if (spawn != spawnTime) {
				spawnTime = spawn;
				landed = false;
				lastGroundTicks = groundTicks;
			}
			if (groundTicks < lastGroundTicks) // started over: also a hop that fell between two sent commands
				landed = true;
			lastGroundTicks = groundTicks;
			return landed && groundTicks >= 2 && groundTicks <= ticksPerSecond;
		}
	};
}
