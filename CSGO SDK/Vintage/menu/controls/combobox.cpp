#include "controls.h"
#include "../style.h"
#include "../menu.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

/*
 * Both dropdowns. Dropdown drives an int index, MultiSelect drives the same int
 * slot as a bitmask. The two are near-parallel on purpose: they share the row
 * shape, the 62%-of-width button, the popup placement and the rounded first and
 * last option rows, and differ only in what the closed button says and whether
 * a pick closes the popup.
 *
 * Owns the bitmask convention: bit N is options[N], which is what lets
 * Settings::screenPanels, config.cpp and hotkeys.cpp all treat a MultiSelect
 * control as an ordinary int. Owns the summary rule on the closed button
 * (None, "All", or the chosen names in order, cut with "..." where the button
 * runs out of room).
 *
 * Both restore the layout cursor to the row's bottom-left before returning, so
 * Panel::DrawContent's GetCursorScreenPos gives it a row rectangle of the right
 * height for the right-click hotkey editor and the bound-row marker bar.
 *
 * Not here: no scrolling for long lists, no search, no per-option disable, and
 * no "nothing selected" state for Dropdown. Nothing caps `optionCount` at the
 * 31 bits an int can carry for MultiSelect either.
 */
namespace menu
{
    using namespace menu::theme;

    namespace
    {
        /* The text cut to `width` pixels, ending in "..." when it had to be cut. */
        std::string FitText(const std::string& text, float width)
        {
            if (ImGui::CalcTextSize(text.c_str()).x <= width)
                return text;
            const float ellipsis = ImGui::CalcTextSize("...").x;
            std::string cut = text;
            while (!cut.empty() && ImGui::CalcTextSize(cut.c_str()).x + ellipsis > width)
                cut.pop_back();
            while (!cut.empty() && (cut.back() == ' ' || cut.back() == ','))
                cut.pop_back();
            return cut + "...";
        }
    }

    // `glyphs`, when given, is one weapon icon font glyph per option: drawn before each name (the weapon type)
    bool Dropdown(const char* label, int* selectedIndex, const char* const options[],
                  int optionCount, const char* glyphs)
    {
        ImFont* const iconFont  = glyphs ? Panel::GetFonts().weaponIcons : nullptr;
        const float   iconRoom  = glyphs ? Scaled(46.0f) : 0.0f; // the icon's slot before the name, gap included
        // one size for every glyph, the size at which the widest (a rifle) fills the slot, so a pistol stays a
        // pistol's size beside it
        const float   slotWidth = iconRoom - Scaled(8.0f);
        float         iconSize  = 0.0f;
        if (glyphs)
        {
            float widest = 1.0f;
            for (int i = 0; i < optionCount; ++i)
            {
                const char glyph[2] = { glyphs[i], 0 };
                widest = (std::max)(widest, iconFont->CalcTextSizeA(iconFont->FontSize, FLT_MAX, 0.0f, glyph).x);
            }
            iconSize = iconFont->FontSize * slotWidth / widest;
        }
        const auto    drawIcon  = [&](ImDrawList* list, float left, float centreY, int index, ImU32 color) {
            const char   glyph[2] = { glyphs[index], 0 };
            const float  size = iconSize;
            const ImVec2 extent = iconFont->CalcTextSizeA(size, FLT_MAX, 0.0f, glyph);
            list->AddText(iconFont, size, ImVec2(std::floor(left + (slotWidth - extent.x) * 0.5f), std::floor(centreY - extent.y * 0.5f)),
                          color, glyph);
        };
        ImDrawList*  drawList    = ImGui::GetWindowDrawList();
        const float  rowWidth    = ImGui::CalcItemWidth();
        const ImVec2 rowOrigin   = ImGui::GetCursorScreenPos();
        const float  rowHeight   = Scaled(layout.rowHeight);
        // half the row, the column every control lines up on; narrower when a long label needs the room
        const float  labelRoom   = rowWidth - ImGui::CalcTextSize(label, nullptr, true).x - Scaled(14.0f);
        float        buttonWidth = labelRoom < rowWidth * 0.5f ? (labelRoom > Scaled(90.0f) ? labelRoom : Scaled(90.0f)) : rowWidth * 0.5f;
        if (glyphs) // room for the icon beside the name, and a clear gap after the label
            buttonWidth = (std::min)((std::max)(rowWidth * 0.6f, Scaled(170.0f)), labelRoom);

        drawList->AddText(
            ImVec2(rowOrigin.x, rowOrigin.y + (rowHeight - ImGui::GetFontSize()) * 0.5f),
            TEXT_LABEL, label);

        const ImVec2 buttonTopLeft = ImVec2(rowOrigin.x + rowWidth - buttonWidth,
                                            rowOrigin.y + Scaled(3.0f));
        const ImVec2 buttonBottomRight = ImVec2(rowOrigin.x + rowWidth,
                                                buttonTopLeft.y + rowHeight - Scaled(6.0f));

        /*
         * The hit rect is only the button, not the whole row, so the label is
         * not a click target here the way it is on a Checkbox.
         */
        ImGui::SetCursorScreenPos(buttonTopLeft);
        ImGui::InvisibleButton(label, ImVec2(buttonWidth,
                                             buttonBottomRight.y - buttonTopLeft.y));

        /*
         * Hashed against the live ImGui id stack, which BeginCard has already
         * pushed the card title onto, so two identical labels in different
         * cards are fine and two in the same card open each other's popup.
         *
         * `popupId` is a fixed 64-byte buffer on the stack, not a growable
         * string, and snprintf truncates rather than reallocating. A label past
         * about 56 characters therefore gets cut, and two long labels sharing a
         * prefix collapse into that same collision.
         */
        char popupId[64];
        std::snprintf(popupId, sizeof(popupId), "##combo_%s", label);
        if (ImGui::IsItemClicked())
            ImGui::OpenPopup(popupId);

        /*
         * Read after OpenPopup so the button shows its open face on the click
         * frame instead of catching up on the next one.
         */
        const bool popupOpen = ImGui::IsPopupOpen(popupId);
        FramedRect(drawList, buttonTopLeft, buttonBottomRight,
                   popupOpen ? HOVER_BG : SUNKEN_BG, INPUT_RING, Scaled(buttonRadius));

        /*
         * Clipped 16px short of the right edge so a long option name is cut off
         * rather than running under the arrow.
         *
         * `*selectedIndex` reaches through the caller's pointer to read their
         * int, and indexing `options` with it is raw pointer arithmetic: an
         * out-of-range value reads whatever memory sits past the array instead
         * of throwing.
         */
        ImGui::PushClipRect(buttonTopLeft, ImVec2(buttonBottomRight.x - Scaled(26.0f),
                                                  buttonBottomRight.y), true);
        if (glyphs)
            drawIcon(drawList, buttonTopLeft.x + Scaled(8.0f), (buttonTopLeft.y + buttonBottomRight.y) * 0.5f, *selectedIndex, TEXT_STRONG);
        drawList->AddText(
            ImVec2(buttonTopLeft.x + Scaled(12.0f) + iconRoom,
                   buttonTopLeft.y + ((buttonBottomRight.y - buttonTopLeft.y) -
                                      ImGui::GetFontSize()) * 0.5f),
            TEXT_STRONG, FitText(options[*selectedIndex], buttonBottomRight.x - buttonTopLeft.x - Scaled(28.0f) - iconRoom).c_str());
        ImGui::PopClipRect();

        const float arrowCenterX = buttonBottomRight.x - Scaled(15.0f);
        const float arrowCenterY = (buttonTopLeft.y + buttonBottomRight.y) * 0.5f;
        const ImVec2 chevron[] = { ImVec2(arrowCenterX - Scaled(4.5f), arrowCenterY - Scaled(2.0f)),
                                   ImVec2(arrowCenterX, arrowCenterY + Scaled(2.5f)),
                                   ImVec2(arrowCenterX + Scaled(4.5f), arrowCenterY - Scaled(2.0f)) };
        drawList->AddPolyline(chevron, 3, ARROW, ImDrawFlags_None, Scaled(1.6f));

        /*
         * Back to the row's bottom-left, undoing the move up to the button. The
         * caller measures the row from here: leave the cursor parked beside the
         * button and the rectangle Panel::DrawContent builds is the wrong
         * height, so right-clicking the row stops opening its hotkey editor and
         * the marker bar runs off the card.
         */
        ImGui::SetCursorScreenPos(ImVec2(rowOrigin.x, rowOrigin.y + rowHeight));

        bool changed = false;

        /*
         * Anchored to the button, with a floor under the width: a popup
         * narrower than its options would clip every name it lists.
         */
        ImGui::SetNextWindowPos(ImVec2(buttonTopLeft.x, buttonBottomRight.y + Scaled(2.0f)));
        const float popupWidth = buttonWidth > Scaled(130.0f) ? buttonWidth : Scaled(130.0f);
        ImGui::SetNextWindowSize(ImVec2(popupWidth, 0.0f));
        if (ImGui::BeginPopup(popupId))
        {
            ImDrawList*  popupDrawList = ImGui::GetWindowDrawList();
            const ImVec2 popupTopLeft  = ImGui::GetWindowPos();
            const ImVec2 popupBottomRight = ImVec2(popupTopLeft.x + ImGui::GetWindowSize().x,
                                                   popupTopLeft.y + ImGui::GetWindowSize().y);
            FramedRect(popupDrawList, popupTopLeft, popupBottomRight, 0, POPUP_RING);

            for (int i = 0; i < optionCount; ++i)
            {
                const bool   selected     = (i == *selectedIndex);
                const ImVec2 optionOrigin = ImGui::GetCursorScreenPos();
                const float  optionWidth  = ImGui::GetContentRegionAvail().x;
                const float  optionHeight = Scaled(glyphs ? 28.0f : 20.0f);

                ImGui::PushID(i);
                ImGui::InvisibleButton("##opt", ImVec2(optionWidth, optionHeight));

                /*
                 * The PushID(i) above is what makes these ids distinct: every
                 * row submits the same "##opt" label, so without it all of them
                 * would hash to one id, share one ramp, and hovering any row
                 * would light the whole list at once.
                 */
                const float hoverAmount =
                    HoverFade(ImGui::GetItemID(), ImGui::IsItemHovered());

                if (ImGui::IsItemClicked())
                {
                    changed        = (*selectedIndex != i);
                    *selectedIndex = i;
                    ImGui::CloseCurrentPopup();
                }

                /*
                 * WindowPadding is zero, so the first and last rows sit on the
                 * popup corners and must follow its 2px radius.
                 */
                const ImDrawFlags cornerFlags =
                    (i == 0)                 ? ImDrawFlags_RoundCornersTop
                    : (i == optionCount - 1) ? ImDrawFlags_RoundCornersBottom
                                             : ImDrawFlags_RoundCornersNone;

                /*
                 * One fill where there used to be a hovered branch and a
                 * selected branch, so the selected row crossfades to the hover
                 * face instead of swapping to it.
                 *
                 * An unselected row rests at HOVER_BG with the alpha taken out,
                 * because its resting state is "nothing drawn" and the honest
                 * fade from nothing is that same colour arriving. Resting it at
                 * a transparent black instead would drag the middle of the ramp
                 * toward black and the row would darken before it lit, which is
                 * the trap RULE_FADE documents in style.h. AddRectFilled
                 * discards a fully transparent colour, so an unhovered row
                 * still costs nothing.
                 */
                const ImU32 restingFill =
                    selected ? Hex(0x1E1E25) : (HOVER_BG & 0x00FFFFFFu);
                popupDrawList->AddRectFilled(
                    optionOrigin,
                    ImVec2(optionOrigin.x + optionWidth, optionOrigin.y + optionHeight),
                    Mix(restingFill, HOVER_BG, hoverAmount), Scaled(cardRadius), cornerFlags);

                /*
                 * Every option but the last gets a rule under it. The last one
                 * is skipped so no hairline sits across the popup's rounded
                 * bottom edge.
                 */
                if (i < optionCount - 1)
                    popupDrawList->AddLine(
                        ImVec2(optionOrigin.x, optionOrigin.y + optionHeight),
                        ImVec2(optionOrigin.x + optionWidth, optionOrigin.y + optionHeight),
                        Hex(0x1E1E23));

                const ImVec2 dotTopLeft = ImVec2(optionOrigin.x + Scaled(8.0f),
                                                 optionOrigin.y +
                                                     (optionHeight - Scaled(5.0f)) * 0.5f);
                // a weapon list shows each weapon's icon where the others show a dot, in the accent when picked
                if (glyphs)
                    drawIcon(popupDrawList, optionOrigin.x + Scaled(4.0f), optionOrigin.y + optionHeight * 0.5f, i,
                             selected ? accent : TEXT_GROUP);
                else
                    popupDrawList->AddRectFilled(
                        dotTopLeft, ImVec2(dotTopLeft.x + Scaled(5.0f), dotTopLeft.y + Scaled(5.0f)),
                        selected ? accent : TEXT_FAINT);
                popupDrawList->AddText(
                    ImVec2(dotTopLeft.x + Scaled(12.0f) + (glyphs ? iconRoom - Scaled(8.0f) : 0.0f),
                           optionOrigin.y + (optionHeight - ImGui::GetFontSize()) * 0.5f),
                    selected ? Hex(0xFFFFFF) : TEXT_GROUP, options[i]);
                ImGui::PopID();
            }
            ImGui::EndPopup();
        }
        return changed;
    }

    bool MultiSelect(const char* label, int* mask, const char* const options[],
                     int optionCount)
    {
        ImDrawList*  drawList    = ImGui::GetWindowDrawList();
        const float  rowWidth    = ImGui::CalcItemWidth();
        const ImVec2 rowOrigin   = ImGui::GetCursorScreenPos();
        const float  rowHeight   = Scaled(layout.rowHeight);
        // half the row, the column every control lines up on; narrower when a long label needs the room
        const float  labelRoom   = rowWidth - ImGui::CalcTextSize(label, nullptr, true).x - Scaled(14.0f);
        const float  buttonWidth = labelRoom < rowWidth * 0.5f ? (labelRoom > Scaled(90.0f) ? labelRoom : Scaled(90.0f)) : rowWidth * 0.5f;

        drawList->AddText(
            ImVec2(rowOrigin.x, rowOrigin.y + (rowHeight - ImGui::GetFontSize()) * 0.5f),
            TEXT_LABEL, label);

        const ImVec2 buttonTopLeft(rowOrigin.x + rowWidth - buttonWidth,
                                   rowOrigin.y + Scaled(3.0f));
        const ImVec2 buttonBottomRight(rowOrigin.x + rowWidth,
                                       buttonTopLeft.y + rowHeight - Scaled(6.0f));

        ImGui::SetCursorScreenPos(buttonTopLeft);
        ImGui::InvisibleButton(label, ImVec2(buttonWidth,
                                             buttonBottomRight.y - buttonTopLeft.y));

        /*
         * Distinct prefix from Dropdown's, so a Dropdown and a MultiSelect that
         * happen to share a label in one card do not open each other.
         */
        char popupId[64];
        std::snprintf(popupId, sizeof(popupId), "##multi_%s", label);
        if (ImGui::IsItemClicked())
            ImGui::OpenPopup(popupId);

        const bool popupOpen = ImGui::IsPopupOpen(popupId);
        FramedRect(drawList, buttonTopLeft, buttonBottomRight,
                   popupOpen ? HOVER_BG : SUNKEN_BG, INPUT_RING, Scaled(buttonRadius));

        /*
         * Summarise rather than list: one name if that is all there is, a count
         * beyond that, since the button is far too narrow for three names.
         *
         * Bit N is options[N]. This is the same int slot Dropdown would fill
         * with an index, so the value only makes sense read as a mask: 0b01011
         * is three options chosen, not option 11.
         */
        int chosenCount = 0;
        for (int i = 0; i < optionCount; ++i)
            if (*mask & (1 << i))
                ++chosenCount;

        std::string summary;
        if (chosenCount == 0)
            summary = "None";
        else if (chosenCount == optionCount && optionCount > 1)
            summary = "All";
        else
            for (int i = 0; i < optionCount; ++i)
                if (*mask & (1 << i))
                    summary += (summary.empty() ? "" : ", ") + std::string(options[i]);
        summary = FitText(summary, buttonBottomRight.x - buttonTopLeft.x - Scaled(28.0f));

        ImGui::PushClipRect(buttonTopLeft, ImVec2(buttonBottomRight.x - Scaled(26.0f),
                                                  buttonBottomRight.y), true);
        drawList->AddText(
            ImVec2(buttonTopLeft.x + Scaled(12.0f),
                   buttonTopLeft.y + ((buttonBottomRight.y - buttonTopLeft.y) -
                                      ImGui::GetFontSize()) * 0.5f),
            chosenCount ? TEXT_STRONG : TEXT_OFF, summary.c_str());
        ImGui::PopClipRect();

        const float arrowCenterX = buttonBottomRight.x - Scaled(15.0f);
        const float arrowCenterY = (buttonTopLeft.y + buttonBottomRight.y) * 0.5f;
        const ImVec2 chevron[] = { ImVec2(arrowCenterX - Scaled(4.5f), arrowCenterY - Scaled(2.0f)),
                                   ImVec2(arrowCenterX, arrowCenterY + Scaled(2.5f)),
                                   ImVec2(arrowCenterX + Scaled(4.5f), arrowCenterY - Scaled(2.0f)) };
        drawList->AddPolyline(chevron, 3, ARROW, ImDrawFlags_None, Scaled(1.6f));

        /* Row bottom-left again, for the same reason as in Dropdown above. */
        ImGui::SetCursorScreenPos(ImVec2(rowOrigin.x, rowOrigin.y + rowHeight));

        bool changed = false;

        /*
         * Wider floor than Dropdown's: these rows carry a checkbox as well as a
         * name, so 130 would crowd the two together.
         */
        ImGui::SetNextWindowPos(ImVec2(buttonTopLeft.x, buttonBottomRight.y + Scaled(2.0f)));
        const float popupWidth = buttonWidth > Scaled(150.0f) ? buttonWidth : Scaled(150.0f);
        ImGui::SetNextWindowSize(ImVec2(popupWidth, 0.0f));
        if (ImGui::BeginPopup(popupId))
        {
            ImDrawList*  popupDrawList = ImGui::GetWindowDrawList();
            const ImVec2 popupTopLeft  = ImGui::GetWindowPos();
            const ImVec2 popupBottomRight(popupTopLeft.x + ImGui::GetWindowSize().x,
                                          popupTopLeft.y + ImGui::GetWindowSize().y);
            FramedRect(popupDrawList, popupTopLeft, popupBottomRight, 0, POPUP_RING);

            for (int i = 0; i < optionCount; ++i)
            {
                const bool   selected     = (*mask & (1 << i)) != 0;
                const ImVec2 optionOrigin = ImGui::GetCursorScreenPos();
                const float  optionWidth  = ImGui::GetContentRegionAvail().x;
                const float  optionHeight = Scaled(20.0f);

                ImGui::PushID(i);
                ImGui::InvisibleButton("##opt", ImVec2(optionWidth, optionHeight));

                /* Distinct per row only because of the PushID(i): see Dropdown. */
                const float hoverAmount =
                    HoverFade(ImGui::GetItemID(), ImGui::IsItemHovered());

                if (ImGui::IsItemClicked())
                {
                    /*
                     * No CloseCurrentPopup, unlike Dropdown: picking several is
                     * the whole point, and closing on each pick would make
                     * choosing three options three round trips through the
                     * button.
                     */
                    *mask ^= (1 << i);
                    changed = true;
                }

                const ImDrawFlags cornerFlags =
                    (i == 0)                 ? ImDrawFlags_RoundCornersTop
                    : (i == optionCount - 1) ? ImDrawFlags_RoundCornersBottom
                                             : ImDrawFlags_RoundCornersNone;

                /*
                 * Alpha-ramped HOVER_BG rather than the old all-or-nothing
                 * fill. There is no selected face to blend from here: a chosen
                 * option shows as a filled tick box below, so the resting state
                 * really is nothing drawn. See Dropdown for why the resting
                 * colour is this colour made transparent and not a black one.
                 */
                popupDrawList->AddRectFilled(
                    optionOrigin,
                    ImVec2(optionOrigin.x + optionWidth, optionOrigin.y + optionHeight),
                    Mix(HOVER_BG & 0x00FFFFFFu, HOVER_BG, hoverAmount), Scaled(cardRadius),
                    cornerFlags);

                /*
                 * A small square that fills in, so the row reads as a checklist
                 * rather than a list where several happen to be highlighted.
                 */
                const float  boxSize = Scaled(9.0f);
                const ImVec2 boxTopLeft(optionOrigin.x + Scaled(8.0f),
                                        optionOrigin.y + (optionHeight - boxSize) * 0.5f);
                FramedRect(popupDrawList, boxTopLeft,
                           ImVec2(boxTopLeft.x + boxSize, boxTopLeft.y + boxSize),
                           selected ? accent : SUNKEN_BG,
                           selected ? activeRing : INPUT_RING, Scaled(buttonRadius));
                if (selected)
                {
                    const float tickInset = Scaled(2.0f);
                    popupDrawList->AddLine(
                        ImVec2(boxTopLeft.x + tickInset, boxTopLeft.y + tickInset),
                        ImVec2(boxTopLeft.x + boxSize - tickInset,
                               boxTopLeft.y + boxSize - tickInset),
                        TEXT_ON_ACCENT, Scaled(1.4f));
                    popupDrawList->AddLine(
                        ImVec2(boxTopLeft.x + boxSize - tickInset, boxTopLeft.y + tickInset),
                        ImVec2(boxTopLeft.x + tickInset, boxTopLeft.y + boxSize - tickInset),
                        TEXT_ON_ACCENT, Scaled(1.4f));
                }

                popupDrawList->AddText(
                    ImVec2(boxTopLeft.x + boxSize + Scaled(8.0f),
                           optionOrigin.y + (optionHeight - ImGui::GetFontSize()) * 0.5f),
                    selected ? TEXT_ON : TEXT_GROUP, options[i]);
                if (i < optionCount - 1)
                    popupDrawList->AddLine(
                        ImVec2(optionOrigin.x, optionOrigin.y + optionHeight),
                        ImVec2(optionOrigin.x + optionWidth, optionOrigin.y + optionHeight),
                        Hex(0x1E1E23));
                ImGui::PopID();
            }
            ImGui::EndPopup();
        }
        return changed;
    }

    bool IconPicker(const char* label, int* selectedIndex, const char* const options[],
                    const char* glyphs, int optionCount)
    {
        constexpr int COLUMNS = 5;
        const int     rows        = (optionCount + COLUMNS - 1) / COLUMNS;
        const ImVec2  origin      = ImGui::GetCursorScreenPos();
        const float   cellWidth   = ImGui::CalcItemWidth() / COLUMNS;
        const float   cellHeight  = Scaled(34.0f);
        const float   inset       = Scaled(2.0f);
        const float   padding     = Scaled(10.0f);
        const float   rounding    = ImGui::GetStyle().FrameRounding;
        ImFont*       font        = Panel::GetFonts().weaponIcons;
        ImDrawList*   drawList    = ImGui::GetWindowDrawList();

        /* One scale for every icon, set by the widest, so a rifle and a pistol read at the same size and none spills out of its cell. */
        const float baseSize = Scaled(20.0f);
        float widest = 0.0f;
        for (int i = 0; i < optionCount; ++i)
        {
            const char glyph[2] = { glyphs[i], '\0' };
            widest = (std::max)(widest, font->CalcTextSizeA(baseSize, FLT_MAX, 0.0f, glyph).x);
        }
        const float glyphSize = widest > 0.0f ? baseSize * (std::min)(1.0f, (cellWidth - padding * 2.0f) / widest) : baseSize;

        ImGui::PushID(label);
        bool changed = false;
        for (int i = 0; i < optionCount; ++i)
        {
            const ImVec2 cellMin(origin.x + cellWidth * (i % COLUMNS), origin.y + cellHeight * (i / COLUMNS));
            const ImVec2 cellMax(cellMin.x + cellWidth, cellMin.y + cellHeight);

            ImGui::SetCursorScreenPos(cellMin);
            ImGui::PushID(i);
            ImGui::InvisibleButton("##icon", ImVec2(cellWidth, cellHeight));
            const bool hovered = ImGui::IsItemHovered();
            const float hoverAmount = HoverFade(ImGui::GetItemID(), hovered);
            ImGui::PopID();

            if (ImGui::IsItemClicked() && *selectedIndex != i)
            {
                *selectedIndex = i;
                changed = true;
            }
            if (hovered)
                ImGui::SetTooltip("%s", options[i]);

            const bool   selected = *selectedIndex == i;
            const ImVec2 tileMin(cellMin.x + inset, cellMin.y + inset);
            const ImVec2 tileMax(cellMax.x - inset, cellMax.y - inset);
            if (selected)
            {
                drawList->AddRectFilled(tileMin, tileMax, SELECTED_BG, rounding);
                drawList->AddRectFilled(ImVec2(tileMin.x + padding, tileMax.y - Scaled(2.0f)), ImVec2(tileMax.x - padding, tileMax.y), accent);
            }
            else if (hoverAmount > 0.0f)
                drawList->AddRectFilled(tileMin, tileMax, Mix(CARD_BG, SELECTED_BG, hoverAmount), rounding);

            const char   glyph[2] = { glyphs[i], '\0' };
            const ImVec2 glyphExtent = font->CalcTextSizeA(glyphSize, FLT_MAX, 0.0f, glyph);
            const ImU32  color = selected ? accent : Mix(TEXT_OFF, TEXT_ON, hoverAmount);
            drawList->AddText(font, glyphSize,
                              ImVec2(std::floor((cellMin.x + cellMax.x - glyphExtent.x) * 0.5f),
                                     std::floor((cellMin.y + cellMax.y - glyphExtent.y) * 0.5f)),
                              color, glyph);
        }
        ImGui::PopID();

        /* The icons alone don't say which group is being edited; name it under the grid. */
        const float  captionTop = origin.y + cellHeight * rows + Scaled(4.0f);
        const char*  caption    = options[*selectedIndex >= 0 && *selectedIndex < optionCount ? *selectedIndex : 0];
        const ImVec2 captionExtent = ImGui::CalcTextSize(caption);
        drawList->AddText(ImVec2(std::floor(origin.x + (cellWidth * COLUMNS - captionExtent.x) * 0.5f), captionTop), TEXT_OFF, caption);

        ImGui::SetCursorScreenPos(ImVec2(origin.x, captionTop + captionExtent.y + Scaled(2.0f)));
        ImGui::Dummy(ImVec2(0.0f, 0.0f));
        return changed;
    }
}
