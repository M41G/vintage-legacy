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
	// Which of our records the server rewinds a player to for a shot it evaluates at `evalTime` (public SDK,
	// CLagCompensationManager::BacktrackPlayer). Records newest first; brokeFromOlder[i] = record i is more than 64
	// units from record i + 1. Walking older, a 64-unit jump means lag compensation is broken and the server doesn't
	// rewind at all (the newest). Otherwise the first record at or before evalTime; between it and the newer one the
	// server blends, and the nearer of the two stands in. None old enough: the oldest
	inline int ServerRecordIndex(const float* simTimes, const bool* brokeFromOlder, int count, float evalTime) {
		for (int i = 0; i < count; ++i) {
			if (i > 0 && brokeFromOlder[i - 1])
				return 0;
			if (simTimes[i] <= evalTime) {
				if (i == 0 || simTimes[i - 1] == simTimes[i])
					return i;
				const float frac = (evalTime - simTimes[i]) / (simTimes[i - 1] - simTimes[i]);
				return frac > 0.5f ? i - 1 : i;
			}
		}
		return count - 1;
	}

	inline float ServerEvalTime(float arrival, float serverOutLatency, float lerp, float simTime, float maxUnlag) {
		const float correct = std::clamp(serverOutLatency + lerp, 0.f, maxUnlag);
		if (std::abs(correct - (arrival - simTime)) > 0.2f)
			return arrival - correct;
		return std::max(simTime, std::trunc(arrival - maxUnlag));
	}
	// The interpolation time the server uses for us (public SDK, CBasePlayer::ClientSettingsChanged): our
	// cl_updaterate and cl_interp_ratio held to the server's limits first. Unclamped, a config outside those limits
	// (cl_updaterate 128 on a 64-rate server) gave half the server's lerp and every backtracked shot aimed a tick
	// off. A ratio limit of -1 means "no limit"; a ratio of 0 counts as 1.
	inline float LerpTime(float interp, float ratio, float updateRate, float minRatio, float maxRatio, float minRate, float maxRate) {
		if (minRate > 0.f && maxRate >= minRate)
			updateRate = std::clamp(updateRate, minRate, maxRate);
		if (ratio == 0.f)
			ratio = 1.f;
		if (minRatio != -1.f && maxRatio >= minRatio)
			ratio = std::clamp(ratio, minRatio, maxRatio);
		return updateRate > 0.f ? std::max(interp, ratio / updateRate) : interp;
	}

	// A lag-compensation breaker isn't rewound: the server checks our shot against where their newest packet put them
	// when the shot runs there, and every packet they send before then moves them on. elapsed is that server time,
	// from the snapshot that brought their newest record to our shot running (the snapshot's age plus our round trip);
	// cycleTicks is the commands a packet of theirs carries (choke + 1)
	inline int PacketsBeforeShot(float elapsed, int cycleTicks, float interval) {
		const long ticks = std::lround(elapsed / interval);
		return ticks <= 0 ? 0 : int(ticks / std::max(cycleTicks, 1));
	}

	// The same, or -1 when our shot reaches the server within `margin` of one of their packets: which comes first is a
	// coin flip there (their choke varies a tick or two, our ping jitters), and a shot on the wrong side of it aimed a
	// whole packet off (logs: "aimed at their newest packet; the server had them 81 units from there"). elapsed runs
	// from the server running their newest packet (its simulation time) to our shot running there
	inline int PacketsBeforeShotSafe(float elapsed, int cycleTicks, float interval, float margin) {
		const float cycle = std::max(cycleTicks, 1) * interval;
		// a quarter of the cycle at most: under 5 ticks no point is two ticks clear of both packets (audit)
		margin = std::min(margin, cycle * 0.25f);
		if (elapsed < 0.f)
			return 0;
		const int packets = int(elapsed / cycle);
		const float sinceLast = elapsed - packets * cycle, untilNext = cycle - sinceLast;
		if (untilNext < margin || (packets > 0 && sinceLast < margin))
			return -1;
		return packets;
	}

	// An air strafer's velocity turns a little every tick. Its turn per tick, from the direction they were going at two
	// records `ticks` apart; capped, as one odd record shouldn't send the prediction round in circles
	constexpr float MAX_STRAFE_TURN = 15.f;
	inline float StrafeTurnPerTick(float yawNow, float yawBefore, int ticks) {
		return std::clamp(std::remainder(yawNow - yawBefore, 360.f) / std::max(ticks, 1), -MAX_STRAFE_TURN, MAX_STRAFE_TURN);
	}
	inline void TurnVelocity(float& vx, float& vy, float degrees) {
		const float r = degrees * 0.0174532925f, c = std::cos(r), s = std::sin(r);
		const float x = vx * c - vy * s;
		vy = vx * s + vy * c;
		vx = x;
	}

	// the game's jump: sqrt(2 * sv_gravity 800 * 57 units)
	constexpr float JUMP_IMPULSE = 301.993377f;

	// A record's vertical speed in the air is their average over the whole choke (origin moved / choke time) less one
	// tick of gravity (AnimationSystem). Falling, the speed at the end of the choke is lower still: half the choke's
	// gravity under the average. Predicting from the average put a 14-tick hopper ~16 units too high
	inline float EndOfChokeVz(float recordVz, int chokeTicks, float gravity, float dt) {
		return recordVz - gravity * dt * std::max(chokeTicks * 0.5f - 1.f, 0.f);
	}

	// one tick of free fall as the game moves a player: half the gravity before the move, half after
	inline void FallTick(float& z, float& vz, float gravity, float dt) {
		vz -= gravity * 0.5f * dt;
		z += vz * dt;
		vz -= gravity * 0.5f * dt;
	}

	// Breaking lag compensation: the server stops rewinding a player whose packet moved them more than 64 units (3D,
	// 1.36.2.9 server.dll) from the last one. How many commands a packet of ours must carry for that, from where we are
	// now (`x..`, moving at `v..`, falling under gravity in the air) and where the server last had us (`sent..`); 0 when
	// `maxCommands` don't get there. A jump's rise and fall count: on the ground at 250 u/s, 15 commands make 58 units
	// and never break, while a jump's first 15 make about 75
	inline int BreakLagCompCommands(float x, float y, float z, float vx, float vy, float vz, float sentX, float sentY, float sentZ,
		bool inAir, float gravity, float dt, int maxCommands, float margin = 1.05f) {
		const float need = 64.f * 64.f * margin * margin;
		for (int commands = 1; commands <= maxCommands; ++commands) {
			x += vx * dt;
			y += vy * dt;
			if (inAir)
				FallTick(z, vz, gravity, dt);
			else
				z += vz * dt;
			const float dx = x - sentX, dy = y - sentY, dz = z - sentZ;
			if (dx * dx + dy * dy + dz * dz > need)
				return commands;
		}
		return 0;
	}

	// a flat offset split along a direction and to the right of it; as x and y when there is no direction
	struct FlatSplit { float along, right; };
	inline FlatSplit SplitFlat(float x, float y, float directionX, float directionY) {
		const float length = std::hypot(directionX, directionY);
		if (length < 0.001f)
			return { x, y };
		return { (x * directionX + y * directionY) / length, (x * directionY - y * directionX) / length };
	}
}
