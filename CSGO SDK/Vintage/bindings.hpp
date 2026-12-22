#pragma once
#include "../Features/Rage/PlayerList.hpp"

struct ImDrawList;
struct ImVec2;

namespace menu
{
	struct Control;

	// Pushes the menu-side values that have no direct g_Vars storage (colours,
	// multi-select bitmasks, the manual anti-aim direction) into g_Vars. Once per
	// frame, after Panel::Draw.
	void SyncToCheat();

	// The "Menu scale" setting as a factor: 1.0 for 100%, 1.25 for 125%, and so on.
	float MenuScale();

	// the Players tab's page: 0 enemy, 1 local, 2 viewmodel
	extern int playersView;

	// the Players tab's pane: a figure wearing the ESP, chams and glow settings as they stand
	void DrawPlayersPreview(ImDrawList* drawList, ImVec2 topLeft, ImVec2 bottomRight);

	// the Nades tab's body: the map's lineups, filtered by kind; a click picks the one the editor card works on
	void DrawNadeList();

	// the Player list tab (playerlist.cpp): the cards' rows edit the picked player, its body draws their pattern and the list
	namespace playerlist
	{
		extern const char* const NOBODY[1]; // the Player dropdown's options until somebody is on the server
		extern players::Settings editing;   // the picked player's settings
		extern int      hasPick;            // 1 while somebody is picked: the cards only show then
		extern int      choice;             // the Player dropdown: who is picked, by place in the list
		extern Control* choiceRow;          // that row, set by defs.cpp, so its options can follow the list
		void Draw();
	}

	// Every frame after the menu draws: frees the preview's models and pictures when the page wasn't shown
	void ReleaseIdlePreviews();
}
