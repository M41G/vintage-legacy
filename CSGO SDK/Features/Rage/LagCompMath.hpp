#pragma once
#include <algorithm>
#include <cmath>

namespace Engine {
	// The moment the server will rewind a player to when our shot for a record arrives, following
	// CS:GO's lag compensation: it trusts our tick_count unless that sits more than 200 ms from its
	// own latency estimate (then it uses the estimate), and it keeps no history older than
	// sv_maxunlag (a record past that resolves to the oldest moment it still has).
	//   arrival           server time when the command runs (our predicted tickbase time)
	//   serverOutLatency  the server's latency towards us = our outgoing + incoming latency
	//   lerp              our interpolation, already rounded to whole ticks as the server does
	inline float ServerEvalTime(float arrival, float serverOutLatency, float lerp, float simTime, float maxUnlag) {
		const float correct = std::clamp(serverOutLatency + lerp, 0.f, maxUnlag);
		if (std::abs(correct - (arrival - simTime)) > 0.2f)
			return arrival - correct;
		return std::max(simTime, arrival - maxUnlag);
	}
}
