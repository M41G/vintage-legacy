#pragma once
#include <string>
#include <vector>

class CUserCmd;
class C_CSPlayer;
class C_WeaponCSBaseGun;

// Grenade lineups: drawn where to stand and aim, thrown for you on a held key, recorded from your own
// throws, one JSON file per map in vintage\nades next to the game.
namespace nade {
	enum class Kind; // NadeLineup.hpp

	// the menu's editor for the lineup picked in the list (clicked again: let go), else the one you stand on and aim
	// nearest to; changes write straight back
	struct Editor {
		char from[48] = "", to[48] = "", description[96] = "";
		float pitch = 0.f, yaw = 0.f;
		float strength = 100.f; // percent: 100 left click, 50 both, 0 right click
		int style = 0; // the Throw dropdown: bit 0 jump, bit 1 run, STYLE_RECORDED a recorded run-up
		int runTicks = 0, jumpTicks = 0;
		float runYaw = 0.f; // Lineup::runYaw
		bool run = false, jump = false, duck = false;
		bool superToss = false; // full-speed run-up, full strength and a jump timed to leave with the nade
		bool existing = false; // false: a new lineup (the list's "+ New lineup", or nothing picked or stood on)
		bool cheats = false;   // sv_cheats is on: Teleport there works
		// a recorded run-up, one part of it at a time: start to jump, jump to jump, jump to throw
		int part = 1, parts = 0;
		int partTicks = 1, partMaxTicks = 2;
		float partTurn = 0.f; // degrees to the right, from this part on, since it was picked
		bool partDuck = false;
		bool hasParts = false, manyParts = false, partHasLength = false; // which of its rows show
		char partName[64] = "Part";
	};
	constexpr int STYLE_RECORDED = 4;
	Editor& GetEditor();

	// the Nades tab's list: every lineup of this map, copied on the game thread for the menu to read
	struct ListRow { std::string title, from, to, description, style; Kind kind; };
	struct List {
		std::vector<ListRow> rows;
		int generation = 0; // changes when indexes shift (another map, a delete): a pick from an older list is ignored
		int editing = -1;   // the row the editor shows, -1 a new lineup
	};
	constexpr int NEW_LINEUP = -2; // Pick's index for the list's "+ New lineup" row
	List GetList(); // menu thread; also fills the name boxes the game thread asked for

	void CreateMove(CUserCmd* cmd, C_CSPlayer* local, C_WeaponCSBaseGun* weapon);
	void Flush(bool now = false); // every frame, dead or in the main menu too: writes what a slider changed once the mouse lets go (now: at once)
	// the same command once everything has had its say: what the recording keeps
	void Sent(const CUserCmd* cmd);
	void Paint();

	// walking, aiming, throwing or putting a grenade away for the player: anti-aim and auto strafe stay out of it
	bool Busy();
	// playing back a recorded run-up: nothing else may touch its movement; only auto jump's rule applies (HoldJump)
	bool Replaying();

	// fast throw: extra commands auto throw asked for on this command (0 none); taking it clears it
	int TakeFastThrow();

	// Skip pull-out animation: our view model jumps the grenade's draw to its end (FRAME_RENDER_START)
	void SkipDraw();

	// menu buttons; they run on the next tick, in the game's own thread
	void Pick(int index, int generation);
	void RenameSelected();
	void DeleteSelected(); // the first click arms it, a second within 3 s deletes
	bool DeleteArmed();
	void UseSpot();        // a new lineup's spot, or the selected one's moved here
	void UseAim();
	void TeleportToSelected();
	void DuplicateSelected();
	void WalkToSelected();
	void TestSelected();
	void SaveNew();
	void ImportHelper();
	void CopySelected();  // the clipboard, as JSON
	void CopyAll();
	void PasteLineups(); // our JSON or the gamesense helper's, one lineup or an array
}
