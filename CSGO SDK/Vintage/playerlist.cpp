// The Player list tab: defs.cpp lists the picked player's settings as cards, and the body here draws the pattern we
// learned for them and everyone on the server. Names are other players' text: only ever drawn, never an ImGui id, a
// format string or a card title (a config writes those).

#include "bindings.hpp"

#include "defs.h"
#include "style.h"
#include "fonts.h"
#include "menu.h"
#include "imgui.h"
#include "imgui_internal.h"
#include "controls/controls.h"

#include <cfloat>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace menu::playerlist
{
	using namespace menu::theme;

	const char* const NOBODY[1] = { "Nobody" };

	players::Settings editing;
	int      hasPick = 0;
	int      choice = 0;
	Control* choiceRow = nullptr;

	namespace
	{
		constexpr double REFRESH_SECONDS = 0.25; // List() and GetPattern() lock what the game thread uses
		constexpr double CONFIRM_SECONDS = 3.0;  // the nade Delete button's

		std::vector<players::Row> rows;
		std::vector<std::string>  names; // rows' names, fit to draw
		std::vector<const char*>  nameOptions;
		double nextRefresh = 0.0;

		uint64_t          picked = 0;  // Row::id; 0: nobody
		uint64_t          pending = 0; // picked last frame, taken over once the cards have finished with the old one
		players::Settings saved;       // `editing` as last loaded or written
		players::Pattern  pattern;
		double            clearArmedUntil = 0.0;

		char search[48] = "";

		ImVec2 TextSize(ImFont* font, const char* text)
		{
			return font->CalcTextSizeA(font->FontSize, FLT_MAX, 0.0f, text);
		}

		void Text(ImDrawList* drawList, ImFont* font, float x, float y, ImU32 color, const char* text)
		{
			drawList->AddText(font, font->FontSize, ImVec2(std::floor(x), std::floor(y)), color, text);
		}

		// what the item just drawn is for, boxed like the cards' (i) marks
		void Tooltip(const char* text)
		{
			ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Scaled(10.0f), Scaled(10.0f)));
			ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 1.0f);
			ImGui::PushStyleColor(ImGuiCol_PopupBg, POPUP_BG);
			ImGui::PushStyleColor(ImGuiCol_Border, POPUP_RING);
			ImGui::PushStyleColor(ImGuiCol_Text, TEXT_ON);
			ImGui::SetTooltip("%s", text);
			ImGui::PopStyleColor(3);
			ImGui::PopStyleVar(2);
		}

		// a name as one line: control characters (a line break) become spaces. ImGui draws broken UTF-8 as its fallback glyph
		std::string DisplayName(std::string name)
		{
			for (char& c : name)
				if (static_cast<unsigned char>(c) < ' ')
					c = ' ';
			return name.find_first_not_of(' ') == std::string::npos ? "(no name)" : name;
		}

		void SaveEdits()
		{
			if (!picked || editing == saved)
				return;
			players::SetSettings(picked, editing);
			saved = editing;
		}

		void Load(uint64_t id)
		{
			editing = {};
			players::GetSettings(id, editing);
			// where a value starts the first time its toggle goes on: 0 damage or no hitbox at all is never meant
			if (!editing.ownDamage && editing.minDamage == 0)
				editing.minDamage = 20;
			if (!editing.ownHitchance && editing.hitchance == 0)
				editing.hitchance = 50;
			if (!editing.ownHitboxes && editing.hitboxes == 0)
				editing.hitboxes = players::HitHead | players::HitChest | players::HitStomach | players::HitPelvis;
			saved = editing;
			picked = id;
			clearArmedUntil = 0.0;
		}

		void Refresh()
		{
			nextRefresh = ImGui::GetTime() + REFRESH_SECONDS;
			rows = players::List();
			names.clear();
			nameOptions.clear();
			hasPick = choice = 0;
			for (const players::Row& row : rows)
			{
				if (row.id == picked)
				{
					hasPick = 1;
					choice = static_cast<int>(names.size());
				}
				names.push_back(DisplayName(row.name));
			}
			for (const std::string& name : names) // after the last push_back: that one could move them
				nameOptions.push_back(name.c_str());
			choiceRow->options = nameOptions.empty() ? NOBODY : nameOptions.data();
			choiceRow->optionCount = nameOptions.empty() ? 1 : static_cast<int>(nameOptions.size());

			if (!hasPick)
				picked = 0; // they left
			pattern = {};
			if (picked)
				players::GetPattern(picked, pattern);
		}

		const char* ReferenceName(players::Reference reference)
		{
			switch (reference)
			{
			case players::Reference::Lby:        return "LBY";
			case players::Reference::AwayFromUs: return "Backwards";
			case players::Reference::SentYaw:    return "Fake";
			case players::Reference::Movement:   return "Movement";
			default:                             return "?";
			}
		}

		void DrawPatternTable()
		{
			const char* const STANCES[] = { "Standing", "Crouching", "Moving", "Fake-walking", "In air" };
			static_assert(IM_ARRAYSIZE(STANCES) == players::STANCE_COUNT);
			const char* const COLUMNS[] = { "Head", "Chest", "Stomach", "Arms", "Legs", "Missed" };

			ImDrawList*  drawList = ImGui::GetWindowDrawList();
			ImFont*      font     = Panel::GetFonts().monospace;
			const ImVec2 origin   = ImGui::GetCursorScreenPos();
			const float  width    = ImGui::CalcItemWidth();
			const float  height   = Scaled(24.0f);
			const float  gap      = Scaled(16.0f);
			const float  textDrop = (height - font->FontSize) * 0.5f;

			float right[IM_ARRAYSIZE(COLUMNS)]; // the numbers line up under their header's right edge
			float x = origin.x + TextSize(font, "Fake-walking").x;
			for (int column = 0; column < IM_ARRAYSIZE(COLUMNS); ++column)
			{
				const float headerWidth = TextSize(font, COLUMNS[column]).x;
				x += gap + headerWidth;
				right[column] = x;
				Text(drawList, font, x - headerWidth, origin.y + textDrop, TEXT_DIM, COLUMNS[column]);
			}
			const float angleX = x + gap * 1.5f;
			Text(drawList, font, angleX, origin.y + textDrop, TEXT_DIM, "Their angle");

			for (int stance = 0; stance < players::STANCE_COUNT; ++stance)
			{
				const players::StancePattern& learned = pattern.stance[stance];
				const float top  = origin.y + height * (stance + 1);
				const float edge = Scaled(layout.groupPadding);
				drawList->AddLine(ImVec2(origin.x - edge, std::floor(top)), ImVec2(origin.x + width + edge, std::floor(top)), ROW_RULE);
				Text(drawList, font, origin.x, top + textDrop, TEXT_LABEL, STANCES[stance]);

				const int counts[] = { learned.hits[1], learned.hits[2], learned.hits[3], learned.hits[4] + learned.hits[5],
					learned.hits[6] + learned.hits[7], learned.misses };
				static_assert(IM_ARRAYSIZE(counts) == IM_ARRAYSIZE(COLUMNS));
				for (int column = 0; column < IM_ARRAYSIZE(counts); ++column)
				{
					char number[12];
					std::snprintf(number, sizeof(number), "%d", counts[column]);
					Text(drawList, font, right[column] - TextSize(font, number).x, top + textDrop,
					     counts[column] ? TEXT_TITLE : TEXT_FAINT, number);
				}

				const players::Match match = players::FindMatch(learned);
				char angle[64];
				if (match.found)
					std::snprintf(angle, sizeof(angle), "%s %+d\xC2\xB0   %d of %d", ReferenceName(match.reference),
					              static_cast<int>(std::lround(match.offset)), match.agree, match.proofs);
				else
				{
					const int needed = players::HitsNeeded(learned);
					std::snprintf(angle, sizeof(angle), needed == 1 ? "%d more matching head hit" : "%d more head hits", needed);
				}
				Text(drawList, font, angleX, top + textDrop, match.found ? accent : TEXT_DIM, angle);
			}
			ImGui::Dummy(ImVec2(width, height * (players::STANCE_COUNT + 1)));
			if (ImGui::IsItemHovered() && ImGui::GetIO().MousePos.x >= angleX)
				Tooltip("Where their real head was when we hit it, measured from:\n"
				        "LBY: their lower body yaw\n"
				        "Backwards: facing straight away from you\n"
				        "Fake: the yaw they send\n"
				        "Movement: the way they move\n"
				        "\"4 of 5\": four of the last five head hits agree\n"
				        "\"2 more head hits\": what this stance still needs, if they agree\n"
				        "\"1 more matching\": one more where we hit their head before\n"
				        "A body hit counts too when the spot it hit leaves only one angle\n"
				        "It only goes down when we had to guess the angle:\n"
				        "not on bots, players with no fake, or an LBY flick");
		}

		// their best backtrack: our hits of our shots in each range, and the range that hits most
		void DrawBacktrackTable()
		{
			const char* const RANGES[] = { "Newest", "1-4 ticks", "5-8 ticks", "9+ ticks" };
			static_assert(IM_ARRAYSIZE(RANGES) == players::BACKTRACK_RANGES);

			ImDrawList*  drawList = ImGui::GetWindowDrawList();
			ImFont*      font     = Panel::GetFonts().monospace;
			const ImVec2 origin   = ImGui::GetCursorScreenPos();
			const float  width    = ImGui::CalcItemWidth();
			const float  height   = Scaled(24.0f);
			const float  gap      = Scaled(16.0f);
			const float  textDrop = (height - font->FontSize) * 0.5f;
			const float  edge     = Scaled(layout.groupPadding);
			const float  top      = origin.y + height;
			const int    best     = players::BestBacktrack(pattern.backtrack);

			drawList->AddLine(ImVec2(origin.x - edge, std::floor(top)), ImVec2(origin.x + width + edge, std::floor(top)), ROW_RULE);
			Text(drawList, font, origin.x, top + textDrop, TEXT_LABEL, "Backtrack");
			float x = origin.x + TextSize(font, "Fake-walking").x;
			for (int range = 0; range < players::BACKTRACK_RANGES; ++range)
			{
				const players::BacktrackShots& learned = pattern.backtrack.range[range];
				char score[24];
				std::snprintf(score, sizeof(score), "%d of %d", learned.Hits(), learned.shots);
				x += gap + TextSize(font, RANGES[range]).x;
				Text(drawList, font, x - TextSize(font, RANGES[range]).x, origin.y + textDrop, TEXT_DIM, RANGES[range]);
				Text(drawList, font, x - TextSize(font, score).x, top + textDrop,
				     range == best ? accent : learned.shots ? TEXT_TITLE : TEXT_FAINT, score);
			}
			x += gap * 1.5f;
			Text(drawList, font, x, origin.y + textDrop, TEXT_DIM, "Best backtrack");
			char result[24];
			if (best < 0)
				std::snprintf(result, sizeof(result), "%d more shots", players::BacktrackShotsNeeded(pattern.backtrack));
			else
				std::snprintf(result, sizeof(result), "%s", RANGES[best]);
			Text(drawList, font, x, top + textDrop, best < 0 ? TEXT_DIM : accent, result);

			ImGui::Dummy(ImVec2(width, height * 2.0f));
			if (ImGui::IsItemHovered())
				Tooltip("How often we hit them at each backtrack: how old the record we shot was.\n"
				        "Only shots where we had to guess the angle count, and spread or a wall\n"
				        "isn't held against it. The last 24 shots of each are kept.\n"
				        "\"Best\" needs 5 shots in at least two of them to compare.");
		}

		void DrawPatternCard()
		{
			BeginCard("PATTERN");
			DrawPatternTable();
			ImGui::Dummy(ImVec2(0.0f, Scaled(layout.controlGap)));
			DrawBacktrackTable();
			ImGui::Dummy(ImVec2(0.0f, Scaled(layout.controlGap)));

			// filled while it is on
			if (editing.matchPattern ? AccentButton("Match resolver to this pattern: on") : Button("Match resolver to this pattern: off"))
				editing.matchPattern = !editing.matchPattern;
			if (ImGui::IsItemHovered())
				Tooltip("The resolver starts from the angle in the table, in every stance that has one.\n"
				        "A stance needs 2 head shots that agree. Body shots, bots and players with no\n"
				        "fake only count in the table: they don't show where a fake hides the head.\n"
				        "Two misses in a row at the angle and the normal resolver takes over again.");

			ImGui::SameLine(0.0f, Scaled(5.0f));
			const bool armed = ImGui::GetTime() < clearArmedUntil;
			if (Button(armed ? "Click again to clear" : "Clear pattern"))
			{
				clearArmedUntil = armed ? 0.0 : ImGui::GetTime() + CONFIRM_SECONDS;
				if (armed)
				{
					players::ClearPattern(picked);
					nextRefresh = 0.0;
				}
			}
			if (editing.matchBacktrack ? AccentButton("Use their best backtrack: on") : Button("Use their best backtrack: off"))
				editing.matchBacktrack = !editing.matchBacktrack;
			if (ImGui::IsItemHovered())
				Tooltip("Shoots them at the backtrack that hits them most, when it reaches your minimum\n"
				        "damage. Until each one has 5 shots it tries the ones with the fewest first.\n"
				        "Running, LBY flicks and their own shots show the real angle: those records\n"
				        "still go first.");
			EndCard();
		}

		// a small tag at x; moves x past it
		void Tag(ImDrawList* drawList, float& x, float y, ImU32 color, const char* text)
		{
			ImFont*      font = Panel::GetFonts().monospace;
			const float  pad  = Scaled(5.0f);
			const ImVec2 min(std::floor(x), std::floor(y));
			const ImVec2 max(min.x + TextSize(font, text).x + pad * 2.0f, min.y + font->FontSize + Scaled(1.0f));
			drawList->AddRectFilled(min, max, (color & 0x00FFFFFFu) | (36u << 24), Scaled(4.0f));
			Text(drawList, font, min.x + pad, min.y, color, text);
			x = max.x + Scaled(4.0f);
		}

		// one player: a dot in their side's colour, the name, what they are and their tags under it, our counts at the right
		bool PlayerRow(ImDrawList* drawList, ImVec2 topLeft, float width, float height, const players::Row& row, const char* name)
		{
			const Fonts& fonts = Panel::GetFonts();
			const float  pad = Scaled(12.0f);
			const ImVec2 bottomRight(topLeft.x + width, topLeft.y + height);

			const char* idBytes = reinterpret_cast<const char*>(&row.id);
			ImGui::PushID(idBytes, idBytes + sizeof(row.id));
			ImGui::SetCursorScreenPos(topLeft);
			ImGui::InvisibleButton("##player", ImVec2(width, height));
			const float hover   = HoverFade(ImGui::GetItemID(), ImGui::IsItemHovered());
			const bool  clicked = ImGui::IsItemClicked();
			ImGui::PopID();

			const bool isPicked = row.id == picked;
			FramedRect(drawList, topLeft, bottomRight, Mix(CARD_BG, SELECTED_BG, isPicked ? 1.0f : hover), Mix(CARD_RING, accent, hover * 0.5f));
			if (isPicked) // on the card's own edge: FramedRect's ring sits a pixel outside it
				drawList->AddRect(topLeft, bottomRight, accent, Scaled(cardRadius));

			const ImU32 side = row.enemy ? IM_COL32(255, 110, 70, 255) : IM_COL32(110, 170, 255, 255);
			drawList->AddCircleFilled(ImVec2(topLeft.x + pad + Scaled(3.0f), (topLeft.y + bottomRight.y) * 0.5f), Scaled(4.0f),
			                          row.alive ? side : TEXT_FAINT, 16);

			char counts[64];
			std::snprintf(counts, sizeof(counts), "%d hit (%d head), %d missed", row.hits, row.headHits, row.misses);
			const float countsX = bottomRight.x - pad - TextSize(fonts.monospace, counts).x;
			const bool  any = row.hits || row.misses;
			Text(drawList, fonts.monospace, countsX, topLeft.y + (height - fonts.monospace->FontSize) * 0.5f, any ? TEXT_META : TEXT_FAINT, counts);

			const float textX  = topLeft.x + pad + Scaled(18.0f);
			const float nameY  = topLeft.y + (height - fonts.body->FontSize - fonts.monospace->FontSize - Scaled(2.0f)) * 0.5f;
			const float underY = nameY + fonts.body->FontSize + Scaled(2.0f);
			drawList->PushClipRect(topLeft, ImVec2(countsX - pad, bottomRight.y), true);
			Text(drawList, fonts.body, textX, nameY, row.alive ? Mix(TEXT_LABEL, TEXT_TITLE, hover) : TEXT_DIM, name);

			char kind[32];
			std::snprintf(kind, sizeof(kind), "%s%s%s", !row.playing ? "Spectator" : row.enemy ? "Enemy" : "Teammate", row.bot ? " bot" : "", row.alive ? "" : ", dead");
			Text(drawList, fonts.monospace, textX, underY, row.alive ? TEXT_DIM : TEXT_FAINT, kind);
			float tagX = textX + TextSize(fonts.monospace, kind).x + Scaled(8.0f);
			const players::Settings& set = row.settings;
			if (set.friendly)
				Tag(drawList, tagX, underY, IM_COL32(120, 210, 130, 255), "Friendly");
			if (set.priority)
				Tag(drawList, tagX, underY, IM_COL32(255, 155, 40, 255), "Priority");
			if (set.forceSafe || set.ownDamage || set.ownHitchance || set.ownHitboxes)
				Tag(drawList, tagX, underY, IM_COL32(200, 205, 220, 255), "Overrides");
			if (set.matchPattern)
				Tag(drawList, tagX, underY, accent, "Matching");
			drawList->PopClipRect();
			return clicked;
		}

		void DrawPlayers()
		{
			ImDrawList*  drawList = ImGui::GetWindowDrawList();
			const Fonts& fonts    = Panel::GetFonts();
			const ImVec2 origin   = ImGui::GetCursorScreenPos();
			const float  width    = ImGui::GetContentRegionAvail().x;
			const float  lineHeight = Scaled(24.0f); // the Nades list's search box

			Text(drawList, fonts.groupHeader, origin.x + Scaled(2.0f), origin.y + (lineHeight - fonts.groupHeader->FontSize) * 0.5f,
			     TEXT_CARD_TITLE, "ON THIS SERVER");
			const ImVec2 fieldMin(std::floor(origin.x + width * 0.5f), origin.y), fieldMax(origin.x + width, origin.y + lineHeight);
			FramedRect(drawList, fieldMin, fieldMax, SUNKEN_BG, INPUT_RING, Scaled(cardRadius));
			ImGui::SetCursorScreenPos(ImVec2(fieldMin.x + Scaled(6.0f), std::floor((fieldMin.y + fieldMax.y - ImGui::GetFontSize()) * 0.5f)));
			ImGui::PushItemWidth(fieldMax.x - fieldMin.x - Scaled(12.0f));
			ImGui::PushStyleColor(ImGuiCol_FrameBg, 0u);
			ImGui::PushStyleColor(ImGuiCol_Text, TEXT_VALUE);
			ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, 0.0f));
			ImGui::InputTextWithHint("##playerSearch", "Search", search, sizeof(search));
			ImGui::PopStyleVar();
			ImGui::PopStyleColor(2);
			ImGui::PopItemWidth();

			float       y = origin.y + lineHeight + Scaled(layout.controlGap);
			const float rowHeight = std::floor(fonts.body->FontSize + fonts.monospace->FontSize + Scaled(14.0f));
			bool        anyShown = false;
			for (size_t i = 0; i < rows.size(); ++i)
			{
				if (search[0] && !ImStristr(names[i].c_str(), nullptr, search, nullptr))
					continue;
				anyShown = true;
				if (PlayerRow(drawList, ImVec2(origin.x, y), width, rowHeight, rows[i], names[i].c_str()))
					pending = rows[i].id;
				y += rowHeight + Scaled(4.0f);
			}
			if (!anyShown)
			{
				Text(drawList, fonts.body, origin.x + Scaled(2.0f), y, TEXT_DIM, rows.empty() ? "Nobody here yet: join a server." : "No player by that name.");
				y += fonts.body->FontSize;
			}

			// the cursor ends under the list, on an item, so the page knows how far it scrolls
			ImGui::SetCursorScreenPos(ImVec2(origin.x, y));
			ImGui::Dummy(ImVec2(0.0f, 0.0f));
		}
	}

	void Draw()
	{
		// The cards above have drawn, so what they changed belongs to `picked`. A new pick waits a frame: a slider's typed
		// number lands the frame after the click that left its field, and must still go to the player it was typed for.
		SaveEdits();
		if (pending)
		{
			Load(pending);
			pending = 0;
			nextRefresh = 0.0;
		}
		else if (hasPick && rows[choice].id != picked) // the card's own Player dropdown
			pending = rows[choice].id;
		if (!pending && ImGui::GetTime() >= nextRefresh) // it would put the dropdown back
			Refresh();

		if (hasPick)
			DrawPatternCard();
		else
		{
			BeginCard("PLAYER");
			ImGui::PushStyleColor(ImGuiCol_Text, TEXT_DIM);
			ImGui::TextUnformatted("Pick a player below to set them up and see their anti-aim pattern.");
			ImGui::PopStyleColor();
			EndCard();
		}
		DrawPlayers();
	}
}
