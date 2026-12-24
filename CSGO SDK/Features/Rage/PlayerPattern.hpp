#pragma once
// A player's anti-aim pattern, learned from our own judged shots: pure logic, self-tested on its own.
// A head hit proves where their head was. Anti-aim is built around something (their LBY, us, the yaw they send, the way
// they move), so each proof is kept as its offset from all four, and the one that repeats is the one they use.
// Other hits prove it only when the point the bullet entered leaves one yaw (HitPointMath.hpp); the rest just count in the table.
#include "PlayerBacktrack.hpp"
#include <cmath>

namespace players {
	enum class Stance { Standing, Crouching, Moving, FakeWalking, InAir, Count };
	constexpr int STANCE_COUNT = int(Stance::Count);

	enum class Reference { Lby, AwayFromUs, SentYaw, Movement, Count };
	constexpr int REFERENCE_COUNT = int(Reference::Count);

	// the four yaws a pattern can hang on, for one record
	struct References {
		float yaw[REFERENCE_COUNT] = {};
		bool known[REFERENCE_COUNT] = {}; // movement: not while standing
	};

	// a shot's record: the yaw we resolved to, and the references then
	struct Angles {
		float resolved = 0.f;
		References from;
	};

	struct Sample {
		float offset[REFERENCE_COUNT] = {};
		bool known[REFERENCE_COUNT] = {};
		bool hit = false; // a head hit at these offsets, or a resolver miss at them
	};

	struct StancePattern {
		static constexpr int MAX_SAMPLES = 24; // newest last; the oldest goes, so a changed anti-aim is learned again
		Sample samples[MAX_SAMPLES];
		int sampleCount = 0;
		// the table: hits by hitgroup (1 head, 2 chest, 3 stomach, 4/5 arms, 6/7 legs, the rest 0) and resolver misses
		int hits[8] = {};
		int misses = 0;
	};

	struct Pattern {
		StancePattern stance[STANCE_COUNT];
		Backtrack backtrack;
	};

	// what a stance's samples add up to
	struct Match {
		bool found = false;
		Reference reference = Reference::Lby;
		float offset = 0.f;  // from that reference, [-180, 180]
		int agree = 0;       // head hits at it
		int against = 0;     // resolver misses at it
		int proofs = 0;      // all head hits kept for this stance
	};

	constexpr float MATCH_RANGE = 20.f;  // samples this close are the same angle: about a head's width at the head's radius
	constexpr int MIN_PROOFS = 2;        // one hit can be luck
	constexpr int GIVE_WAY_MISSES = 2;   // this many misses since the angle last hit: they changed it, however often it hit before

	inline bool SameAngle(float a, float b) { return std::fabs(std::remainder(a - b, 360.f)) <= MATCH_RANGE; }

	inline const char* StanceName(Stance stance) { // the names in players.json too
		static const char* const NAMES[STANCE_COUNT] = { "standing", "crouching", "moving", "fake walking", "in air" };
		return NAMES[int(stance)];
	}

	inline void AddSample(StancePattern& pattern, const Sample& sample) {
		if (pattern.sampleCount == StancePattern::MAX_SAMPLES) {
			for (int i = 1; i < StancePattern::MAX_SAMPLES; ++i)
				pattern.samples[i - 1] = pattern.samples[i];
			--pattern.sampleCount;
		}
		pattern.samples[pattern.sampleCount++] = sample;
	}

	// a judged shot: a hit on `hitgroup`, or a resolver miss (-1). `proves`: `angles.resolved` is where their head was (a
	// miss: was not); false: counted for the table only
	inline void AddShot(StancePattern& pattern, const Angles& angles, int hitgroup, bool proves) {
		const bool miss = hitgroup < 0;
		if (miss)
			++pattern.misses;
		else
			++pattern.hits[hitgroup < 8 ? hitgroup : 0];
		if (!proves)
			return;
		Sample sample;
		sample.hit = !miss;
		for (int i = 0; i < REFERENCE_COUNT; ++i) {
			sample.known[i] = angles.from.known[i];
			if (sample.known[i])
				sample.offset[i] = std::remainder(angles.resolved - angles.from.yaw[i], 360.f);
		}
		AddSample(pattern, sample);
	}

	// one candidate angle (a sample's offset from a reference), judged on the hits in `usable` and every miss
	struct Habit {
		Match match;
		bool agrees[StancePattern::MAX_SAMPLES] = {};
		int newest = -1; // its last hit
	};
	inline Habit JudgeHabit(const StancePattern& pattern, int candidate, int reference, const bool* usable) {
		Habit habit;
		Match& match = habit.match;
		const float centre = pattern.samples[candidate].offset[reference];
		int missedSince = 0; // misses newer than its last hit
		float turned = 0.f;  // the agreeing hits' distances from the candidate: their mean is safe across +-180
		for (int i = 0; i < pattern.sampleCount; ++i) {
			const Sample& sample = pattern.samples[i];
			const float apart = std::remainder(sample.offset[reference] - centre, 360.f);
			if (!sample.known[reference] || std::fabs(apart) > MATCH_RANGE || (sample.hit && !usable[i]))
				continue;
			if (sample.hit) {
				++match.agree;
				turned += apart;
				habit.agrees[i] = true;
				habit.newest = i;
				missedSince = 0;
			}
			else {
				++match.against;
				++missedSince;
			}
		}
		match.found = match.agree >= MIN_PROOFS && match.agree > match.against && missedSince < GIVE_WAY_MISSES;
		match.reference = Reference(reference);
		match.offset = match.agree ? std::remainder(centre + turned / match.agree, 360.f) : centre;
		return habit;
	}

	// The angle that repeats: every head hit's offset from every reference is tried, and the one most hits agree on takes
	// those hits; the rest are tried again for a second habit (jitter, or a new anti-aim). Each hit backs one habit only:
	// when an old one is dropped, chance pairs among its own hits must not pass for the next one.
	// Of the habits that still hold, the one with the most hits over misses wins, the newer on a tie
	inline Match FindMatch(const StancePattern& pattern) {
		Habit best;
		bool usable[StancePattern::MAX_SAMPLES] = {};
		int proofs = 0;
		for (int i = 0; i < pattern.sampleCount; ++i)
			proofs += usable[i] = pattern.samples[i].hit;

		const auto offer = [&](const Habit& habit) {
			const int lead = habit.match.agree - habit.match.against, bestLead = best.match.agree - best.match.against;
			if (habit.match.found && (!best.match.found || lead > bestLead || (lead == bestLead && habit.newest > best.newest)))
				best = habit;
		};
		for (;;) {
			Habit strongest;
			for (int i = pattern.sampleCount - 1; i >= 0; --i)
				for (int r = 0; r < REFERENCE_COUNT; ++r) {
					if (!usable[i] || !pattern.samples[i].known[r])
						continue;
					const Habit habit = JudgeHabit(pattern, i, r, usable);
					if (habit.match.agree > strongest.match.agree
						|| (habit.match.agree == strongest.match.agree && habit.match.against < strongest.match.against))
						strongest = habit;
				}
			if (strongest.match.agree < MIN_PROOFS)
				break;
			offer(strongest);
			// given up, but the same hits may be one angle from another reference too (backwards is also LBY +180 while
			// their LBY faces us): that one counts when it explains most of them, more than chance pairs could
			if (!strongest.match.found)
				for (int i = 0; i < pattern.sampleCount; ++i)
					for (int r = 0; r < REFERENCE_COUNT; ++r)
						if (strongest.agrees[i] && pattern.samples[i].known[r]) {
							const Habit same = JudgeHabit(pattern, i, r, strongest.agrees);
							if (same.match.agree * 3 >= strongest.match.agree * 2)
								offer(same);
						}
			for (int i = 0; i < pattern.sampleCount; ++i)
				usable[i] &= !strongest.agrees[i];
		}
		best.match.proofs = proofs;
		return best.match;
	}

	// how many more head hits a stance needs before it has an angle, at best: 0 when it has one, 1 when a hit at an angle
	// that hit before would do, else MIN_PROOFS at a new one
	inline int HitsNeeded(const StancePattern& pattern) {
		if (FindMatch(pattern).found)
			return 0;
		bool hits[StancePattern::MAX_SAMPLES] = {};
		for (int i = 0; i < pattern.sampleCount; ++i)
			hits[i] = pattern.samples[i].hit;
		for (int i = 0; i < pattern.sampleCount; ++i)
			for (int r = 0; r < REFERENCE_COUNT; ++r) {
				if (!hits[i] || !pattern.samples[i].known[r])
					continue;
				const Match match = JudgeHabit(pattern, i, r, hits).match;
				if (match.agree + 1 >= MIN_PROOFS && match.agree + 1 > match.against)
					return 1;
			}
		return MIN_PROOFS;
	}

	// the yaw a match says for these references; false when nothing is proven or its reference isn't known now
	inline bool MatchYaw(const Match& match, const References& now, float& yaw) {
		if (!match.found || !now.known[int(match.reference)])
			return false;
		yaw = std::remainder(now.yaw[int(match.reference)] + match.offset, 360.f);
		return true;
	}
}
