#pragma once
#include <cmath>

// A map's world box (CWorld's m_WorldMins then m_WorldMaxs, x y z each), the fingerprint the lineup files keep so a
// renamed or re-uploaded copy of a map finds the original's lineups.
namespace nade {
	// both boxes real (every max above its min) and within a unit of each other on all six sides
	inline bool SameWorld(const float (&a)[6], const float (&b)[6]) {
		for (int i = 0; i < 3; ++i)
			if (!(a[i + 3] > a[i]) || !(b[i + 3] > b[i]))
				return false; // an empty or unread box (all zeros) would match every other one
		for (int i = 0; i < 6; ++i)
			if (!(std::fabs(a[i] - b[i]) <= 1.f)) // written so a NaN fails
				return false;
		return true;
	}
}
