#pragma once
// Which backtrack hits a player best, learned from our own judged shots: pure logic, self-tested on its own.
// Only shots at a yaw we had to guess count, and only misses that say something about the record (the resolver's, or the
// server using another moment): spread and walls miss at any backtrack.
#include <bitset>
#include <cstdint>

namespace players {
	constexpr int BACKTRACK_RANGES = 4;
	constexpr int BACKTRACK_FROM[BACKTRACK_RANGES] = { 0, 1, 5, 9 }; // ticks behind their newest record: newest, 1-4, 5-8, 9+

	struct BacktrackShots {
		static constexpr int MAX_SHOTS = 24; // the oldest goes, so a changed anti-aim is learned again
		uint32_t results = 0;                // a bit per shot, 1 a hit; the newest is bit 0
		int shots = 0;
		int Hits() const { return int(std::bitset<32>(results).count()); }
	};

	struct Backtrack {
		BacktrackShots range[BACKTRACK_RANGES];
	};

	constexpr int MIN_BACKTRACK_SHOTS = 5; // a range with fewer isn't compared yet

	inline int BacktrackRange(int ticks) {
		int range = 0;
		while (range + 1 < BACKTRACK_RANGES && ticks >= BACKTRACK_FROM[range + 1])
			++range;
		return range;
	}

	inline void AddBacktrackShot(Backtrack& backtrack, int ticks, bool hit) {
		BacktrackShots& range = backtrack.range[BacktrackRange(ticks)];
		range.results = ((range.results << 1) | uint32_t(hit)) & ((1u << BacktrackShots::MAX_SHOTS) - 1);
		if (range.shots < BacktrackShots::MAX_SHOTS)
			++range.shots;
	}

	// the range that hits most often of those with enough shots, the newer on a tie; -1 before two can be compared
	inline int BestBacktrack(const Backtrack& backtrack) {
		int best = -1, compared = 0;
		for (int i = 0; i < BACKTRACK_RANGES; ++i) {
			const BacktrackShots& range = backtrack.range[i];
			if (range.shots < MIN_BACKTRACK_SHOTS)
				continue;
			++compared;
			if (best < 0 || range.Hits() * backtrack.range[best].shots > backtrack.range[best].Hits() * range.shots)
				best = i;
		}
		return compared >= 2 ? best : -1;
	}

	// the fewest judged shots until there is a best one, 0 when there is
	inline int BacktrackShotsNeeded(const Backtrack& backtrack) {
		int first = MIN_BACKTRACK_SHOTS, second = MIN_BACKTRACK_SHOTS; // the two ranges closest to enough
		for (const BacktrackShots& range : backtrack.range) {
			const int left = range.shots < MIN_BACKTRACK_SHOTS ? MIN_BACKTRACK_SHOTS - range.shots : 0;
			if (left < first) {
				second = first;
				first = left;
			}
			else if (left < second)
				second = left;
		}
		return first + second;
	}

	// The range to shoot now, of those they have a record in. One without enough shots goes first: left alone nearly every
	// shot is at the newest record, so there would never be anything to compare it with
	inline int BacktrackToUse(const Backtrack& backtrack, const bool (&has)[BACKTRACK_RANGES]) {
		Backtrack usable;
		int least = -1;
		for (int i = 0; i < BACKTRACK_RANGES; ++i) {
			const BacktrackShots& range = backtrack.range[i];
			if (!has[i])
				continue;
			usable.range[i] = range;
			if (range.shots < MIN_BACKTRACK_SHOTS && (least < 0 || range.shots < backtrack.range[least].shots))
				least = i;
		}
		return least >= 0 ? least : BestBacktrack(usable);
	}
}
