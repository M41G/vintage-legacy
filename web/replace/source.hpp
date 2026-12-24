#pragma once
// The menu's view of the game, on the web: not in a map, no translations but our own collection names.
#include <windows.h>
#include <string>

constexpr int GLOVE_T_SIDE = 5028, GLOVE_CT_SIDE = 5029; // SDK/Definitions.hpp

namespace Interfaces
{
	struct Engine {
		bool IsInGame() const { return false; }
		const char* GetLevelNameShort() const { return ""; }
	};
	struct Localize { const wchar_t* Find(const char* token) const; };
	inline Engine* m_pEngine = new Engine;
	inline Localize* m_pLocalize = new Localize;
}

inline std::string GetDocumentsDirectory() { return "/app"; }
