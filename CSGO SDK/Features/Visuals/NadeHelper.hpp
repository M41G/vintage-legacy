#pragma once
#include <string>

class CUserCmd;
class C_CSPlayer;
class C_WeaponCSBaseGun;

// Grenade lineups: drawn where to stand and aim, thrown for you on a held key, recorded from your own
// throws, one JSON file per map in vintage\nades next to the game.
namespace nade {
	// the menu's editor for the lineup you stand on and aim nearest to; changes write straight back
	struct Editor {
		char name[48] = "";
		float pitch = 0.f, yaw = 0.f;
		int click = 0; // 0 left, 1 both (half throw), 2 right
		int runTicks = 0, runDir = 0, jumpTicks = 0;
		bool jump = false, duck = false;
	};
	Editor& GetEditor();

	void CreateMove(CUserCmd* cmd, C_CSPlayer* local, C_WeaponCSBaseGun* weapon);
	void Paint();

	// walking, aiming or throwing for the player: anti-aim and auto strafe stay out of it
	bool Busy();

	// the indicator panel for the lineup you stand on
	bool Indicator(std::string& title, std::string& desc);

	// menu buttons; they run on the next tick, in the game's own thread
	void RenameSelected();
	void DeleteSelected();
	void MoveSelectedHere();
	void ImportOtc();
}
