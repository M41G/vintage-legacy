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

	// An enemy's shot in a packet of `choke` commands, `after` of them later than the shot (-1: no shot in it). The server runs
	// the packet in one tick and sends the shot's angles for the rest of it (sv_maxusrcmdprocessticks_holdaim, 1 by default),
	// but takes the body's yaw from the first command and the head's pitch from the last one's own (server.dll 0x104330c0,
	// 0x102f7890). So the angles we get are the real yaw only when the shot came first, the real pitch only when it came last
	constexpr bool ShotPosedYaw(int after, int choke) { return after == (choke > 1 ? choke : 1) - 1; }
	constexpr bool ShotPosedPitch(int after) { return after == 0; }
	static_assert(ShotPosedYaw(0, 1) && ShotPosedPitch(0) && ShotPosedYaw(1, 2) && !ShotPosedPitch(1) && !ShotPosedYaw(0, 2)
		&& !ShotPosedYaw(-1, 1) && !ShotPosedPitch(-1));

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

	// A guess missed: on to the next one, once. Two shots can be out on the same guess before the first answer comes back,
	// and counting both skipped a guess that was never shot. `missesWhenShot`: the count that guess was picked with
	inline void CountGuessMiss(int& misses, int missesWhenShot) {
		if (misses == missesWhenShot)
			++misses;
	}

	// Picks guess number `misses` from a rotation, dropping any guess within `merge` degrees of an earlier one
	// so no shot repeats an angle, then moving on past any ruled-out guess (all ruled out: ignore the list).
	// `ids` gives each raw guess a fixed slot id (what kind of guess it is); `index` gets the picked guess's id, for
	// learning, and `learnedId` starts the rotation at that guess when it is in this record's list (else at the first).
	// The deduped position was learned once: the list changes length between records (cover found or not, a last move
	// or not), so a learned position pointed at a different guess on the next record. Result in [-180, 180].
	inline float PickYaw(int misses, const float* raw, const int* ids, int rawCount, const RuledOutYaws* ruled = nullptr,
		int* index = nullptr, int learnedId = -1, float merge = 35.f) {
		float picked[16];
		int pickedId[16];
		int count = 0;
		// where the learned guess sits: its own entry, or the earlier one it was within `merge` degrees of and merged into
		// (dropped, it was lost and the rotation started at the first guess)
		int base = -1;
		for (int i = 0; i < rawCount && count < 16; ++i) {
			int repeatOf = -1;
			for (int j = 0; j < count && repeatOf < 0; ++j)
				if (std::abs(std::remainder(raw[i] - picked[j], 360.f)) < merge)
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
		// such (reporting the other id made the learned slot drift to whatever sat within `merge` degrees of it)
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

	// two balance adjusts with the yaw they send unchanged between them: an LBY breaker's flicks. A player with no fake
	// only plays one after turning, so their sent yaw moved
	inline bool SentYawHeld(float lastAdjustYaw, float sentYaw) {
		return std::fabs(lastAdjustYaw) <= 360.f && std::fabs(std::remainder(sentYaw - lastAdjustYaw, 360.f)) < 20.f;
	}

	// Standing brute-force yaw for the given miss count. Order: backwards from us (the usual 180 anti-aim
	// facing us), their current LBY (no breaker), the common breaker deltas off it (+120, -120, +180;
	// configs break by 115 to 130),
	// last-move LBY +-35 when known, then facing us. On a known LBY breaker the raw LBY is the broken
	// angle by definition, so it is left out, and the LBY they last ran with (their real then) follows backwards. A fake sent on the LBY (Deatomizer) tries LBY +-55 first.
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
		if (lbyBroken && hasLastMove)
			add(15, lastMoveLby);
		if (hasCover)
			add(7, coverYaw);
		if (!lbyBroken)
			add(8, lby);
		add(9, lby + 120.f);
		add(10, lby - 120.f);
		add(11, lby + 180.f);
		if (hasLastMove) {
			// (36: at 35 rounding decided whether they merged into the last-move LBY itself)
			add(12, lastMoveLby + 36.f);
			add(13, lastMoveLby - 36.f);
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

	// Air yaw: their LBY, facing away from us, behind their movement, then 50 degrees either side of away: three heads
	// that far apart cover nearly every sideways head position. The LBY first: it is a yaw they really had this jump
	// (simulated over full jumps: more head hits than away first on average, fewer against a decoy at takeoff)
	// hasLby: the LBY is a yaw they had in the air (AirLby). Without that it is the ground's, and no guess here.
	// hasMove: their sideways speed gives a real direction; without one (a jump on the spot) that guess is left out.
	// The slot ids are by kind of guess, for learning, and 0 is the first: nothing learned yet reads as 0
	constexpr int AIR_LBY_GUESS = 0, AIR_MOVE_GUESS = 1, AIR_AWAY_GUESS = 4;
	inline float AirYaw(int misses, float towardUsYaw, bool hasMove, float moveYaw, bool hasLby, float lby, int* index = nullptr, int learnedId = -1) {
		constexpr float SIDE_STEP = 50.f;
		// about a head's width: at 35 an LBY 30 degrees off away stood in for it, and away itself was never shot
		constexpr float AIR_MERGE = 20.f;
		const float away = towardUsYaw + 180.f;
		float raw[5];
		int ids[5];
		int count = 0;
		const auto add = [&](int id, float yaw) { ids[count] = id; raw[count++] = yaw; };
		if (hasLby)
			add(AIR_LBY_GUESS, lby);
		add(AIR_AWAY_GUESS, away);
		if (hasMove)
			add(AIR_MOVE_GUESS, moveYaw + 180.f);
		add(2, away - SIDE_STEP);
		add(3, away + SIDE_STEP);
		return PickYaw(misses, raw, ids, count, nullptr, index, learnedId, AIR_MERGE);
	}

	// The air guess for the next shot: the learned one, or after a miss (missedId, else -1) the one behind the guess that
	// missed. Not a count of misses: the LBY and the movement come into the list and leave it from record to record, so the
	// same count named another guess and an angle that had just missed was shot again
	inline float NextAirYaw(int missedId, int learnedId, float towardUsYaw, bool hasMove, float moveYaw, bool hasLby, float lby, int* index = nullptr) {
		if (missedId < 0)
			return AirYaw(0, towardUsYaw, hasMove, moveYaw, hasLby, lby, index, learnedId);
		// not in this list: on to what comes after its place
		if (missedId == AIR_LBY_GUESS && !hasLby)
			return AirYaw(0, towardUsYaw, hasMove, moveYaw, false, lby, index);
		if (missedId == AIR_MOVE_GUESS && !hasMove)
			missedId = AIR_AWAY_GUESS;
		return AirYaw(1, towardUsYaw, hasMove, moveYaw, hasLby, lby, index, missedId);
	}

	// A gap between two records longer than the most commands one packet can carry: they were dormant or packets were
	// lost, and an LBY change across it may belong to a pose we never saw
	constexpr int MAX_PACKET_TICKS = 16;
	inline bool MissedPackets(float gap, float interval) { return gap > (float(MAX_PACKET_TICKS) + 0.5f) * interval; }

	// The server only writes an LBY as the yaw of the pose it is making. Its ground test is the PREVIOUS update's flag
	// (server.dll 0x10437EF2, refreshed later at 0x10435532), so a jump's first pose in the air writes one too: a changed
	// LBY on a record that ends in the air is the yaw of that record's pose
	// `runner`: moving, with the pose before it on the ground (LbyWrite). Theirs was written also when it didn't change: a
	// real held still
	inline bool TakeoffLby(bool seen, bool onGround, int ticks, float lby, float previousLby, bool runner = false) {
		return seen && !onGround && ticks > 1 && (lby != previousLby || runner);
	}

	// Whether the server wrote a mover's LBY on this record's pose, by the same test: the pose BEFORE it was on the ground.
	// So a landing's first one or two records still carry the takeoff's LBY. A record's flag is its packet's last command's
	// and the pose its first one's: with a choke, only a record that starts and ends on the ground surely posed there
	// (a drop with one record in the air is no landing: its LBY is at most a packet old)
	struct LbyWrite {
		bool posedOnGround = true;  // the last record's pose
		bool endedOnGround = true;  // the last record
		bool written = true;        // a mover's LBY on this record is its pose's yaw
		int airRecords = 0;         // of the last jump

		void Update(bool seen, bool onGround, int ticks, bool lbyChanged) {
			if (!onGround)
				airRecords = !seen ? 2 : endedOnGround ? 1 : airRecords + 1;
			written = !seen || posedOnGround || lbyChanged || (onGround && airRecords < 2);
			posedOnGround = onGround && (!seen || ticks <= 1 || endedOnGround);
			endedOnGround = onGround;
		}
	};

	// That LBY is one pose's: a record moved `ticks` ahead is their next packet's pose once it is nearer to that one (the
	// server blends the two: LagCompMath.hpp, ServerRecordIndex)
	inline bool NextPoseByThen(int ticks, int cycleTicks) { return 2 * ticks > cycleTicks; }

	// Whether a jumper's LBY is a yaw they had in the air. Decided once per jump, at their second record there: moving at
	// takeoff, it is the yaw of their first pose in the air. A jump on the spot writes none, also when they strafe later:
	// that LBY is still the ground's
	struct AirLby {
		int records = 0; // in the air, this jump
		bool frozen = false;

		void Update(bool seen, bool onGround, bool lbyChanged, float speed, float previousSpeed) {
			constexpr float MOVED_SPEED = 5.f;
			if (onGround)
				records = 0;
			else if (seen)
				++records;
			else
				records = 2; // the takeoff may be what we missed: not known until a new LBY, or until they land
			if (records < 2 || !seen)
				frozen = false;
			else if (lbyChanged)
				frozen = true; // written now (a hop inside one packet)
			else if (records == 2)
				frozen = speed >= MOVED_SPEED && previousSpeed >= MOVED_SPEED;
		}
	};

	// when an LBY change came, against the server's own timer for a standing player
	enum class LbyTiming { NoChange, Unknown, OnTime, Early };
	inline const char* LbyTimingName(LbyTiming timing) {
		static const char* const NAMES[] = { "no change", "unknown", "on time", "early" };
		return NAMES[int(timing)];
	}

	// The server's LBY timer for one player, followed from the changes we see. It only ever writes LBY = eye yaw, on a
	// packet's first command: 0.22 s after a moving update, 1.1 s after a standing one, or at once when they move. A
	// breaker flicks when it runs out, so a change well before that is no flick: they nudged, or the flick changed nothing
	// and the packet after it, their real, was written instead. Either way that LBY is their real
	struct LbyTimer {
		static constexpr float AFTER_MOVING = 0.22f;
		static constexpr float EARLY_MARGIN = 0.035f; // two ticks of rounding: closer to the timer than this is on time

		float due = 0.f;        // the next update; an estimate for the ESP bar while !known
		bool known = false;     // due is when the server's timer really runs out: only then can a change be early
		bool real = false;      // their LBY is their real yaw: their last change was early
		int earlyChanges = 0;   // in this stop. Only the first is trusted: a breaker that nudges makes every flick look early
		bool missed = false;    // an early LBY (missedLby) was shot at and wasn't their real. Kept until they run
		float missedLby = 0.f;

		// the server still moved them on this packet's first command: it wrote their LBY and restarted its short timer
		void Moved(float now) {
			due = now + AFTER_MOVING;
			known = true;
		}

		void MissedEarly(float lby) {
			real = false;
			missed = true;
			missedLby = lby;
		}
		bool HasMissed(float yaw) const { return missed && std::fabs(std::remainder(yaw - missedLby, 360.f)) < LBY_UPDATE_DELTA; }

		// The last-move guess: an LBY written since the run is newer than the run's, unless it just missed as an early one.
		// false: the run's is that same yaw, so there is no last-move guess left
		bool LastMoveYaw(float runLby, float lby, bool updatedSinceRun, float& yaw) const {
			yaw = updatedSinceRun && !HasMissed(lby) ? lby : runLby;
			return !HasMissed(yaw);
		}

		// `yaw` and `previousYaw` are LBYs, `previousStill` whether we know the record before stood on the ground,
		// `seen` false when there is no record before this one or packets were missed since
		LbyTiming Update(float now, bool onGround, bool moving, float yaw, bool seen, bool previousStill, float previousYaw) {
			if (!onGround || moving) {
				real = false;
				earlyChanges = 0;
				// in the air the timer runs out unseen, and the first packet on the ground may still start in the air: no
				// change there doesn't mean the flick came
				known = false;
				if (onGround) {
					Moved(now);
					missed = false;
				}
				return LbyTiming::NoChange;
			}
			if (!seen) {
				real = known = false;
				due = now + LBY_TIMER;
				return LbyTiming::NoChange;
			}
			const float moved = std::fabs(std::remainder(yaw - previousYaw, 360.f));
			if (moved == 0.f) {
				// ran out with no change: the flick wrote the LBY they already had, so the next one is a whole timer on.
				// (Not when nothing was written, which we can't see. Left unknown from here, no change ever counted as early
				// and the simulated breakers lost 3 to 8 points)
				if (now >= due)
					due = now + LBY_TIMER;
				return LbyTiming::NoChange;
			}
			if (!previousStill) {
				// the change that ends a run: their last moving command, or a first flick. Under 35 degrees only moving
				// does that; else the timer is a guess (called a flick, the real one 0.22 s on looked early).
				// After a jump or dormancy it was unknown before and stays so
				due = now + AFTER_MOVING;
				known = known && moved < LBY_UPDATE_DELTA;
				return LbyTiming::Unknown;
			}
			const LbyTiming timing = !known ? LbyTiming::Unknown : now < due - EARLY_MARGIN ? LbyTiming::Early : LbyTiming::OnTime;
			if (timing == LbyTiming::Early)
				++earlyChanges;
			if (moved > LBY_UPDATE_DELTA)
				real = timing == LbyTiming::Early;
			if (earlyChanges > 1)
				real = false;
			due = now + LBY_TIMER;
			known = true;
			return timing;
		}
	};

	// Trading the lag record we'd shoot for another, by the damage a probe of each does: for more damage, but a resolved
	// one (its yaw seen, not guessed) goes for a guessed one only when that reaches `needed` and it doesn't itself
	inline bool BetterRecord(bool resolved, float damage, bool otherResolved, float otherDamage, float needed) {
		if (otherDamage <= damage)
			return false;
		return !resolved || otherResolved || (damage < needed && otherDamage >= needed);
	}
}
