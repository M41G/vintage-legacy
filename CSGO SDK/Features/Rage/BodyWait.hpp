#pragma once

// A jumper's body for a scout with "Body aim first when: In air": it needs only this much, not the minimum damage, which on
// a kill-only scout left nothing but the head. Logged shots at
// jumpers hit 30% at the head and 72% at the body (2026-12-24). 60: any second body shot then kills
constexpr float AIR_BODY_DAMAGE = 60.f;
constexpr float AirBodyNeed(float need) { return need < AIR_BODY_DAMAGE ? need : AIR_BODY_DAMAGE; }
// among those body points: clearly more damage wins (a clear stomach over a pelvis behind a crate), then the centre
constexpr bool BetterAirBody(float damage, bool center, float bestDamage, bool bestCenter) {
	return damage > bestDamage * 1.1f || (center && !bestCenter && damage >= bestDamage * 0.9f);
}

// Only the head shows and its yaw is a guess, but a body shot would kill and the body is about to show: hold the head shot
// for a moment. Logged shots on guessed yaws hit 24% at the head and 75% at the body (2026-12-23).
// One short wait per look at a player, in commands since it began, not commands held: a lag breaker's shootable ticks are
// spread over several packets. Then the head is shot, and nothing waits again until they weren't our target for a second
struct BodyWait {
	static constexpr int MAX_TICKS = 8; // 125 ms: a longer hold gives them the first shot
	static constexpr int NEW_LOOK = 64;
	static constexpr int BELOW_HEALTH = 75; // hurt enemies only (the owner's pick): a scout's body shot kills from about here
	int start[65] = {}, seen[65] = {}; // by player: the command the wait began on (0: not yet), the last one they were our target

	static bool Hurt(int health) { return health < BELOW_HEALTH; }

	bool Left(int player, int command) const {
		return !start[player] || NewLook(player, command) || command - start[player] < MAX_TICKS;
	}
	void See(int player, int command) {
		if (NewLook(player, command))
			start[player] = 0;
		seen[player] = command;
	}
	void Hold(int player, int command) {
		if (!start[player])
			start[player] = command;
	}

	// How far a player moves within `ticks`: by whole packets, and only once one lands. `sincePacket`: ticks since the last
	static int PacketTicks(int ticks, int sincePacket, int packet) {
		packet = packet > 1 ? packet : 1;
		return ((sincePacket > 0 ? sincePacket : 0) + ticks) / packet * packet;
	}

private:
	bool NewLook(int player, int command) const { // (commands start over on a reconnect)
		return command < seen[player] || command - seen[player] > NEW_LOOK;
	}
};
