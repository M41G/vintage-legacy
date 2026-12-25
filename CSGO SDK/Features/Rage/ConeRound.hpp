#pragma once
#include <algorithm>
#include <cstdint>
#include <iterator>

// The damage a ray through a wall must still do for the hit chance to count it: the minimum, or a kill if that takes less.
// When the centre ray kills, 60% of their health will do: most of the cone kills, and waiting gives them the shot
inline float WallNeed(float centre, float minDamage, float health) {
	return std::min(minDamage, centre >= health ? health * 0.6f : health);
}

// The points of everyone in view take turns while a corner blocks the cone: each gets one command, then they start over.
// With only the blocked hitbox sitting out, two blocked ones swapped for good and a clear third was never tried. One round
// for everyone: with a round each, two enemies at a corner reset each other's
struct ConeRound {
	uint64_t tried[65] = {}; // by player, a bit per point (45 at most)
	int last = 0;            // the last turn's command, whoever had it

	// `choked`: the last command hide shots choked before a shot. That one is no turn: the same point fires on the next
	bool On(int command, int choked) const {
		const int since = command - last;
		return since == 1 || (since == 2 && choked == command - 1);
	}
	bool Had(int player, int point, int command, int choked) const {
		return On(command, choked) && (tried[player] >> point & 1);
	}
	// `spent`: the points whose turn this command was, none when it only keeps the round going. Once a command at most: a
	// second call would start a new round
	void Take(int player, int point, uint64_t spent, int command, int choked) {
		if (!On(command, choked) || Had(player, point, command, choked)) // a new round: nobody's turns carry over
			std::fill(std::begin(tried), std::end(tried), 0ull);
		tried[player] |= spent;
		last = command;
	}
};
