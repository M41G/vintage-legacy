#pragma once
#include <algorithm>
#include <cmath>

namespace Engine {
	// The moment the server will rewind a player to when our shot for a record arrives, following
	// CS:GO's lag compensation: it trusts our tick_count unless that sits more than 200 ms from its
	// own latency estimate (then it uses the estimate). It prunes history at curtime - sv_maxunlag
	// TRUNCATED to whole seconds (an int, as in SDK 2013; checked in the 1.36.2.9 server.dll:
	// subss + cvttss2si), so it keeps 0-1 s more than sv_maxunlag; a record older than that
	// cutoff resolves to the oldest moment it still has.
	//   arrival           server time when the command runs (our predicted tickbase time)
	//   serverOutLatency  the server's latency towards us = our outgoing + incoming latency
	//   lerp              our interpolation as a float: the 2018 server adds m_fLerpTime unrounded
	inline float ServerEvalTime(float arrival, float serverOutLatency, float lerp, float simTime, float maxUnlag) {
		const float correct = std::clamp(serverOutLatency + lerp, 0.f, maxUnlag);
		if (std::abs(correct - (arrival - simTime)) > 0.2f)
			return arrival - correct;
		return std::max(simTime, std::trunc(arrival - maxUnlag));
	}
}
