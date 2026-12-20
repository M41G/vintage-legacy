#pragma once
#include <cmath>

namespace Engine {
	// Vintage's Deatomizer always sends a fake 55 degrees off the real head (AntiAim.cpp), so the real is
	// the sent yaw +-55. Standing, that fake is also the LBY it flicks to, which is how we spot it
	constexpr float DEATOMIZER_FAKE_DELTA = 55.f;

	// FamilyHook keeps a held LBY within 35 of its real head (40 with lby twist): the server would update it otherwise
	constexpr float LBY_HELD_RANGE = 40.f;

	// Standing still, the server writes LBY = eye yaw once its feet sit more than 35 from the eyes, every 1.1 s. So an
	// LBY left more than 35 from the eyes well past that timer means the feet are NOT on it: they are within 35 of the
	// eyes. Our animation would turn the feet to the stale LBY (server hitboxes, sv_showlagcompensation: legs ~60 off)
	constexpr float LBY_TIMER = 1.1f, LBY_STALE_MARGIN = 0.2f, LBY_UPDATE_DELTA = 35.f;
	inline bool FeetWithEyes(bool standing, float sinceLbyChange, float eyeYaw, float lby) {
		return standing && sinceLbyChange > LBY_TIMER + LBY_STALE_MARGIN
			&& std::abs(std::remainder(eyeYaw - lby, 360.f)) > LBY_UPDATE_DELTA;
	}

	// Bullet-line elimination: world yaws at which a missed bullet would have gone through their head.
	// A guess within RULED_OUT_RANGE of one of them is skipped.
	constexpr int MAX_RULED_OUT = 24;
	constexpr float RULED_OUT_RANGE = 10.f;
	struct RuledOutYaws {
		float yaw[MAX_RULED_OUT] = { };
		int count = 0;

		bool Contains(float guess) const {
			for (int i = 0; i < count; ++i)
				if (std::abs(std::remainder(guess - yaw[i], 360.f)) < RULED_OUT_RANGE)
					return true;
			return false;
		}
		// full: the oldest goes, so the list can't freeze on what a player did a while ago
		void Add(float y) {
			if (Contains(y))
				return;
			if (count == MAX_RULED_OUT) {
				for (int i = 1; i < count; ++i)
					yaw[i - 1] = yaw[i];
				--count;
			}
			yaw[count++] = std::remainder(y, 360.f);
		}
		void Clear() { count = 0; }
	};

	// Picks guess number `misses` from a rotation, dropping any guess within 35 degrees of an earlier one
	// so no shot repeats an angle, then moving on past any ruled-out guess (all ruled out: ignore the list).
	// `ids` gives each raw guess a fixed slot id (what kind of guess it is); `index` gets the picked guess's id, for
	// learning, and `learnedId` starts the rotation at that guess when it is in this record's list (else at the first).
	// The deduped position was learned once: the list changes length between records (cover found or not, a last move
	// or not), so a learned position pointed at a different guess on the next record. Result in [-180, 180].
	inline float PickYaw(int misses, const float* raw, const int* ids, int rawCount, const RuledOutYaws* ruled = nullptr,
		int* index = nullptr, int learnedId = -1) {
		float picked[16];
		int pickedId[16];
		int count = 0;
		// where the learned guess sits: its own entry, or the earlier one it was within 35 degrees of and merged into
		// (dropped, it was lost and the rotation started at the first guess)
		int base = -1;
		for (int i = 0; i < rawCount && count < 16; ++i) {
			int repeatOf = -1;
			for (int j = 0; j < count && repeatOf < 0; ++j)
				if (std::abs(std::remainder(raw[i] - picked[j], 360.f)) < 35.f)
					repeatOf = j;
			if (repeatOf < 0) {
				repeatOf = count;
				pickedId[count] = ids[i];
				picked[count++] = raw[i];
			}
			if (ids[i] == learnedId && base < 0)
				base = repeatOf;
		}
		// the learned guess merged into another: a hit on that one is still the learned guess, so it is reported as
		// such (reporting the other id made the learned slot drift to whatever sat within 35 degrees of it)
		const bool learnedMerged = base >= 0 && pickedId[base] != learnedId;
		if (base < 0)
			base = 0;
		const int start = (base + (misses < 0 ? 0 : misses)) % count;
		int chosen = start;
		for (int k = 0; ruled && k < count; ++k) {
			const int i = (start + k) % count;
			if (!ruled->Contains(picked[i])) {
				chosen = i;
				break;
			}
		}
		if (index)
			*index = learnedMerged && chosen == base ? learnedId : pickedId[chosen];
		return std::remainder(picked[chosen], 360.f);
	}

	// Standing brute-force yaw for the given miss count. Order: backwards from us (the usual 180 anti-aim
	// facing us), their current LBY (no breaker), the common breaker deltas off it (+120, -120, +180;
	// configs break by 115 to 130),
	// last-move LBY +-35 when known, then facing us. On a known LBY breaker the raw LBY is the broken
	// angle by definition, so it is left out. A fake sent on the LBY (Deatomizer) tries LBY +-55 first.
	// A held LBY (no update well past 1.1 s: FamilyHook maintain / lock / lby twist) keeps the head
	// within about 40 of it, so LBY and LBY +-40 go next. The side with the most cover (freestand) follows
	// backwards when a trace found one, so it stays in the rotation after freestand mode gives up.
	// moveStartSide (MoveStartSide, the side their feet stood on last time they started moving) puts the breaker
	// delta on that side first
	inline float StandBruteYaw(int misses, float awayYaw, float lby, bool hasLastMove, float lastMoveLby, bool lbyBroken = false, bool fakeOnLby = false, bool lbyHeld = false,
		const RuledOutYaws* ruled = nullptr, int* index = nullptr, bool hasCover = false, float coverYaw = 0.f, int moveStartSide = 0,
		int learnedId = -1) {
		float raw[17];
		int ids[17];
		int rawCount = 0;
		const auto add = [&](int id, float yaw) { ids[rawCount] = id; raw[rawCount++] = yaw; };
		if (moveStartSide)
			add(0, lby + 120.f * float(moveStartSide));
		if (fakeOnLby) {
			add(1, lby + DEATOMIZER_FAKE_DELTA);
			add(2, lby - DEATOMIZER_FAKE_DELTA);
		}
		if (lbyHeld) {
			add(3, lby);
			add(4, lby + LBY_HELD_RANGE);
			add(5, lby - LBY_HELD_RANGE);
		}
		add(6, awayYaw + 180.f);
		if (hasCover)
			add(7, coverYaw);
		if (!lbyBroken)
			add(8, lby);
		add(9, lby + 120.f);
		add(10, lby - 120.f);
		add(11, lby + 180.f);
		if (hasLastMove) {
			add(12, lastMoveLby + 35.f);
			add(13, lastMoveLby - 35.f);
		}
		add(14, awayYaw);
		return PickYaw(misses, raw, ids, rawCount, ruled, index, learnedId);
	}

	// Move start (from FamilyHook, with Jake's permission): when a standing player starts moving, the 2018 anim state
	// starts their movement layer (6) at the start cycle of one of 8 directions, picked by the angle between their
	// velocity and their FEET (45-degree sectors; direction d is a move yaw of 180 - 45 d). It writes the update's
	// cycle advance into the layer's playback rate, so cycle - rate is that start cycle. Matching it against the 8
	// start cycles gives the feet's sector, and so which side of their standing LBY the feet were: a breaker's feet sit
	// between the flicked LBY and the real (clamped toward the real), so that is the side they stand their real on.
	inline bool StartCyclesMatch(float a, float b) {
		const float d = std::fabs(a - b);
		return d < 0.001f || std::fabs(1.f - d) < 0.001f; // 0 and 1 are the same point of the loop
	}
	// +1 / -1: the feet were clockwise-positive / negative of the standing LBY. 0: can't tell (no direction matched,
	// more than one did, or the feet sat within a sector's half width of the LBY or its opposite). cycles[d] is the
	// start cycle of direction d (anim tag d + 1)
	inline int MoveStartSide(const float* cycles, float target, float velocityYaw, float standingLby) {
		int found = -1;
		for (int d = 0; d < 8; ++d) {
			if (!StartCyclesMatch(cycles[d], target))
				continue;
			if (found >= 0)
				return 0;
			found = d;
		}
		if (found < 0)
			return 0;
		const float feet = velocityYaw - 180.f + 45.f * float(found);
		const float diff = std::remainder(feet - standingLby, 360.f);
		if (std::fabs(diff) <= 22.5f || std::fabs(diff) >= 157.5f)
			return 0;
		return diff > 0.f ? 1 : -1;
	}

	// Fake-walk yaw: facing away from us first (Vintage and FamilyHook fake-walk with the real backwards from
	// their target, not their walk: logs 0/3 starting from the walk), then the freestand sides, behind the
	// way they walk, Deatomizer's sent +-55, either side of the walk, then forward. towardUsYaw points from
	// them to us.
	inline float FakewalkYaw(int misses, float moveYaw, float sentYaw, float towardUsYaw, const RuledOutYaws* ruled = nullptr, int* index = nullptr,
		int learnedId = -1) {
		const float raw[] = { towardUsYaw + 180.f, towardUsYaw + 90.f, towardUsYaw - 90.f, moveYaw + 180.f,
			sentYaw + DEATOMIZER_FAKE_DELTA, sentYaw - DEATOMIZER_FAKE_DELTA, moveYaw - 90.f, moveYaw + 90.f, moveYaw };
		static const int ids[] = { 0, 1, 2, 3, 4, 5, 6, 7, 8 };
		return PickYaw(misses, raw, ids, 9, ruled, index, learnedId);
	}

	// Air yaw: behind their movement, facing away from us (FamilyHook's default air yaw), either side of
	// the movement, then the LBY frozen at takeoff (0 for 6 in logs).
	// `index` gets the position picked after duplicates are dropped, for learning (not misses % 5: two guesses
	// within 35 of each other merge, and the count is then under 5).
	inline float AirYaw(int misses, float moveYaw, float towardUsYaw, float lby, int* index = nullptr, int learnedId = -1) {
		const float raw[] = { moveYaw + 180.f, towardUsYaw + 180.f, moveYaw - 90.f, moveYaw + 90.f, lby };
		static const int ids[] = { 0, 1, 2, 3, 4 };
		return PickYaw(misses, raw, ids, 5, nullptr, index, learnedId);
	}
}
