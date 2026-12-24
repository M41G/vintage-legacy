#pragma once
#include <algorithm>

namespace Engine {
	// How many of our commands the server runs per packet (its sv_maxusrcmdprocessticks, 16 by default). Only
	// server.dll has that cvar and it is never sent to clients, so it is measured: a packet of N commands moves our
	// tickbase on the server by as many as it ran (CBasePlayer::PhysicsSimulate counts at most that many), and the
	// tickbase it networks back shows the shortfall. Reset to 16 whenever we aren't connected.
	inline int g_serverCommandLimit = 16;

	// the most commands to choke before a send: the limit, less the sent one, less one spare for a frame that builds
	// two commands at low fps. Never over 14, the most anything here was built for
	inline int MaxChoke() {
		return std::clamp(g_serverCommandLimit - 2, 1, 14);
	}

	// The server's side of our commands (server.dll 1.36.2.9, 0x102e8d94 and 0x102e9269): each server tick adds one credit,
	// each command it runs spends one, and with more than the limit saved up it runs our last command once more, movement
	// included. An estimate from what we send: loss and jitter are not in it
	struct CommandCredit {
		int credit = 0, repeats = 0;       // repeats: since our last packet
		float forward = 0.f, side = 0.f;   // the last sent command's movement: what a repeat runs

		// one tick: `run` of our commands go out that it will run (0 while choking or charging)
		constexpr void Tick(int run, int limit) {
			++credit;
			Spend(run);
			if (credit > limit) {
				credit = limit;
				++repeats;
			}
		}
		constexpr void Spend(int commands) { credit = std::max(0, credit - commands); }
		// whether one more choked command stays clear of a repeat
		constexpr bool RoomToChoke(int limit) const { return credit < limit - 1; }
	};
	static_assert([] { // choking while there is room: a whole choke normally, none repeated with a charge's credit still there
		CommandCredit charged, normal;
		charged.credit = 14;
		int chargedChoke = 0, normalChoke = 0;
		for (; chargedChoke < 14 && charged.RoomToChoke(16); ++chargedChoke)
			charged.Tick(0, 16);
		charged.Tick(chargedChoke + 1, 16);
		for (; normalChoke < 14 && normal.RoomToChoke(16); ++normalChoke)
			normal.Tick(0, 16);
		normal.Tick(normalChoke + 1, 16);
		return chargedChoke == 1 && charged.repeats == 0 && normalChoke == 14 && normal.repeats == 0;
	}());
	static_assert([] { // a 14 tick charge, the shot, then 14 choked: 12 repeats; sending every tick saves nothing up
		CommandCredit charged, normal;
		for (int i = 0; i < 14; ++i)
			charged.Tick(0, 16), normal.Tick(1, 16);
		charged.Tick(1, 16);
		for (int i = 0; i < 14; ++i)
			charged.Tick(0, 16);
		return charged.repeats == 12 && charged.credit == 16 && normal.credit == 0 && normal.repeats == 0;
	}());

	// one packet's probe: its last command, the tickbase it ran at, and how many commands it carried
	struct CommandProbe {
		int command = 0, tickbase = 0, sent = 0;
		bool pending = false;
	};
	inline CommandProbe g_commandProbe;
	inline int g_commandLimitCandidate = 0; // a shortfall seen once, waiting for a second packet to agree
	inline int g_commandLimitCeiling = 17;  // an estimate that came up short, never stepped back up to (17: none)
	inline int g_commandLimitAgreements = 0; // short packets so far agreeing with the candidate
	inline int g_commandLimitLastUp = 0;     // the estimate a step up last went to (0: the last change wasn't one)

	// Folds one measured packet into the estimate. `sent` commands went out, `shortfall` is how many ticks the server's
	// tickbase came up short of running them all. The server also clock-corrects our tickbase by a tick or two, so only
	// a shortfall of 3+ counts, and only when two packets agree (within a tick). A packet that ran all its commands
	// proves the limit is at least that many: it raises an estimate that was too low (the server changed it)
	// `ceiling` (optional): an estimate that came up short; step-ups stop under it, or a 12-command server looped 13-14
	// for good, a full packet losing a command every time it sat at 14 (audit)
	// `agreements` (optional): with it, three short packets must agree, not two. A bot server (16) read as 12 from two
	// clock corrections, and fake lag was capped at 10 with fake duck off for the rest of the session
	// `lastUp` (with `ceiling`): the ceiling is set only by a step up that came straight back short. Set on any short
	// packet at the cap (the server's clock correction too), each one lowered the estimate and its ceiling together,
	// and it could only go down until disconnect (audit)
	inline int UpdateCommandLimit(int current, int sent, int shortfall, int& candidate, int* ceiling = nullptr, int* agreements = nullptr,
		int* lastUp = nullptr) {
		constexpr int MIN_PROBE = 10;       // smaller packets can't show a limit worth knowing
		constexpr int NOISE = 2;            // the server's clock correction
		if (sent < MIN_PROBE)
			return current;
		if (shortfall <= NOISE) {
			// a packet smaller than the candidate limit says nothing against it: fake lag alternating sizes kept clearing
			// a real low limit before three short packets could agree (audit)
			// one of exactly the candidate's size fits a limit of the candidate: only a bigger one disproves it
			if (!candidate || sent > candidate) {
				candidate = 0;
				if (agreements)
					*agreements = 0;
			}
			// chokes are capped under the estimate, so a packet can never prove more than it: one that ran in full at
			// the cap steps it up a command, and a wrong step is caught by the next two short packets (audit: a false
			// low reading stuck until disconnect). Only a packet with no shortfall at all: one or two short counted as
			// noise let it climb past a lowered server's limit to 16 (audit)
			// and one or two short at the cap steps it back down, it had climbed one too far; at 16 (the default, nothing
			// measured lower) that is the server's clock correction
			if (shortfall > 0) {
				if (current < 16 && sent >= current - 1) {
					if (ceiling && lastUp && *lastUp == current)
						*ceiling = current;
					if (lastUp)
						*lastUp = 0;
					return std::max(current - 1, 4);
				}
				return current;
			}
			const int top = ceiling ? std::min(16, *ceiling - 1) : 16;
			const int raised = std::max(current, std::min(sent >= current - 1 ? std::max(sent, current + 1) : sent, top));
			if (lastUp && raised > current)
				*lastUp = raised;
			// a full packet at the level it stepped up to: that level holds, so a short packet later is clock
			// correction, not "came straight back short" (that ratcheted the ceiling down on every correction)
			else if (lastUp && *lastUp == current && sent >= current - 1)
				*lastUp = 0;
			return raised;
		}
		const int ran = std::clamp(sent - shortfall, 4, 16);
		if (candidate && std::abs(candidate - ran) <= 1) {
			const int agreed = std::min(candidate, ran);
			if (agreements && ++*agreements < 2) {
				candidate = agreed;
				return current;
			}
			candidate = 0;
			if (agreements)
				*agreements = 0;
			return agreed;
		}
		candidate = ran;
		if (agreements)
			*agreements = 0;
		return current;
	}
}
