#pragma once
#include <algorithm>
#include <cmath>

namespace Engine {
	// Fast throw: how many extra commands to run in one packet so the throw strength reaches the lineup's. The server
	// (1.36.2.9 server.dll, grenade ItemPostFrame) moves m_flThrowStrength toward the held buttons' target by
	// frametime * 1.3 per command once the pin is out, so each extra command run is one step (0.0203 at 64 tick).
	//   charge    ticks double tap has banked
	//   headroom  commands the server still runs in this packet (its limit less the real ones)
	inline int FastThrowTicks(int charge, int headroom, float strength, float target, float step) {
		// a hair under a whole step is still that step: float error must not ask for one more
		const int needed = int(std::ceil(std::fabs(strength - target) / step - 1e-3f));
		return std::max(0, std::min({ charge, headroom, needed }));
	}

	// Fast throw's extras run in the server's past: AdjustPlayerTimeBase sets our tickbase back by the whole packet, so
	// the last of them runs about where the real command would have and the first `ticks` earlier. Each slides only if the
	// pin was out at its time: send them once the pin has been out that many ticks, plus the clock correction's slack
	inline bool FastThrowReady(int ticks, int pinTicks, int correction) {
		return ticks > 0 && pinTicks >= ticks + correction;
	}

	// Any throw strength, not only the three the buttons hold. Left pulls the pin at strength 1, right at 0, and every
	// command after that moves it one step toward what is held (left 1, both 0.5, right 0); the command that lets go
	// moves nothing (server.dll 0x104A4115). So a strength in between is counted out in steps, then kept by going one
	// step up and one down until the release falls on it. Counted, not read: a reading can be a few commands old
	struct StrengthSlide {
		enum Hold { Left, Both, Right };
		float goal = 1.f, step = 1.3f / 64.f;
		bool settles = true;     // one of the three held strengths: it stays there by itself
		bool fromBelow = false;  // pin pulled with right click: starts at 0
		float value = -1.f;      // what the last command sent leaves it at, -1 before the pin is out

		void Aim(float target, float commandStep) {
			step = commandStep;
			const float held = std::round(target * 2.f) * 0.5f;
			settles = std::fabs(target - held) < 0.005f;
			goal = settles ? held : target;
			fromBelow = settles ? held == 0.f : target < 0.5f;
			if (settles)
				return;
			// whole steps from the end it starts at. A recorded strength may only be a whole number from the far end
			const float fromTop = (1.f - target) / step, fromBottom = target / step;
			const bool topFits = std::fabs(fromTop - std::round(fromTop)) < 0.05f, bottomFits = std::fabs(fromBottom - std::round(fromBottom)) < 0.05f;
			if (topFits != bottomFits)
				fromBelow = bottomFits;
			goal = fromBelow ? std::max(std::round(fromBottom), 1.f) * step : 1.f - std::max(std::round(fromTop), 1.f) * step;
		}
		void Read(bool pinOut, float reading) {
			if (!pinOut)
				value = -1.f;
			else if (value < 0.f || std::fabs(value - reading) > step * 4.5f) // further off than an old reading can be
				value = reading;
		}
		Hold Next() const {
			if (settles)
				return goal == 1.f ? Left : goal == 0.f ? Right : Both;
			if (value < 0.f)
				return fromBelow ? Right : Left;
			return value > goal + step * 0.01f ? Right : Left;
		}
		// a command went out holding Next()
		void Sent() {
			if (value < 0.f)
				return;
			const Hold hold = Next();
			const float target = hold == Left ? 1.f : hold == Both ? 0.5f : 0.f;
			value = std::fabs(target - value) <= step ? target : value + std::copysign(step, target - value);
		}
		// is it on the goal after this many more commands?
		bool ReadyAfter(int commands) const {
			if (value < 0.f)
				return false;
			StrengthSlide later = *this;
			for (int i = 0; i < commands; ++i)
				later.Sent();
			return std::fabs(later.value - goal) <= (settles ? 0.01f : step * 0.501f);
		}
	};
}
