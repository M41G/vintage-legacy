#pragma once

namespace menu
{
	struct Control;
}

// The skin changer's menu side: the two rows defs.cpp lists, and the weapon grid under them.
namespace menu::skins
{
	// a dropdown's options until its real list exists (the game's item schema is read a moment after load)
	extern const char* const PLACEHOLDER[1];

	extern bool active; // the "Skin changer" toggle
	extern int  knife;  // the "Knife" dropdown: which knife model, 0 the default
	extern int  glove;  // the "Gloves" dropdown: which glove type, 0 the game's own

	// those dropdowns' rows, set by defs.cpp, so their options can be pointed at the lists once they are read
	extern Control* knifeRow;
	extern Control* gloveRow;

	// Every frame after the menu draws: copies what the editor shows into the item it is for, saves
	// vintage_skins.txt and asks the game to re-skin, once the values have been still for a moment.
	void Sync();

	// The Skins tab's body: a tile for each weapon with its picture and the skin it wears; clicking one opens its
	// editor (skin list, wear, pattern seed, StatTrak).
	void DrawGrid();
}
