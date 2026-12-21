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
}
