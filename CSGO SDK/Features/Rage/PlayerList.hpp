#pragma once
#include "PlayerPattern.hpp"
#include <cstdint>
#include <string>
#include <vector>

// The player list: settings and the anti-aim pattern we learned for each player, kept by Steam ID in
// vintage\players.json next to the game (bots by name, for the session only).
// One mutex guards everything, so every call here works from the game thread and from the menu's.
namespace players {
	enum HitboxBit { HitHead = 1, HitChest = 2, HitStomach = 4, HitPelvis = 8, HitArms = 16, HitLegs = 32, HitFeet = 64 };

	struct Settings {
		bool friendly = false;    // never a target, no knife or zeus either
		bool forceSafe = false;   // safe points only
		bool priority = false;    // picked ahead of everyone without it
		bool ownDamage = false;   // the weapon's minimum damage replaced (its 100+ = HP + the rest works here too)
		int minDamage = 0;
		bool ownHitchance = false;
		int hitchance = 0;
		bool ownHitboxes = false; // the weapon's hitboxes replaced
		int hitboxes = 0;         // HitboxBit; none set = nothing on them is shot
		bool matchPattern = false; // the resolver starts from their pattern where it has one
		bool matchBacktrack = false; // shoot them at the backtrack that hits them best, trying the others to find it
		bool operator==(const Settings& o) const {
			return friendly == o.friendly && forceSafe == o.forceSafe && priority == o.priority && ownDamage == o.ownDamage
				&& minDamage == o.minDamage && ownHitchance == o.ownHitchance && hitchance == o.hitchance
				&& ownHitboxes == o.ownHitboxes && hitboxes == o.hitboxes && matchPattern == o.matchPattern
				&& matchBacktrack == o.matchBacktrack;
		}
		bool operator!=(const Settings& o) const { return !(*this == o); }
	};

	// ---- the menu: everyone on the server ----
	struct Row {
		uint64_t id = 0; // Steam ID; a bot's is made up from its name. What Pick, settings and patterns go by
		std::string name;
		bool bot = false, enemy = false, alive = false;
		bool playing = false; // on a team, not spectating
		Settings settings;
		int headHits = 0, hits = 0, misses = 0; // over all stances
	};
	std::vector<Row> List();                          // by team, enemies first, then by name
	bool GetSettings(uint64_t id, Settings& out);     // false: not a player we know
	void SetSettings(uint64_t id, const Settings& settings);
	bool GetPattern(uint64_t id, Pattern& out);
	void ClearPattern(uint64_t id);

	// ---- the game thread ----
	void Update();                                    // each frame in a game: who is on the server; saves what changed
	Settings For(int entityIndex);                    // defaults for a player we don't know (or none)
	// a judged shot: a hit on `hitgroup`, or a miss the resolver is to blame for (hitgroup -1)
	// `proves`: it says where the head was (a guessed yaw that hit or missed the head, or a hit point that leaves one yaw);
	// else only the table counts it
	void Learn(int entityIndex, Stance stance, const Angles& angles, int hitgroup, bool proves);
	// a judged shot at a guessed yaw, `ticks` behind their newest record
	void LearnBacktrack(int entityIndex, int ticks, bool hit);
	// the backtrack range to shoot them at, of those they have a record in; -1: no preference
	int BacktrackFor(int entityIndex, const bool (&has)[BACKTRACK_RANGES]);
	// the yaw their pattern says for this stance; false: Match pattern off, or nothing proven yet
	bool PatternYaw(int entityIndex, Stance stance, const References& now, float& yaw);
	Match PatternMatch(int entityIndex, Stance stance); // what PatternYaw goes by, for the log
	void Flush();                                     // unload: write what is not saved yet
}
