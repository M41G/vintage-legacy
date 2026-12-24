#include "controls.h"
#include "../style.h"
#include "../menu.h"
#include "../defs.h"
#include <cctype>
#include <cmath>

/*
 * A row that opens its own rows: its label on the left, a chevron on the right, and a click unfolds the rows right
 * under it inside the card (the World page's Lighting, Fog, Removals...). The rows are drawn as a card draws them: a
 * toggle with the colour inlined after it gets its swatch beside the switch.
 */
namespace menu
{
    using namespace menu::theme;

    namespace
    {
        bool Row(const Control& control, const Control* next)
        {
            const ImVec2 topLeft = ImGui::GetCursorScreenPos();
            const float  width   = ImGui::CalcItemWidth();
            switch (control.type)
            {
            case ControlType::Toggle:
            {
                // the toggle's click area is the whole row; the swatch is submitted after it so it takes the mouse
                const bool swatch = next && next->inlined && next->type == ControlType::Color;
                if (swatch)
                    ImGui::SetNextItemAllowOverlap();
                bool changed = Checkbox(control.label, static_cast<bool*>(control.value));
                if (swatch)
                {
                    const ImVec2 swatchTopRight(topLeft.x + width - Scaled(TOGGLE_TRACK_WIDTH + 8.0f), topLeft.y);
                    const ImVec2 after = ImGui::GetCursorScreenPos();
                    changed |= ColorSwatch(next->label, static_cast<ColorValue*>(next->value), next->extras,
                                           next->extrasCount, &swatchTopRight);
                    ImGui::SetCursorScreenPos(after);
                }
                return changed;
            }
            case ControlType::SliderInt:
                return Slider(control.label, static_cast<int*>(control.value), static_cast<int>(control.minValue),
                              static_cast<int>(control.maxValue), control.unit);
            case ControlType::SliderFloat:
                return Slider(control.label, static_cast<float*>(control.value), control.minValue, control.maxValue,
                              control.decimals, control.unit, control.dial);
            case ControlType::Dropdown:
                return Dropdown(control.label, static_cast<int*>(control.value), control.options, control.optionCount);
            case ControlType::MultiSelect:
                return MultiSelect(control.label, static_cast<int*>(control.value), control.options, control.optionCount);
            case ControlType::Color:
                return ColorSwatch(control.label, static_cast<ColorValue*>(control.value), control.extras, control.extrasCount);
            default:
                return false;
            }
        }
    }

    bool PanelRow(const char* label, const Control* rows, int rowCount, const char** changedId)
    {
        const float  rowHeight = Scaled(layout.rowHeight);
        const ImVec2 origin    = ImGui::GetCursorScreenPos();
        const float  rowWidth  = ImGui::CalcItemWidth();
        ImGui::PushID(label);
        ImGui::InvisibleButton("##panelRow", ImVec2(rowWidth, rowHeight));
        const ImGuiID id      = ImGui::GetItemID();
        const bool    hovered = ImGui::IsItemHovered();
        const float   hover   = HoverFade(id, hovered);
        bool& open = *ImGui::GetStateStorage()->GetBoolRef(id, false);
        if (ImGui::IsItemClicked())
            open = !open;
        const float turn = HoverFade(id + 1, open); // the chevron eases from pointing right to pointing down

        // an open row stays lit, as a selected tab does, so its rows read as coming from it
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        const float inset = Scaled(layout.groupPadding) * 0.5f;
        if (open || hover > 0.0f)
            drawList->AddRectFilled(ImVec2(origin.x - inset, origin.y + Scaled(2.0f)), ImVec2(origin.x + rowWidth + inset, origin.y + rowHeight - Scaled(2.0f)),
                                    open ? SELECTED_BG : Mix(HOVER_BG & 0x00FFFFFFu, HOVER_BG, hover), Scaled(cardRadius) * 0.6f);
        drawList->AddText(ImVec2(origin.x, origin.y + (rowHeight - ImGui::GetFontSize()) * 0.5f), open ? TEXT_TITLE : TEXT_ON, label);

        // the chevron: two strokes about its centre, turned from right (closed) to down (open)
        const float  arm = Scaled(4.0f);
        const ImVec2 centre(std::floor(origin.x + rowWidth - Scaled(6.0f)) + 0.5f, std::floor(origin.y + rowHeight * 0.5f) + 0.5f);
        const float  angle = turn * 1.5707963f;
        const auto   at = [&](float x, float y) {
            return ImVec2(centre.x + x * std::cos(angle) - y * std::sin(angle), centre.y + x * std::sin(angle) + y * std::cos(angle));
        };
        const ImU32 ink = open ? accent : Mix(TEXT_DIM, TEXT_ON, hover);
        drawList->AddLine(at(-arm * 0.5f, -arm), at(arm * 0.5f, 0.0f), ink, Scaled(1.6f));
        drawList->AddLine(at(-arm * 0.5f, arm), at(arm * 0.5f, 0.0f), ink, Scaled(1.6f));

        // open: its rows right under it, in the card, with the card's hairline between each
        bool changed = false;
        if (open)
        {
            const float pad = Scaled(layout.groupPadding);
            // the card's row gap after each row. A toggle leaves it itself (as the header above did); sliders, dropdowns
            // and swatches stop right at their row's bottom edge, which packed these rows tighter than the card's and
            // put each hairline inside the row above. By type, not by the last item's rect: a swatch is smaller than
            // its row, and a slider's open value editor is on the label line
            const auto rowGap = [&](ControlType type) {
                if (type != ControlType::Toggle)
                    ImGui::SetCursorScreenPos(ImVec2(origin.x, ImGui::GetCursorScreenPos().y + Scaled(layout.controlGap)));
            };
            for (int i = 0; i < rowCount; ++i)
            {
                if (rows[i].inlined)
                    continue; // drawn beside the toggle before it
                // hidden while it does nothing, as on a card (menu.cpp): the World tab's Lighting rows live in here
                if ((rows[i].hideWhenOn && *rows[i].hideWhenOn) || (rows[i].hideWhenOff && !*rows[i].hideWhenOff)
                    || (rows[i].hideWhenZero && *rows[i].hideWhenZero == 0))
                    continue;
                const float y = std::floor(ImGui::GetCursorScreenPos().y - Scaled(layout.controlGap) * 0.5f);
                drawList->AddLine(ImVec2(origin.x - pad, y), ImVec2(origin.x + rowWidth + pad, y), ROW_RULE);
                if (Row(rows[i], i + 1 < rowCount ? &rows[i + 1] : nullptr))
                {
                    changed = true;
                    if (changedId)
                        *changedId = rows[i].id;
                }
                rowGap(rows[i].type);
            }
        }
        ImGui::PopID();
        return changed;
    }

    bool BeginSmallPopup(const char* id, const char* title, float width)
    {
        ImGui::SetNextWindowSize(ImVec2(width, 0.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Scaled(layout.groupPadding), Scaled(layout.groupPadding) * 0.8f));
        ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 0.0f);
        // the body is painted below, round at the panel's radius, with the shadow outside the window
        const bool open = ImGui::BeginPopup(id, ImGuiWindowFlags_NoBackground);
        ImGui::PopStyleVar(2);
        if (!open)
            return false;

        const ImVec2 min = ImGui::GetWindowPos();
        PopupFrame(ImGui::GetWindowDrawList(), min, ImVec2(min.x + ImGui::GetWindowSize().x, min.y + ImGui::GetWindowSize().y));

        // its title in capitals, as the Configs popup's
        char caps[64];
        int  length = 0;
        for (const char* c = title; *c && length < int(sizeof(caps)) - 1; ++c)
            caps[length++] = char(std::toupper(static_cast<unsigned char>(*c)));
        caps[length] = '\0';
        const Fonts& fonts = Panel::GetFonts();
        ImGui::PushFont(fonts.groupHeader);
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(TEXT_CARD_TITLE), "%s", caps);
        ImGui::PopFont();
        SmallPopupDivider(); // the title's rule, as under the Configs header
        return true;
    }

    void PopupFrame(ImDrawList* drawList, ImVec2 min, ImVec2 max)
    {
        const float  radius = Scaled(cardRadius); // a card's corners: the panel reads as a card lifted off the page

        // a soft shadow: rings fading out from the body's edge, drawn past the window's own clip
        drawList->PushClipRectFullScreen();
        constexpr int LAYERS = 14;
        const float spread = Scaled(18.0f);
        for (int layer = LAYERS; layer >= 1; --layer)
        {
            const float out = spread * layer / LAYERS;
            const float share = 1.0f - float(layer) / (LAYERS + 1);
            drawList->AddRectFilled(ImVec2(min.x - out, min.y - out + Scaled(4.0f)), ImVec2(max.x + out, max.y + out + Scaled(4.0f)),
                                    IM_COL32(0, 0, 0, int(26.0f * share * share)), radius + out);
        }
        // a card's body and ring, a shade lighter than the cards under it, with a dark line outside the ring
        drawList->AddRectFilled(min, max, Mix(CARD_BG, HOVER_BG, 0.6f), radius);
        drawList->AddRect(ImVec2(min.x - 1.0f, min.y - 1.0f), ImVec2(max.x + 1.0f, max.y + 1.0f), IM_COL32(0, 0, 0, 120), radius + 1.0f);
        drawList->AddRect(min, max, CARD_RING, radius);
        drawList->PopClipRect();
    }

    void SmallPopupDivider()
    {
        const float gap = Scaled(layout.controlGap);
        ImGui::Dummy(ImVec2(0.0f, gap * 0.5f));
        const float y     = std::floor(ImGui::GetCursorScreenPos().y - ImGui::GetStyle().ItemSpacing.y * 0.5f) + 0.5f;
        const float left  = ImGui::GetWindowPos().x;
        const float right = left + ImGui::GetWindowSize().x;
        ImGui::GetWindowDrawList()->AddLine(ImVec2(left, y), ImVec2(right, y), ROW_RULE);
        ImGui::Dummy(ImVec2(0.0f, gap * 0.5f));
    }

    void EndSmallPopup()
    {
        ImGui::EndPopup();
    }
}
