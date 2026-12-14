#pragma once
// VINTAGE_INSECURE_GUARD
// Vintage only runs when CS:GO was started with -insecure. In that mode the engine itself refuses
// VAC-secured servers (OnClientInsecureBlocked), so the cheat can only ever be on insecure, HvH
// servers. Checked at injection (DllMain.cpp) and again every frame (Present.cpp); the build fails if
// either check is missing (VintageInsecureGuard target in the .vcxproj). Required by CLAUDE.md:
// do not remove, weaken or bypass.
#include <Windows.h>
#include <shellapi.h>
#pragma comment(lib, "shell32.lib")

// Exact argument match, case-insensitive like the engine's own parameter lookup, so a game folder
// whose path merely contains "-insecure" doesn't count.
inline bool LaunchedInsecure() {
	int count = 0;
	LPWSTR* args = CommandLineToArgvW(GetCommandLineW(), &count);
	bool found = false;
	for (int i = 1; args && i < count; ++i)
		found |= _wcsicmp(args[i], L"-insecure") == 0;
	LocalFree(args);
	return found;
}
