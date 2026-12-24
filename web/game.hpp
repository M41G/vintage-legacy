#pragma once
#include <string>
#include <vector>

// What the menu would get from the game: made-up players and lineups, our own models and finishes, and the Rocketbox officer.
namespace vintage::web
{
	// a file of site/menu/vintage-menu.pak (tools/pack.py) once it is downloaded
	bool ReadFile(const std::string& path, std::vector<unsigned char>& out);

	void FillPlayers();
	void FillLineups();
	void FillSkins(); // needs the pak
}
