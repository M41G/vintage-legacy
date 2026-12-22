// The Nades tab's body: every lineup of this map as a list; a click picks the one the LINEUP card above works on,
// "+ New lineup" switches that card to making a new one.

#include "bindings.hpp"

#include "style.h"
#include "fonts.h"
#include "menu.h"
#include "imgui.h"
#include "controls/controls.h"

#include "../Features/Visuals/NadeHelper.hpp"
#include "../Features/Visuals/NadeLineup.hpp"

#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

namespace menu
{
	using namespace menu::theme;

	namespace
	{
		// the chips, each kind with its glyph in the weapon icon font (GetWeaponIcon's letters in ESP.cpp)
		struct Filter { nade::Kind kind; const char* glyph; };
		const Filter FILTERS[] = {
			{ nade::Kind::None, "All" }, { nade::Kind::Smoke, "m" }, { nade::Kind::Flash, "k" },
			{ nade::Kind::Fire, "n" }, { nade::Kind::HE, "l" },
		};
		int  filter = 0;
		char search[48] = "";

		const char* Glyph(nade::Kind kind)
		{
			switch (kind)
			{
			case nade::Kind::HE:    return "l";
			case nade::Kind::Smoke: return "m";
			case nade::Kind::Fire:  return "n";
			case nade::Kind::Flash: return "k";
			default:                return "o";
			}
		}

		// the in-game spot tags' colours (KindColor in NadeHelper.cpp)
		ImU32 KindColor(nade::Kind kind)
		{
			switch (kind)
			{
			case nade::Kind::HE:    return IM_COL32(255, 110, 70, 255);
			case nade::Kind::Smoke: return IM_COL32(200, 205, 220, 255);
			case nade::Kind::Fire:  return IM_COL32(255, 155, 40, 255);
			case nade::Kind::Flash: return IM_COL32(255, 240, 130, 255);
			default:                return IM_COL32(180, 180, 180, 255);
			}
		}

		bool ContainsNoCase(const std::string& text, const char* part)
		{
			const size_t length = std::strlen(part);
			for (size_t at = 0; at + length <= text.size(); ++at)
				if (_strnicmp(text.c_str() + at, part, length) == 0)
					return true;
			return length == 0;
		}

		ImVec2 TextSize(ImFont* font, const char* text)
		{
			return font->CalcTextSizeA(font->FontSize, FLT_MAX, 0.0f, text);
		}

		// a filter chip: the kind's icon (or "All") and its count, button-shaped; true when clicked
		bool Chip(ImDrawList* drawList, ImVec2 at, ImFont* labelFont, const char* label, ImU32 labelColor, int count, bool on, float& width)
		{
			const Fonts& fonts = Panel::GetFonts();
			const float  height = Scaled(24.0f), pad = Scaled(8.0f), gap = Scaled(5.0f); // Button's height
			char number[12];
			std::snprintf(number, sizeof(number), "%d", count);
			const ImVec2 labelSize = TextSize(labelFont, label), numberSize = TextSize(fonts.monospace, number);
			width = std::floor(pad + labelSize.x + gap + numberSize.x + pad);

			ImGui::SetCursorScreenPos(at);
			ImGui::InvisibleButton(label, ImVec2(width, height));
			const float  hover = HoverFade(ImGui::GetItemID(), ImGui::IsItemHovered());
			const ImVec2 max(at.x + width, at.y + height);
			FramedRect(drawList, at, max, on ? SELECTED_BG : Mix(BUTTON_FACE, BUTTON_FACE_HOVER, hover), BUTTON_RING, Scaled(buttonRadius));
			if (on)
				drawList->AddRect(at, max, accent, Scaled(buttonRadius));
			drawList->AddText(labelFont, labelFont->FontSize, ImVec2(at.x + pad, std::floor(at.y + (height - labelSize.y) * 0.5f)), labelColor, label);
			drawList->AddText(fonts.monospace, fonts.monospace->FontSize,
			                  ImVec2(at.x + pad + labelSize.x + gap, std::floor(at.y + (height - numberSize.y) * 0.5f)),
			                  on ? TEXT_TITLE : TEXT_DIM, number);
			return ImGui::IsItemClicked();
		}

		// one list row: an icon in its colour, a title and a dim line under it; true when clicked
		bool Row(ImDrawList* drawList, ImVec2 topLeft, float width, float height, int id, ImFont* iconFont, const char* icon,
		         ImU32 iconColor, const char* title, const char* detail, bool picked)
		{
			const Fonts& fonts = Panel::GetFonts();
			const float  pad = Scaled(10.0f), iconWidth = Scaled(26.0f);
			const ImVec2 bottomRight(topLeft.x + width, topLeft.y + height);

			ImGui::PushID(id);
			ImGui::SetCursorScreenPos(topLeft);
			ImGui::InvisibleButton("##lineup", ImVec2(width, height));
			const float hover   = HoverFade(ImGui::GetItemID(), ImGui::IsItemHovered());
			const bool  clicked = ImGui::IsItemClicked();
			ImGui::PopID();

			FramedRect(drawList, topLeft, bottomRight, Mix(CARD_BG, SELECTED_BG, picked ? 1.0f : hover), Mix(CARD_RING, accent, hover * 0.5f));
			if (picked) // on the card's own edge: FramedRect's ring sits a pixel outside it
				drawList->AddRect(topLeft, bottomRight, accent, Scaled(cardRadius));

			const ImVec2 iconSize = TextSize(iconFont, icon);
			drawList->AddText(iconFont, iconFont->FontSize,
			                  ImVec2(std::floor(topLeft.x + pad + (iconWidth - iconSize.x) * 0.5f), std::floor(topLeft.y + (height - iconSize.y) * 0.5f)),
			                  iconColor, icon);

			const float textX = topLeft.x + pad + iconWidth + Scaled(8.0f);
			const float lines = fonts.body->FontSize + (detail ? fonts.monospace->FontSize + Scaled(2.0f) : 0.0f);
			const float titleY = std::floor(topLeft.y + (height - lines) * 0.5f);
			drawList->PushClipRect(ImVec2(textX, topLeft.y), ImVec2(bottomRight.x - pad, bottomRight.y), true);
			drawList->AddText(fonts.body, fonts.body->FontSize, ImVec2(textX, titleY), Mix(TEXT_LABEL, TEXT_TITLE, hover), title);
			if (detail)
				drawList->AddText(fonts.monospace, fonts.monospace->FontSize, ImVec2(textX, std::floor(titleY + fonts.body->FontSize + Scaled(2.0f))),
				                  TEXT_DIM, detail);
			drawList->PopClipRect();
			return clicked;
		}
	}

	void DrawNadeList()
	{
		const nade::List list     = nade::GetList();
		ImDrawList*      drawList = ImGui::GetWindowDrawList();
		const Fonts&     fonts    = Panel::GetFonts();
		const ImVec2     origin   = ImGui::GetCursorScreenPos();
		const float      width    = ImGui::GetContentRegionAvail().x;
		const float      lineHeight = Scaled(24.0f); // Button's height, the chips' and the search box's
		const float      gap      = Scaled(5.0f);

		// the header: the title, and the map-wide buttons at its right
		drawList->AddText(fonts.groupHeader, fonts.groupHeader->FontSize,
		                  ImVec2(std::floor(origin.x + Scaled(2.0f)), std::floor(origin.y + (lineHeight - fonts.groupHeader->FontSize) * 0.5f)),
		                  TEXT_CARD_TITLE, "LINEUPS");
		struct { const char* label; void (*action)(); } buttons[] = {
			{ "Import v3_helper.data", nade::ImportHelper }, { "Copy all on this map", nade::CopyAll }, { "Paste lineups", nade::PasteLineups },
		};
		float buttonsWidth = -gap;
		for (const auto& button : buttons)
			buttonsWidth += TextSize(fonts.tabLabel, button.label).x + Scaled(24.0f) + gap; // Button's own sizing
		float x = origin.x + width - buttonsWidth;
		for (const auto& button : buttons)
		{
			ImGui::SetCursorScreenPos(ImVec2(x, origin.y));
			if (Button(button.label))
				button.action();
			if (button.action == nade::PasteLineups && ImGui::IsItemHovered())
				ImGui::SetTooltip("Vintage's own JSON (Copy, Copy all) or the gamesense helper's, one lineup or a list");
			x = ImGui::GetItemRectMax().x + gap;
		}

		// the chips, then the search box filling the rest of the line
		float y = origin.y + lineHeight + Scaled(layout.controlGap);
		x = origin.x;
		for (int i = 0; i < IM_ARRAYSIZE(FILTERS); ++i)
		{
			int count = 0;
			for (const nade::ListRow& row : list.rows)
				count += FILTERS[i].kind == nade::Kind::None || row.kind == FILTERS[i].kind;
			const bool all = FILTERS[i].kind == nade::Kind::None;
			float chipWidth = 0.0f;
			if (Chip(drawList, ImVec2(x, y), all ? fonts.tabLabel : fonts.weaponIcons, FILTERS[i].glyph,
			         all ? TEXT_LABEL : KindColor(FILTERS[i].kind), count, i == filter, chipWidth))
				filter = i;
			x += chipWidth + gap;
		}
		const ImVec2 fieldMin(x + gap, y), fieldMax(origin.x + width, y + lineHeight);
		FramedRect(drawList, fieldMin, fieldMax, SUNKEN_BG, INPUT_RING, Scaled(cardRadius));
		ImGui::SetCursorScreenPos(ImVec2(fieldMin.x + Scaled(6.0f), std::floor((fieldMin.y + fieldMax.y - ImGui::GetFontSize()) * 0.5f)));
		ImGui::PushItemWidth(fieldMax.x - fieldMin.x - Scaled(12.0f));
		ImGui::PushStyleColor(ImGuiCol_FrameBg, 0u);
		ImGui::PushStyleColor(ImGuiCol_Text, TEXT_VALUE);
		ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, 0.0f));
		ImGui::InputTextWithHint("##nadeSearch", "Search", search, sizeof(search));
		ImGui::PopStyleVar();
		ImGui::PopStyleColor(2);
		ImGui::PopItemWidth();
		y += lineHeight + Scaled(layout.controlGap);

		// "+ New lineup", then every lineup the chips and search let through
		const float rowHeight = std::floor(fonts.body->FontSize + fonts.monospace->FontSize + Scaled(14.0f));
		if (Row(drawList, ImVec2(origin.x, y), width, rowHeight, -1, fonts.tabLabel, "+", accent, "New lineup", nullptr, list.editing < 0))
			nade::Pick(nade::NEW_LINEUP, list.generation);
		y += rowHeight + Scaled(4.0f);
		for (int i = 0; i < static_cast<int>(list.rows.size()); ++i)
		{
			const nade::ListRow& row = list.rows[i];
			if ((FILTERS[filter].kind != nade::Kind::None && row.kind != FILTERS[filter].kind) || !ContainsNoCase(row.title, search))
				continue;
			if (Row(drawList, ImVec2(origin.x, y), width, rowHeight, i, fonts.weaponIcons, Glyph(row.kind), KindColor(row.kind),
			        row.title.c_str(), row.style.c_str(), i == list.editing)
				&& !ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) // its second press would let go of the row again
				nade::Pick(i, list.generation);
			y += rowHeight + Scaled(4.0f);
		}

		// the cursor ends under the list, on an item, so the page knows how far it scrolls
		ImGui::SetCursorScreenPos(ImVec2(origin.x, y));
		ImGui::Dummy(ImVec2(0.0f, 0.0f));
	}
}
