#include "controls.h"
#include "../style.h"
#include <cmath>

/*
 * The toggle row, drawn as a horizontal switch rather than a tick box: track,
 * sliding knob, two knurl scores, and a label on the left.
 *
 * Owns the throw animation and, more importantly, where its state lives: one
 * float per control in ImGui's own per-window ImGuiStorage, keyed by
 * ImGui::GetItemID(). There is no table of checkboxes anywhere, so a toggle can
 * be added to defs.cpp without registering it here.
 *
 * Owns the label-left / control-right row shape that Dropdown, MultiSelect and
 * ColorSwatch all copy.
 *
 * The deliberate exception to the cluster's cursor contract: this is the only
 * value control that does not call SetCursorScreenPos, so it is the only one
 * after which ImGuiStyle::ItemSpacing.y (layout.controlGap, 3 design pixels) is
 * added. "Fixing" that for consistency tightens every toggle row by 3 scaled
 * pixels and pulls the toggle column out of line with the slider column beside
 * it.
 *
 * Not here: no tri-state, and no label-side click exclusion. The hit rect spans
 * the full item width on purpose, so the label is a click target too.
 */
namespace menu
{
    using namespace menu::theme;

    namespace
    {
        /**
         * How fast the knob crosses, in throws per second. Fast enough to feel
         * like a switch being flicked, slow enough to be visible.
         */
        constexpr float THROW_SPEED = 9.0f;

        /**
         * Smoothstep over 0..1, so the knob leaves and arrives gently instead
         * of sliding at one flat speed. Out-of-range input is clamped first.
         */
        float Ease(float fraction)
        {
            fraction = fraction < 0.0f ? 0.0f : (fraction > 1.0f ? 1.0f : fraction);
            return fraction * fraction * (3.0f - 2.0f * fraction);
        }

        /*
         * Mix moved to style.h. It was here first, for the track that changes
         * colour along with the knob, and every hover in the menu now wants the
         * same blend, so one copy serves them all.
         */
    }

    bool Checkbox(const char* label, bool* value)
    {
        const float  rowHeight = Scaled(layout.rowHeight);
        const ImVec2 rowOrigin = ImGui::GetCursorScreenPos();
        const float  rowWidth  = ImGui::CalcItemWidth();

        /*
         * Hit test, flip, then draw. Everything below reads *value, so painting
         * first would show the old state for one frame and the switch would
         * always answer a click a frame late.
         *
         * `*value` is the dereference: `value` is an address, and the star
         * reaches through it to the caller's own bool. So `*value = !*value`
         * flips the variable that lives in the caller, not a local copy, and
         * that write has already happened by the time this function returns.
         */
        ImGui::InvisibleButton(label, ImVec2(rowWidth, rowHeight));
        const bool changed = ImGui::IsItemClicked();
        if (changed)
            *value = !*value;
        const bool hovered = ImGui::IsItemHovered();

        /*
         * The ring's hover ramp, on this row's own id and asked for every frame
         * the row is drawn, hovered or not. That unconditional call is what
         * advances the fade out; behind an `if (hovered)` the ring would stay
         * lit permanently once the pointer had passed over it.
         *
         * Separate from `travel` below on purpose. The throw is the switch
         * answering a click and is eased by Ease() at THROW_SPEED; this is the
         * pointer arriving. Driving one from the other would make the ring
         * light up whenever the toggle was flipped by a hotkey.
         */
        const float hoverAmount = HoverFade(ImGui::GetItemID(), hovered);

        /*
         * Throw position lives in ImGui's own per-item storage, so the widget
         * stays a free function with no table of its own to keep in sync.
         *
         * GetItemID() means "the item submitted most recently", so this has to
         * stay directly after the InvisibleButton. Submit any other ImGui item
         * between the two and the throw is filed under that item's id, which
         * two switches can then share: click one and both knobs slide.
         */
        ImGuiStorage* storage = ImGui::GetStateStorage();
        const ImGuiID storageKey = ImGui::GetItemID();

        /*
         * Seeded from the value, not from 0. Default it to 0.0f and every
         * already-enabled toggle plays its throw from off the first time the
         * menu is shown, so the whole panel twitches on open.
         */
        float travel = storage->GetFloat(storageKey, *value ? 1.0f : 0.0f);
        travel += (*value ? 1.0f : -1.0f) * ImGui::GetIO().DeltaTime * THROW_SPEED;
        travel = travel < 0.0f ? 0.0f : (travel > 1.0f ? 1.0f : travel);
        storage->SetFloat(storageKey, travel);
        const float easedTravel = Ease(travel);

        ImDrawList* drawList = ImGui::GetWindowDrawList();
        const float boxSize  = Scaled(layout.checkboxSize);
        const float radius   = Scaled(4.0f);
        const ImVec2 boxTopLeft(std::floor(rowOrigin.x), std::floor(rowOrigin.y + (rowHeight - boxSize) * 0.5f));
        const ImVec2 boxBottomRight(boxTopLeft.x + boxSize, boxTopLeft.y + boxSize);

        const ImU32 offRing = Mix(SUNKEN_RING, TEXT_DIM, hoverAmount);
        drawList->AddRectFilled(boxTopLeft, boxBottomRight, Mix(SUNKEN_BG, accent, easedTravel), radius);
        drawList->AddRect(boxTopLeft, boxBottomRight, Mix(offRing, accent, easedTravel), radius, 0, Scaled(1.4f));

        if (easedTravel > 0.0f)
        {
            // the tick draws itself in as the box fills
            const auto at = [&](float fx, float fy) {
                return ImVec2(boxTopLeft.x + boxSize * fx, boxTopLeft.y + boxSize * fy);
            };
            const ImU32 tick = (TEXT_ON_ACCENT & 0x00FFFFFFu) | (static_cast<unsigned>(255.0f * easedTravel) << 24);
            const ImVec2 points[] = { at(0.24f, 0.53f), at(0.43f, 0.71f), at(0.77f, 0.33f) };
            drawList->AddPolyline(points, 3, tick, ImDrawFlags_None, Scaled(1.8f));
        }

        drawList->AddText(
            ImVec2(boxBottomRight.x + Scaled(11.0f), rowOrigin.y + (rowHeight - ImGui::GetFontSize()) * 0.5f),
            TEXT_ON, label);
        return changed;
    }
}
