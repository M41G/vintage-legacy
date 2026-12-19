#include "../Hooked.hpp"

void __stdcall Hooked::LockCursor() {
	g_Vars.globals.szLastHookCalled = XorStr("16");

	oLockCursor((void*)Interfaces::m_pSurface.Xor());

	// game input stays on: with the menu open at the main menu or while dead it used to be switched off, which also
	// killed the console key until the menu was closed (the menu opens on inject). The menu's WndProc already keeps
	// clicks over it and typing in its text fields from the game
	Interfaces::m_pInputSystem->EnableInput(true);

	if (g_Vars.globals.menuOpen)
		Interfaces::m_pSurface->UnlockCursor();
}
