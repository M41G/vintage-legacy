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
	// `index` gets the deduped position picked, for learning. Result in [-180, 180].
	inline float PickYaw(int misses, const float* raw, int rawCount, const RuledOutYaws* ruled = nullptr, int* index = nullptr) {
		float picked[16];
		int count = 0;
		for (int i = 0; i < rawCount; ++i) {
			bool repeat = false;
			for (int j = 0; j < count; ++j)
				repeat |= std::abs(std::remainder(raw[i] - picked[j], 360.f)) < 35.f;
			if (!repeat)
				picked[count++] = raw[i];
		}
		const int start = (misses < 0 ? 0 : misses) % count;
		int chosen = start;
		for (int k = 0; ruled && k < count; ++k) {
			const int i = (start + k) % count;
			if (!ruled->Contains(picked[i])) {
				chosen = i;
				break;
			}
		}
		if (index)
			*index = chosen;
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
	inline float StandBruteYaw(int misses, float awayYaw, float lby, bool hasLastMove, float lastMoveLby, bool lbyBroken = false, bool fakeOnLby = false, bool lbyHeld = false,
		const RuledOutYaws* ruled = nullptr, int* index = nullptr, bool hasCover = false, float coverYaw = 0.f) {
		float raw[16];
		int rawCount = 0;
		if (fakeOnLby) {
			raw[rawCount++] = lby + DEATOMIZER_FAKE_DELTA;
			raw[rawCount++] = lby - DEATOMIZER_FAKE_DELTA;
		}
		if (lbyHeld) {
			raw[rawCount++] = lby;
			raw[rawCount++] = lby + LBY_HELD_RANGE;
			raw[rawCount++] = lby - LBY_HELD_RANGE;
		}
		raw[rawCount++] = awayYaw + 180.f;
		if (hasCover)
			raw[rawCount++] = coverYaw;
		if (!lbyBroken)
			raw[rawCount++] = lby;
		raw[rawCount++] = lby + 120.f;
		raw[rawCount++] = lby - 120.f;
		raw[rawCount++] = lby + 180.f;
		if (hasLastMove) {
			raw[rawCount++] = lastMoveLby + 35.f;
			raw[rawCount++] = lastMoveLby - 35.f;
		}
		raw[rawCount++] = awayYaw;
		return PickYaw(misses, raw, rawCount, ruled, index);
	}

	// Fake-walk yaw: facing away from us first (Vintage and FamilyHook fake-walk with the real backwards from
	// their target, not their walk: logs 0/3 starting from the walk), then the freestand sides, behind the
	// way they walk, Deatomizer's sent +-55, either side of the walk, then forward. towardUsYaw points from
	// them to us.
	inline float FakewalkYaw(int misses, float moveYaw, float sentYaw, float towardUsYaw, const RuledOutYaws* ruled = nullptr, int* index = nullptr) {
		const float raw[] = { towardUsYaw + 180.f, towardUsYaw + 90.f, towardUsYaw - 90.f, moveYaw + 180.f,
			sentYaw + DEATOMIZER_FAKE_DELTA, sentYaw - DEATOMIZER_FAKE_DELTA, moveYaw - 90.f, moveYaw + 90.f, moveYaw };
		return PickYaw(misses, raw, 9, ruled, index);
	}

	// Air yaw: behind their movement, facing away from us (FamilyHook's default air yaw), either side of
	// the movement, then the LBY frozen at takeoff (0 for 6 in logs).
	// `index` gets the position picked after duplicates are dropped, for learning (not misses % 5: two guesses
	// within 35 of each other merge, and the count is then under 5).
	inline float AirYaw(int misses, float moveYaw, float towardUsYaw, float lby, int* index = nullptr) {
		const float raw[] = { moveYaw + 180.f, towardUsYaw + 180.f, moveYaw - 90.f, moveYaw + 90.f, lby };
		return PickYaw(misses, raw, 5, nullptr, index);
	}
}
