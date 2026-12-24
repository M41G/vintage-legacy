#pragma once
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

// A recorded run-up: every command from the last standstill to a moment after the nade left our hand, played back
// one for one. Bunny hops and strafes come out the same because the server runs the same commands from the same spot.
namespace nade {
	constexpr int ROUTE_JUMP = 1 << 1, ROUTE_DUCK = 1 << 2; // IN_JUMP, IN_DUCK
	// what a route may press: jump, duck, forward, back, left, right, walk and fast duck. A pasted one gets nothing else
	constexpr int ROUTE_BUTTONS = ROUTE_JUMP | ROUTE_DUCK | 1 << 3 | 1 << 4 | 1 << 9 | 1 << 10 | 1 << 17 | 1 << 22;
	constexpr int MAX_ROUTE = 64 * 15; // commands: 15 s
	constexpr int ROUTE_TAIL = 12;     // commands kept after the release: the nade leaves 0.1 s later, with our speed then

	struct RouteFrame {
		float pitch = 0.f, yaw = 0.f;     // the view
		float forward = 0.f, side = 0.f;  // movement against that view, as sent
		int buttons = 0;
		bool ground = false;              // on the ground before the command ran
		float pos[3] = {};                // where we were then: for drawing, not needed to play it back
	};
	using Route = std::vector<RouteFrame>;

	inline float WrapYaw(float yaw) { return std::remainder(yaw, 360.f); }

	// movement against one view turned into the same movement against another
	inline void TurnMove(float fromYaw, float toYaw, float& forward, float& side) {
		const float turn = WrapYaw(fromYaw - toYaw) * 0.0174532925f;
		if (turn == 0.f)
			return; // bit for bit what was recorded
		const float f = forward, s = side;
		forward = f * std::cos(turn) + s * std::sin(turn);
		side = s * std::cos(turn) - f * std::sin(turn);
	}

	// a command that leaves the ground: a fresh jump press while standing on it
	inline bool IsJump(const Route& route, int i) {
		return i >= 0 && i < int(route.size()) && (route[i].buttons & ROUTE_JUMP) && route[i].ground
			&& (i == 0 || !(route[i - 1].buttons & ROUTE_JUMP));
	}

	// hold jump on this command? A hop can land a command early or late of the recording (a slope, the start a fraction of
	// a unit off): held around a hop's own command, and auto jump lets it through once we are on the ground
	inline bool HoldJump(const Route& route, int t) {
		constexpr int SLACK = 2;
		if (t < 0 || t >= int(route.size()))
			return false;
		for (int j = t - SLACK; j <= t + SLACK; ++j)
			if (IsJump(route, j) && (j <= t || !route[t].ground))
				return true;
		return false;
	}

	// where the parts begin and end: the start, every jump, the release
	inline std::vector<int> RouteMarks(const Route& route, int release) {
		std::vector<int> marks = { 0 };
		for (int i = 1; i < release; ++i)
			if (IsJump(route, i))
				marks.push_back(i);
		if (release > marks.back())
			marks.push_back(release);
		return marks;
	}

	// a part from one hop to the next lasts as long as the hop does: only a run-up or the way to the throw has a length
	inline bool PartLengthFixed(const Route& route, const std::vector<int>& marks, int part) {
		return part + 2 < int(marks.size()) && marks[part + 1] > 0 && !route[marks[part + 1] - 1].ground;
	}

	// One part of a route changed: `ticks` long, everything from its start turned `turnRight` degrees, crouch held through
	// it or not (-1 as it is). The drawn positions follow roughly; a throw measures them again
	inline Route EditPart(Route route, int& release, int part, int ticks, float turnRight, int crouch) {
		const auto marks = RouteMarks(route, release);
		if (part < 0 || part + 1 >= int(marks.size()))
			return route;
		const int begin = marks[part], end = marks[part + 1], length = end - begin;
		ticks = std::clamp(ticks, 1, length + std::max(MAX_ROUTE - int(route.size()), 0));

		if (ticks != length) {
			const RouteFrame last = route[end - 1];
			float step[3] = {};
			for (int k = 0; k < 3; ++k)
				step[k] = route[end].pos[k] - last.pos[k];
			const RouteFrame cut = ticks < length ? route[begin + ticks] : route[end];
			if (ticks < length)
				route.erase(route.begin() + begin + ticks, route.begin() + end);
			else {
				Route added(ticks - length, last);
				for (int n = 0; n < int(added.size()); ++n) {
					added[n].buttons &= ~ROUTE_JUMP;
					for (int k = 0; k < 3; ++k)
						added[n].pos[k] = last.pos[k] + step[k] * float(n + 1);
				}
				route.insert(route.begin() + end, added.begin(), added.end());
			}
			float shift[3];
			for (int k = 0; k < 3; ++k)
				shift[k] = ticks < length ? cut.pos[k] - (last.pos[k] + step[k]) : step[k] * float(ticks - length);
			for (int i = begin + ticks; i < int(route.size()); ++i)
				for (int k = 0; k < 3; ++k)
					route[i].pos[k] += shift[k];
			release += ticks - length;
		}
		if (crouch >= 0)
			for (int i = begin; i < begin + ticks; ++i)
				route[i].buttons = crouch ? route[i].buttons | ROUTE_DUCK : route[i].buttons & ~ROUTE_DUCK;
		if (turnRight != 0.f) {
			const float turn = -turnRight * 0.0174532925f, c = std::cos(turn), s = std::sin(turn);
			const float x = route[begin].pos[0], y = route[begin].pos[1];
			for (int i = begin; i < int(route.size()); ++i) {
				RouteFrame& frame = route[i];
				frame.yaw = WrapYaw(frame.yaw - turnRight);
				const float dx = frame.pos[0] - x, dy = frame.pos[1] - y;
				frame.pos[0] = x + dx * c - dy * s;
				frame.pos[1] = y + dx * s + dy * c;
			}
		}
		return route;
	}

	// one line of text: a lineup file keeps a route on one line, and floats come back exactly
	inline std::string RouteText(const Route& route) {
		std::string text;
		char line[192];
		for (const RouteFrame& f : route) {
			std::snprintf(line, sizeof(line), "%.9g %.9g %.9g %.9g %d %d %.2f %.2f %.2f;", f.pitch, f.yaw, f.forward, f.side,
				f.buttons, int(f.ground), f.pos[0], f.pos[1], f.pos[2]);
			text += line;
		}
		return text;
	}

	// empty when any of it isn't a route: half a run-up throws somewhere else
	inline Route ParseRoute(const std::string& text) {
		Route route;
		const char* at = text.c_str();
		while (*at) {
			RouteFrame f;
			float values[9];
			for (int k = 0; k < 9; ++k) {
				char* next = nullptr;
				values[k] = std::strtof(at, &next);
				// the buttons are bits, up to 1 << 24: whole in a float
				if (next == at || !std::isfinite(values[k]) || std::fabs(values[k]) > (k == 4 ? 16777216.f : 100000.f))
					return {};
				at = next;
			}
			if (*at++ != ';' || int(route.size()) >= MAX_ROUTE + ROUTE_TAIL + 1)
				return {};
			f.pitch = std::clamp(values[0], -89.f, 89.f);
			f.yaw = WrapYaw(values[1]);
			f.forward = std::clamp(values[2], -1000.f, 1000.f);
			f.side = std::clamp(values[3], -1000.f, 1000.f);
			f.buttons = int(values[4]) & ROUTE_BUTTONS;
			f.ground = values[5] != 0.f;
			for (int k = 0; k < 3; ++k)
				f.pos[k] = values[6 + k];
			route.push_back(f);
		}
		return route;
	}
}
