#pragma once

struct ImDrawList;
struct ImVec2;

namespace menu
{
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

	// Every frame after the menu draws: frees the preview's models and pictures when the page wasn't shown
	void ReleaseIdlePreviews();
}
