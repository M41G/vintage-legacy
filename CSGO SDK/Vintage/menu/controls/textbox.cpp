#include "controls.h"
#include "../style.h"
#include "../menu.h"

#include <cstdio>
#include <cstring>

/*
 * The free-text row: label left, an editable field right.
 *
 * Owns the field's chrome, the character filter, and the rule that an empty
 * field is not committed. Owns no storage: the caller's buffer is edited in
 * place, which is what lets a Control point straight at a Settings field the
 * way every other control here does.
 *
 * The one control whose value is not a number, and that is the whole reason it
 * needs a filter. Everything else in this cluster writes a bool, an int or a
 * float, and any bit pattern of those round-trips through the .cfg format
 * unharmed. Text does not: the format is `key = value` with '#' opening a
 * comment and braces opening blocks, so a name carrying one of those characters
 * either comes back truncated or breaks the line it sits on. Rather than teach
 * the format to quote and escape, which would change every reader and writer in
 * config.cpp, the characters that could hurt it never get into the buffer.
 *
 * Not here: no multi-line, no placeholder text, no selection styling beyond
 * ImGui's own, and no undo past what InputText gives for free.
 */
namespace menu
{
    using namespace menu::theme;

    namespace
    {
        /**
         * Rejects the characters the .cfg format reserves, plus anything
         * outside plain printable ASCII.
         *
         * '#' opens a comment, '=' separates key from value, and braces open
         * and close blocks, so each of those would be read back as syntax
         * rather than as part of the name. The non-ASCII half is a different
         * problem with the same answer: the font atlas carries the default
         * Latin range only, so a pasted CJK or Cyrillic name would draw as
         * boxes in the title bar it was typed to change.
         *
         * ImGui calls this once per typed character with the event in
         * `EventChar`; returning 1 discards it. Written as a filter rather than
         * a check on the finished string so the field simply never accepts the
         * character, instead of accepting it and silently rewriting it later.
         */
        int FilterNameChar(ImGuiInputTextCallbackData* data)
        {
            const ImWchar typed = data->EventChar;
            if (typed < 0x20 || typed > 0x7E)
                return 1;
            if (typed == '#' || typed == '=' || typed == '{' || typed == '}')
                return 1;
            return 0;
        }
    }

    bool TextBox(const char* label, char* value, int capacity)
    {
        if (!value || capacity <= 1)
            return false;

        ImDrawList*  drawList  = ImGui::GetWindowDrawList();
        const float  rowWidth  = ImGui::CalcItemWidth();
        const ImVec2 rowOrigin = ImGui::GetCursorScreenPos();
        const float  rowHeight = Scaled(24.0f);
        const float  fieldWidth = rowWidth * 0.62f;

        drawList->AddText(
            ImVec2(rowOrigin.x, rowOrigin.y + (rowHeight - ImGui::GetFontSize()) * 0.5f),
            TEXT_LABEL, label);

        const ImVec2 fieldTopLeft(rowOrigin.x + rowWidth - fieldWidth,
                                  rowOrigin.y + Scaled(3.0f));
        const ImVec2 fieldBottomRight(rowOrigin.x + rowWidth,
                                      fieldTopLeft.y + rowHeight - Scaled(6.0f));

        /*
         * The frame is drawn here and ImGui's own is switched off below, so the
         * field wears the same bevel as every other input in the tree rather
         * than the default ImGui border.
         */
        FramedRect(drawList, fieldTopLeft, fieldBottomRight, SUNKEN_BG, INPUT_RING,
                   Scaled(cardRadius));

        /*
         * Inset by a few pixels so the caret and the first glyph do not sit on
         * the bevel. The height is the font's, not the field's, because
         * InputText centres its text in whatever height it is given and a
         * full-height widget here would push the baseline off centre.
         */
        ImGui::SetCursorScreenPos(ImVec2(fieldTopLeft.x + Scaled(6.0f),
                                         (fieldTopLeft.y + fieldBottomRight.y -
                                          ImGui::GetFontSize()) * 0.5f));
        ImGui::PushItemWidth(fieldWidth - Scaled(12.0f));

        ImGui::PushStyleColor(ImGuiCol_FrameBg, 0u);
        ImGui::PushStyleColor(ImGuiCol_Text, TEXT_VALUE);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, 0.0f));

        /*
         * A per-label id, hashed against the id stack BeginCard has already
         * pushed the card title onto, so two fields with the same label in
         * different cards do not share one edit state.
         */
        char fieldId[64];
        std::snprintf(fieldId, sizeof(fieldId), "##text_%s", label);

        const bool committed = ImGui::InputText(fieldId, value, static_cast<std::size_t>(capacity),
                                                ImGuiInputTextFlags_CallbackCharFilter,
                                                FilterNameChar);

        ImGui::PopStyleVar();
        ImGui::PopStyleColor(2);
        ImGui::PopItemWidth();

        /*
         * Back to the row's natural bottom-left, like every value control here
         * except Checkbox, because Panel::DrawContent measures the next row from
         * wherever this one leaves the cursor.
         */
        ImGui::SetCursorScreenPos(ImVec2(rowOrigin.x, rowOrigin.y + rowHeight));
        return committed;
    }
}
