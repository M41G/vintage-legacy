#pragma once

namespace Engine {
	// The "Gradient lines" scope effect: four lines out from the screen centre (a pixel boundary), each starting
	// gap + offset from it and `length` long, `thickness` wide across the centre line. innerAtStart: the line's inner
	// end is at its x/y (right, down) rather than at its far edge (left, up)
	struct ScopeLineRect {
		int x, y, w, h;
		bool horizontal, innerAtStart;
	};

	// out: right, left, down, up
	inline void ScopeLineRects(int cx, int cy, int gap, int offset, int length, int thickness, ScopeLineRect (&out)[4]) {
		const int start = gap + offset, across = thickness / 2;
		out[0] = { cx + start,          cy - across, length,    thickness, true,  true };
		out[1] = { cx - start - length, cy - across, length,    thickness, true,  false };
		out[2] = { cx - across, cy + start,          thickness, length,    false, true };
		out[3] = { cx - across, cy - start - length, thickness, length,    false, false };
	}
}
