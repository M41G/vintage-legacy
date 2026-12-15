#include "controls.h"
#include "../style.h"
#include "../fonts.h"
#include "../menu.h"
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
        groupOrigins[groupDepth] = ImGui::GetCursorScreenPos();
        groupWidths[groupDepth]  = ImGui::GetContentRegionAvail().x;
        groupSplitters[groupDepth].Split(drawList, 2);
        groupSplitters[groupDepth].SetCurrentChannel(drawList, 1);
        ++groupDepth;

        const float  groupHeaderHeight = Scaled(layout.groupHeaderHeight);
        const float  cardPadding       = Scaled(layout.groupPadding);
        const ImVec2 cardOrigin        = groupOrigins[groupDepth - 1];

        /* Accent pip, then the tracked group caption. */
        const ImVec2 pipTopLeft = ImVec2(cardOrigin.x + Scaled(8.0f),
                                         cardOrigin.y + (groupHeaderHeight - Scaled(5.0f)) * 0.5f);
        drawList->AddRectFilled(pipTopLeft,
                                ImVec2(pipTopLeft.x + Scaled(5.0f), pipTopLeft.y + Scaled(5.0f)),
                                accent);

        ImFont* font = Panel::GetFonts().groupHeader;
        drawList->AddText(font, font->FontSize,
                          ImVec2(pipTopLeft.x + Scaled(11.0f),
                                 cardOrigin.y + (groupHeaderHeight - font->FontSize) * 0.5f),
                          TEXT_GROUP, title);

        ImGui::SetCursorScreenPos(ImVec2(cardOrigin.x + cardPadding,
                                         cardOrigin.y + groupHeaderHeight + cardPadding));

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
                                                   Scaled(layout.groupPadding));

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
        TintWashDiagonal(drawList, cardTopLeft, cardBottomRight, 0.045f, 0.60f);

        /*
         * The head is linear-gradient(180deg, tintHead, transparent) over
         * linear-gradient(180deg, #1b1b21, #141418), rounded 1px on top only.
         */
        const ImVec2 headerBottomRight(cardBottomRight.x,
                                       cardTopLeft.y + Scaled(layout.groupHeaderHeight));
        VerticalGradient(drawList, cardTopLeft, headerBottomRight, GROUP_HEADER_TOP,
                         GROUP_HEADER_BOTTOM);
        TintWash(drawList, cardTopLeft, headerBottomRight, 0.11f);
        drawList->AddLine(
            ImVec2(cardTopLeft.x, cardTopLeft.y + Scaled(layout.groupHeaderHeight)),
            ImVec2(cardBottomRight.x, cardTopLeft.y + Scaled(layout.groupHeaderHeight)),
            OUTLINE);

        /*
         * The head gradient and the diagonal wash are both square; the card is
         * rounded 2px, and its head is "1px 1px 0 0". Outside a card is the
         * content backdrop.
         */
        CarveCorners(drawList, cardTopLeft, cardBottomRight, Scaled(cardRadius), CONTENT_BG);
        drawList->AddRect(cardTopLeft, cardBottomRight, OUTLINE, Scaled(cardRadius));

        groupSplitters[groupDepth].Merge(drawList);

        /*
         * Below the card, ready for the next one. The caller never has to know
         * how tall the card came out.
         */
        ImGui::SetCursorScreenPos(ImVec2(cardTopLeft.x,
                                         cardBottomRight.y + Scaled(layout.padding)));
    }

    void BeginGrid(int columnCount)
    {
        const float columnGap = Scaled(layout.padding);
        gridColumnIndex = 0;
        gridColumnWidth = (ImGui::GetContentRegionAvail().x - columnGap * (columnCount - 1)) /
                          columnCount;

        ImGui::BeginChild("##col0", ImVec2(gridColumnWidth, 0.0f));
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
        ImGui::BeginChild(childId, ImVec2(gridColumnWidth, 0.0f));
    }

    void EndGrid()
    {
        ImGui::EndChild();
    }
}
