#pragma once
// The ESP's flags beside the box, in the order of the Flags setting (defs.cpp FLAG_OPTIONS), and the text each shows
// once its nickname is set. Shared by the game ESP (ESP.cpp) and the Players preview (preview.cpp), so both say the
// same thing. No SDK types: self-tested on its own (scratchpad flags_test.cpp).
#include <string>

namespace espflags
{
	enum Flag { ZOOM, FLASHED, MONEY, KEVLAR, BOMB, DEFUSING, DISTANCE, PIN, RESOLVER, LETHAL, HITCHANCE, COUNT };

	// The text a flag shows. A nickname takes the place of the flag's own word; a flag that shows a value keeps it:
	// money "$4750" -> "<nick>4750", distance "24 FT" -> "24 <nick>", hit chance "85%" -> "85<nick>", the resolver
	// mode "LBY" -> "<nick> LBY". Kevlar's value is its word ("HK" or "K"), so a nickname replaces it.
	inline std::string Text(int flag, const char* nickname, const std::string& value = "")
	{
		const bool named = nickname && *nickname;
		const std::string nick = named ? nickname : "";
		switch (flag) {
		case ZOOM:      return named ? nick : "ZOOM";
		case FLASHED:   return named ? nick : "FLASH";
		case MONEY:     return (named ? nick : "$") + value;
		case KEVLAR:    return named ? nick : value;
		case BOMB:      return named ? nick : "BOMB";
		case DEFUSING:  return named ? nick : "DEF";
		case DISTANCE:  return value + " " + (named ? nick : "FT");
		case PIN:       return named ? nick : "PIN";
		case RESOLVER:  return named ? nick + " " + value : value;
		case LETHAL:    return named ? nick : "LETHAL";
		case HITCHANCE: return value + (named ? nick : "%");
		default:        return value;
		}
	}

	// after the hit chance: the damage the ragebot predicts for that shot
	inline std::string Damage(int damage) { return " " + std::to_string(damage) + " DMG"; }
}
