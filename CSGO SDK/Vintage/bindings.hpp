#pragma once

namespace menu
{
	// Pushes the menu-side values that have no direct g_Vars storage (colours,
	// multi-select bitmasks, the manual anti-aim direction) into g_Vars. Once per
	// frame, after Panel::Draw.
	void SyncToCheat();

	// The "Menu scale" setting as a factor: 1.0 for 100%, 1.25 for 125%, and so on.
	float MenuScale();
}
