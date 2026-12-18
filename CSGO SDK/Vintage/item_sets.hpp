#pragma once
// What the skin editor's title says about a finish: its grade and the collection it comes from, read out of
// scripts/items/items_game.txt. No game state is touched; Parse only reads the text it is given.

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace itemsets
{
	struct Sets
	{
		std::unordered_map<std::string, std::string> rarity; // paint kit code name ("so_olive") -> "common" .. "ancient"
		std::unordered_map<std::string, std::string> set;    // "[so_olive]weapon_ak47" -> "#CSGO_set_x", the collection's token
	};

	// The "paint_kits_rarity" and "item_sets" blocks, wherever they appear (the file repeats both).
	inline Sets Parse(std::string_view text)
	{
		Sets out;
		size_t at = 0;
		struct Token { std::string_view text; bool open = false, close = false; };
		const auto next = [&](Token& token) {
			for (;;) {
				while (at < text.size() && static_cast<unsigned char>(text[at]) <= ' ')
					++at;
				if (at + 1 < text.size() && text[at] == '/' && text[at + 1] == '/') {
					while (at < text.size() && text[at] != '\n')
						++at;
					continue;
				}
				break;
			}
			if (at >= text.size())
				return false;
			token = {};
			if (text[at] == '{' || text[at] == '}') {
				(text[at] == '{' ? token.open : token.close) = true;
				++at;
				return true;
			}
			if (text[at] == '"') {
				const size_t end = text.find('"', at + 1);
				if (end == std::string_view::npos)
					return false;
				token.text = text.substr(at + 1, end - at - 1);
				at = end + 1;
				return true;
			}
			const size_t start = at;
			while (at < text.size() && static_cast<unsigned char>(text[at]) > ' ' && text[at] != '{' && text[at] != '}' && text[at] != '"')
				++at;
			token.text = text.substr(start, at - start);
			return true;
		};

		std::vector<std::string_view> path;  // the keys of the blocks we are inside
		std::string_view setName;           // the "name" of the item set we are inside
		std::vector<std::string_view> items; // its items, named once the block closes (the name may come after them)
		const auto parentIs = [&](size_t up, std::string_view key) { return path.size() > up && path[path.size() - 1 - up] == key; };

		Token key, value;
		while (next(key)) {
			if (key.close) {
				if (path.size() >= 2 && path[path.size() - 2] == "item_sets") { // an item set ends
					for (const auto item : items)
						out.set[std::string(item)] = std::string(setName);
					items.clear();
					setName = {};
				}
				if (!path.empty())
					path.pop_back();
				continue;
			}
			if (key.open || !next(value)) // a stray brace, or the file ends on a key
				continue;
			if (value.open) {
				path.push_back(key.text);
				continue;
			}
			if (value.close) { // a key with no value: the block it was in closes
				if (!path.empty())
					path.pop_back();
				continue;
			}
			if (parentIs(0, "paint_kits_rarity"))
				out.rarity[std::string(key.text)] = std::string(value.text);
			else if (parentIs(1, "item_sets") && key.text == "name")
				setName = value.text;
			else if (parentIs(0, "items") && parentIs(2, "item_sets"))
				items.push_back(key.text);
		}
		return out;
	}

	struct Grade { const char* name; std::uint32_t color; }; // color: 0xAABBGGRR, as ImGui draws it

	// The grade a paint kit's rarity name stands for, as the game shows it
	inline Grade GradeOf(std::string_view rarity)
	{
		if (rarity == "common")    return { "Consumer Grade",   0xFFD9C3B0u };
		if (rarity == "uncommon")  return { "Industrial Grade", 0xFFD9985Eu };
		if (rarity == "rare")      return { "Mil-Spec",         0xFFFF694Bu };
		if (rarity == "mythical")  return { "Restricted",       0xFFFF4788u };
		if (rarity == "legendary") return { "Classified",       0xFFE62CD3u };
		if (rarity == "ancient")   return { "Covert",           0xFF4B4BEBu };
		if (rarity == "immortal")  return { "Contraband",       0xFF39AEE4u };
		return { "", 0 };
	}
}
