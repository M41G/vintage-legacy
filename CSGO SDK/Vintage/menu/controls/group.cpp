#include "controls.h"
#include "../style.h"
#include "../fonts.h"
#include "../menu.h"
#include <cmath>
#include <cstdio>

/*
 * Layout scaffolding, not a widget: nothing in this file edits a value.
 *
 * BeginCard and EndCard draw the titled card that every control sits inside.
 * The card cannot be painted at BeginCard, because its height is whatever its
 * contents turn out to need, so the draw list is split and the background is
 * laid down on the lower channel at EndCard.
 *
 * BeginGrid, NextGridColumn and EndGrid deal the cards across equal-width
 * ImGui child windows. Which card lands in which column is Panel::DrawContent's
 * decision, not this file's.
 *
 * Owns the splitter stack, the card's layered fill, the accent pip and caption,
 * and the item width every control inside the card reads back through
 * CalcItemWidth.
 *
 * The hard constraint this file lives under: a card must open and close inside
 * one ImGui window. NextGridColumn is EndChild plus BeginChild, and in this
 * ImGui build every child window carries its own draw list, so a card
 * straddling a NextGridColumn merges a splitter into a list that was never
 * split.
 *
 * Not here: no scrolling (each column child scrolls on its own), no collapse,
 * no nesting past four levels, and no round-robin striding across columns.
 */
namespace menu
{
    using namespace menu::theme;

    namespace
    {
        /*
         * Card backgrounds must be drawn behind content whose height is only
         * known after the fact. Channel splitters are kept in a fixed array so
         * no allocation happens per frame after the first.
         *
         * These live in an unnamed namespace, which makes them private to this
         * file the way a value a JavaScript module never exports is private to
         * that module. They are also file-scope, so unlike a local they are
         * created once when the program starts and live until it exits: there
         * is one shared set, not one per call, and nothing ever frees them.
         *
         * The splitter is bound to the draw list it was taken from, which is
         * the one belonging to the window live at BeginCard. That is the reason
         * a card may not straddle a NextGridColumn: see EndCard's Merge below.
         */
        constexpr int      MAX_GROUP_DEPTH = 4;
        ImDrawListSplitter groupSplitters[MAX_GROUP_DEPTH];
        ImVec2             groupOrigins[MAX_GROUP_DEPTH];
        float              groupWidths[MAX_GROUP_DEPTH];
        int                groupDepth = 0;

        float gridColumnWidth = 0.0f;

        // columns grow to their cards' height and never scroll themselves: the page scrolls as one, and the wheel
        // over a column goes to the page
        constexpr ImGuiChildFlags  COLUMN_CHILD  = ImGuiChildFlags_AutoResizeY;
        constexpr ImGuiWindowFlags COLUMN_WINDOW = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
        int   gridColumnIndex = 0;
    }

    void BeginCard(const char* title)
    {
        /*
         * A plain counter with nothing behind it but this assert. A fifth level
         * of nesting writes past groupSplitters, groupOrigins and groupWidths;
         * the assert catches that in a debug build and nothing catches it in
         * release. C++ does not check array bounds, so the release build
         * happily scribbles over whatever sits after the arrays in memory.
         */
        IM_ASSERT(groupDepth < MAX_GROUP_DEPTH);

        /*
         * Channel 1 is the content, channel 0 the card painted at EndCard.
         * Content is submitted first and still ends up on top of a background
         * drawn later, which is the whole point of the split.
         *
         * `drawList` is a borrowed pointer into ImGui's own state. This file
         * neither allocates nor releases it, and it is only valid while the
         * window it came from is the live one.
         */
        ImDrawList* drawList = ImGui::GetWindowDrawList();

        /*
         * The section title sits above the card in small muted caps, and the
         * card itself starts below it: groupOrigins holds the CARD's top left,
         * which is what EndCard frames.
         */
        const ImVec2 titleOrigin = ImGui::GetCursorScreenPos();
        const float  titleHeight = Scaled(layout.groupHeaderHeight);
        ImFont* font = Panel::GetFonts().groupHeader;
        drawList->AddText(font, font->FontSize,
                          ImVec2(std::floor(titleOrigin.x + Scaled(2.0f)),
                                 std::floor(titleOrigin.y + titleHeight - font->FontSize - Scaled(7.0f))),
                          TEXT_CARD_TITLE, title);

        groupOrigins[groupDepth] = ImVec2(titleOrigin.x, titleOrigin.y + titleHeight);
        groupWidths[groupDepth]  = ImGui::GetContentRegionAvail().x;
        groupSplitters[groupDepth].Split(drawList, 2);
        groupSplitters[groupDepth].SetCurrentChannel(drawList, 1);
        ++groupDepth;

        const float  cardPadding = Scaled(layout.groupPadding);
        const ImVec2 cardOrigin  = groupOrigins[groupDepth - 1];

        ImGui::SetCursorScreenPos(ImVec2(cardOrigin.x + cardPadding,
                                         cardOrigin.y + Scaled(layout.controlGap)));

        /*
         * The title goes on the id stack, so two controls with the same label
         * in different cards do not collide. It also means two identical labels
         * in the SAME card still do.
         */
        ImGui::PushID(title);
        ImGui::BeginGroup();

        /*
         * Read after the cursor has moved inside the padding:
         * GetContentRegionAvail is cursor-relative. Compute it before the
         * SetCursorScreenPos above and every control comes out one groupPadding
         * too wide, so the right-hand switches and swatches hang over the card
         * edge.
         */
        ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x - cardPadding);
    }

    void EndCard()
    {
        IM_ASSERT(groupDepth > 0);
        --groupDepth;

        ImGui::PopItemWidth();
        ImGui::EndGroup();
        ImGui::PopID();

        /*
         * GetItemRectMax is the group's bounding box only once ImGui::EndGroup
         * has run. Read it any earlier and it is just the last individual
         * widget, so the card stops at the last control instead of enclosing
         * them all and the bottom padding disappears.
         */
        ImDrawList*  drawList         = ImGui::GetWindowDrawList();
        const ImVec2 cardTopLeft      = groupOrigins[groupDepth];
        const ImVec2 cardBottomRight  = ImVec2(cardTopLeft.x + groupWidths[groupDepth],
                                               ImGui::GetItemRectMax().y +
                                                   Scaled(layout.controlGap));

        /*
         * `drawList` must be the same draw list Split() was handed at
         * BeginCard. In this ImGui build every child window has its own, so a
         * NextGridColumn between the two makes this merge into a list that was
         * never split and the command buffer is corrupted: the card tears in
         * half, or the tab stops rendering entirely.
         */
        groupSplitters[groupDepth].SetCurrentChannel(drawList, 0);

        /*
         * The order of the seven paints below is fixed. CarveCorners works by
         * painting the backdrop colour back over the corners, so it has to come
         * after everything square (the head gradient and the washes) and before
         * the rounded outline. Run it early and the head repaints over the
         * carve, leaving square corners poking out of a rounded card; run the
         * outline before it and the carve erases the outline.
         */

        /* linear-gradient(170deg, tintCard, transparent 60%) over #111114. */
        FramedRect(drawList, cardTopLeft, cardBottomRight, CARD_BG, CARD_RING);

        /*
         * The head gradient and the diagonal wash are both square; the card is
         * rounded 2px, and its head is "1px 1px 0 0". Outside a card is the
         * content backdrop.
         */
        drawList->AddRect(cardTopLeft, cardBottomRight, CARD_RING, Scaled(cardRadius));

        groupSplitters[groupDepth].Merge(drawList);

        /*
         * Below the card, ready for the next one. The caller never has to know
         * how tall the card came out.
         */
        ImGui::SetCursorScreenPos(ImVec2(cardTopLeft.x,
                                         cardBottomRight.y + Scaled(layout.padding)));
    }

    void BeginGrid(int columnCount, float reservedRight)
    {
        const float columnGap = Scaled(layout.padding);
        gridColumnIndex = 0;
        gridColumnWidth = (ImGui::GetContentRegionAvail().x - reservedRight - columnGap * (columnCount - 1)) /
                          columnCount;

        ImGui::BeginChild("##col0", ImVec2(gridColumnWidth, 0.0f), COLUMN_CHILD, COLUMN_WINDOW);
    }

    void NextGridColumn()
    {
        /*
         * EndChild plus BeginChild, so this ends one draw list and starts
         * another. A card must be closed before this is called: see the Merge
         * in EndCard.
         */
        ImGui::EndChild();
        ImGui::SameLine(0.0f, Scaled(layout.padding));

        /*
         * A fixed 16-character buffer on the stack, not a growable string.
         * Nothing is allocated and nothing is freed: it stops existing at the
         * closing brace below, which is safe only because BeginChild copies the
         * id it is given.
         */
        char childId[16];
        std::snprintf(childId, sizeof(childId), "##col%d", ++gridColumnIndex);
        ImGui::BeginChild(childId, ImVec2(gridColumnWidth, 0.0f), COLUMN_CHILD, COLUMN_WINDOW);
    }

    void EndGrid()
    {
        ImGui::EndChild();
    }
}
