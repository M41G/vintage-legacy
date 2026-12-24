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

	// How many of our records (newest first) reached the server only after our shot ran there: none of those is the one it
	// used. `newestThere` is their simulation time in the snapshot that acknowledged the shot. The shot's events come up to
	// 300 ms after it, and by then a lag breaker's next packet stood for the one the server had
	inline int RecordsAfterShot(const float* simTimes, int count, float newestThere, float interval) {
		int after = 0;
		while (after < count && simTimes[after] > newestThere + interval * 0.5f)
			++after;
		return after;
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

	// When the server ran a player's packet, by its own clock. Their simulation time may run 0 to 4 ticks ahead of it
	// (sv_clockcorrection_msecs 30, 1.36.2.9 server.dll 0x102e8a80), and the snapshot that brought the record can be late
	// (lost ones), but neither can be earlier than the run: the earlier of the two is the closer
	inline float RanOnServer(float simTime, float seenAt) { return std::min(simTime, seenAt); }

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
	// from the server running their newest packet (RanOnServer) to our shot running there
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

	// a double tap teleport runs a packet's worth of commands while their clock moves a tick or two: 70 units read as 4480
	// u/s, and predicting from that aimed a whole packet off
	inline bool RanMoreThanItShows(float speed, float endVz) { return speed > 1000.f || std::fabs(endVz) > 1500.f; } // (NAN: false)

	// An air strafer's velocity turns a little every tick. Its turn per tick, from their direction in two records: each is
	// its packet's average, about the packet's middle, so they lie half of both packets apart (a 14 then a 4 tick packet
	// read 6.75 for a real 3). Capped, as one odd record shouldn't send the prediction round in circles
	constexpr float MAX_STRAFE_TURN = 15.f;
	inline float StrafeTurnPerTick(float yawNow, float yawBefore, int ticksNow, int ticksBefore) {
		return std::clamp(std::remainder(yawNow - yawBefore, 360.f) / std::max((ticksNow + ticksBefore) * 0.5f, 1.f), -MAX_STRAFE_TURN, MAX_STRAFE_TURN);
	}
	inline void TurnVelocity(float& vx, float& vy, float degrees) {
		const float r = degrees * 0.0174532925f, c = std::cos(r), s = std::sin(r);
		const float x = vx * c - vy * s;
		vy = vx * s + vy * c;
		vx = x;
	}

	// moving into a plane, the game takes away the part of the velocity that goes into it and they slide along. `normal` is
	// (0, 0, 0) when a trace started inside something: no plane, they stop
	inline void SlideAlong(float& vx, float& vy, float& vz, float nx, float ny, float nz) {
		const float length = std::sqrt(nx * nx + ny * ny + nz * nz);
		if (length < 0.1f) {
			vx = vy = 0.f;
			return;
		}
		nx /= length, ny /= length, nz /= length;
		const float into = std::min(vx * nx + vy * ny + vz * nz, 0.f);
		vx -= into * nx, vy -= into * ny, vz -= into * nz;
	}

	// the game's jump: sqrt(2 * sv_gravity 800 * 57 units)
	constexpr float JUMP_IMPULSE = 301.993377f;

	// one tick of free fall as the game moves a player: half the gravity before the move, half after
	inline void FallTick(float& z, float& vz, float gravity, float dt) {
		vz -= gravity * 0.5f * dt;
		z += vz * dt;
		vz -= gravity * 0.5f * dt;
	}
	inline float FallRise(float vz, int ticks, float gravity, float dt) {
		const float time = ticks * dt;
		return vz * time - gravity * time * time * 0.5f;
	}

	// the speed a jump's free fall starts from: a standing one is added to that tick's first half of gravity, a crouched one
	// replaces it (1.36.2.9 server.dll 0x103fb89c, 0x103fb8a2)
	inline float JumpSpeed(bool crouched, float gravity, float dt) {
		return crouched ? JUMP_IMPULSE : JUMP_IMPULSE - gravity * dt * 0.5f;
	}

	constexpr float DUCK_LIFT = 9.f;

	// Vertical speed at the end of a packet that ends in the air and rose `rise` over its `ticks`; `before` is that speed one
	// packet earlier (0 on the ground, NAN not known). In the air all along, free fall ends half the packet's gravity under
	// the average. With a jump inside the packet the average says nothing (tens of units off a packet later):
	// - from the ground, the height alone gives a jump's speed, when it fits one a whole number of ticks old. A slope, a step
	//   or a tired jump doesn't
	// - from the air, they rose more than a fall allows: landed and jumped again (a bunny hop). The tick they landed on that
	//   comes closest, the ground met somewhere inside it
	// `duck`: +1 they ducked inside the packet, -1 stood up, 0 neither. In the air that lifts or drops their origin with no
	// speed behind it (it read as a hop): then the fall from `before` is the answer, whatever the lift. shortcut: with a jump
	// in the same packet the lift is taken as 9, half the hulls' difference; not found in the 1.36.2.9 server.dll
	inline float EndOfPacketVz(float rise, int ticks, bool fromGround, float before, int duck, float gravity, float dt) {
		const float fall = rise / (ticks * dt) - gravity * dt * ticks * 0.5f;
		if (fromGround) {
			float best = 0.03f, vz = fall;
			for (int i = 0; i < (duck ? 4 : 2); ++i) {
				const float up = i < 2 ? rise : rise - DUCK_LIFT * duck; // (ducked on the ground, or in the air after it)
				const float jump = JumpSpeed(i % 2 != 0, gravity, dt), left = jump * jump - 2.f * gravity * up;
				if (up <= 0.f || left <= 0.f)
					continue;
				const float airTicks = (jump - std::sqrt(left)) / (gravity * dt), off = std::fabs(airTicks - std::round(airTicks));
				if (off < best && std::lround(airTicks) <= ticks)
					best = off, vz = std::sqrt(left);
			}
			return vz;
		}
		if (std::isnan(before))
			return fall;
		const float extra = rise - FallRise(before, ticks, gravity, dt);
		if (duck != 0 && extra * duck > -5.f && extra * duck < 20.f)
			return before - gravity * dt * ticks;
		if (extra - DUCK_LIFT * duck < 5.f)
			return fall;
		const float jump = JumpSpeed(false, gravity, dt);
		float best = 5.f, vz = fall;
		for (int landed = 1; landed < ticks; ++landed) {
			if (before - gravity * dt * landed > 140.f)
				continue; // rising faster than this the game finds no ground under them
			const float floor = (FallRise(before, landed - 1, gravity, dt) + FallRise(before, landed, gravity, dt)) * 0.5f;
			const float off = std::fabs(floor + FallRise(jump, ticks - landed, gravity, dt) + DUCK_LIFT * duck - rise);
			if (off < best)
				best = off, vz = jump - gravity * dt * (ticks - landed);
		}
		return vz;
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
