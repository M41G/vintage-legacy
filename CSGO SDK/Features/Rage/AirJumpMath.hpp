#pragma once

// Ticks of free fall until our feet reach the ground `height` units below, stepping gravity the way
// CGameMovement does (half before the move, half after). 0 when already there; -1 when it takes more
// than maxTicks. Air jump fires once landing fits inside the charge, so the server's extra commands
// carry us down and the jump goes off the tick we touch.
inline int TicksToLand(float height, float vz, float gravity, float interval, int maxTicks) {
	float z = height;
	for (int tick = 1; tick <= maxTicks; ++tick) {
		vz -= gravity * interval * 0.5f;
		z += vz * interval;
		vz -= gravity * interval * 0.5f;
		if (z <= 0.f)
			return tick;
	}
	return height <= 0.f ? 0 : -1;
}
