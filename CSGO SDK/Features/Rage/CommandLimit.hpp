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

	// one packet's probe: its last command, the tickbase it ran at, and how many commands it carried
	struct CommandProbe {
		int command = 0, tickbase = 0, sent = 0;
		bool pending = false;
	};
	inline CommandProbe g_commandProbe;
	inline int g_commandLimitCandidate = 0; // a shortfall seen once, waiting for a second packet to agree

	// Folds one measured packet into the estimate. `sent` commands went out, `shortfall` is how many ticks the server's
	// tickbase came up short of running them all. The server also clock-corrects our tickbase by a tick or two, so only
	// a shortfall of 3+ counts, and only when two packets agree (within a tick). A packet that ran all its commands
	// proves the limit is at least that many: it raises an estimate that was too low (the server changed it)
	inline int UpdateCommandLimit(int current, int sent, int shortfall, int& candidate) {
		constexpr int MIN_PROBE = 10;       // smaller packets can't show a limit worth knowing
		constexpr int NOISE = 2;            // the server's clock correction
		if (sent < MIN_PROBE)
			return current;
		if (shortfall <= NOISE) {
			candidate = 0;
			// chokes are capped under the estimate, so a packet can never prove more than it: one that ran in full at
			// the cap steps it up a command, and a wrong step is caught by the next two short packets (audit: a false
			// low reading stuck until disconnect). Only a packet with no shortfall at all: one or two short counted as
			// noise let it climb past a lowered server's limit to 16 (audit)
			// and one or two short at the cap steps it back down, it had climbed one too far; at 16 (the default, nothing
			// measured lower) that is the server's clock correction
			if (shortfall > 0)
				return current < 16 && sent >= current - 1 ? std::max(current - 1, 4) : current;
			return std::max(current, std::min(sent >= current - 1 ? std::max(sent, current + 1) : sent, 16));
		}
		const int ran = std::clamp(sent - shortfall, 4, 16);
		if (candidate && std::abs(candidate - ran) <= 1) {
			const int agreed = std::min(candidate, ran);
			candidate = 0;
			return agreed;
		}
		candidate = ran;
		return current;
	}
}
