#include "controls.h"
#include "../style.h"
#include "../menu.h"

/*
 * The three footer and modal buttons. All of them are the same Chrome(), and
 * the public functions below are colour tables with nothing else in them.
 *
 * Owns the auto-size rule (label width in the tab font plus 24 design pixels,
 * 24 tall), the centred label, and the convention that a zero component of
 * `size` means "measure it".
 *
 * One of the two places in this cluster that leaves ImGui's layout alone, the
 * other being Checkbox: Chrome lets InvisibleButton advance the cursor the
 * ordinary way, so these can be laid out with SameLine and Dummy. Every value
 * control except Checkbox moves the cursor and puts it back, because
 * Panel::DrawContent measures a row from where they leave it.
 *
 * Not here: no disabled state, no toggle state, no icons, and no clipping if a
 * caller forces a size narrower than its label, which will simply overhang.
 */
namespace menu
{
    using namespace menu::theme;

    /*
     * A namespace with no name makes everything inside it private to this one
     * .cpp file, the way a top-level value a JavaScript module never exports
     * stays private to that module. Chrome is invisible to the rest of the
     * program, so nothing outside can call it or collide with the name.
     */
    namespace
    {
        /**
         * Draws one button and reports whether it was pressed this frame.
         *
         * The reference uses a single button shape in three colourways:
         * secondary face, filled accent, and a red destructive variant. Only
         * the four colours differ, so the three public functions below are
         * colour tables and this is the whole implementation.
         *
         * `size` arrives by value, so the zero-means-measure assignments below
         * rewrite this function's own copy and never touch the caller's ImVec2.
         *
         * @param size            zero on an axis means measure that axis from
         *                        the label
         * @param hoverFaceColor  pass the same value as faceColor for a button
         *                        with no hover response
         * @return                true on the frame the press landed
         */
        bool Chrome(const char* label, ImVec2 size, ImU32 faceColor, ImU32 hoverFaceColor,
                    ImU32 ringColor, ImU32 textColor)
        {
            ImFont* font = Panel::GetFonts().tabLabel;
            const ImVec2 labelSize = font->CalcTextSizeA(font->FontSize, FLT_MAX, 0.0f, label);
            if (size.x <= 0.0f) size.x = labelSize.x + Scaled(24.0f);
            if (size.y <= 0.0f) size.y = Scaled(24.0f);

            /*
             * Submitted before a pixel is painted, as everywhere in this
             * cluster. IsItemHovered below has to describe this frame's mouse,
             * or the face lights a frame late as the pointer crosses onto it.
             */
            const ImVec2 topLeft = ImGui::GetCursorScreenPos();
            ImGui::InvisibleButton(label, size);
            const ImVec2 bottomRight = ImVec2(topLeft.x + size.x, topLeft.y + size.y);

            /*
             * One ramp per button, keyed on the id ImGui just gave the
             * InvisibleButton above, and asked for on every frame the button is
             * drawn. Move this call inside an `if (hovered)` and the ramp stops
             * being advanced the moment the pointer leaves, so the lit face
             * freezes on screen and never fades back down.
             *
             * The blend is between the same two faces the ternary chose from,
             * so nothing here changes what a button looks like at rest or fully
             * hovered. AccentButton and DangerButton pass one colour as both,
             * which makes this an identity and leaves them with no hover shift.
             */
            const bool  hovered     = ImGui::IsItemHovered();
            const float hoverAmount = HoverFade(ImGui::GetItemID(), hovered);

            ImDrawList* drawList = ImGui::GetWindowDrawList();
            FramedRect(drawList, topLeft, bottomRight,
                       Mix(faceColor, hoverFaceColor, hoverAmount), ringColor,
                       Scaled(buttonRadius));
            drawList->AddText(font, font->FontSize,
                              ImVec2((topLeft.x + bottomRight.x - labelSize.x) * 0.5f,
                                     (topLeft.y + bottomRight.y - labelSize.y) * 0.5f),
                              textColor, label);

            /*
             * Press, not release, matching every other control in the cluster.
             * Switching this one to ImGui's release-based ButtonBehavior would
             * leave a drag that starts on a slider and ends on a button firing
             * both, since the two would then commit at different moments.
             */
            return ImGui::IsItemClicked();
        }
    }

    bool Button(const char* label, ImVec2 size)
    {
        return Chrome(label, size, BUTTON_FACE, BUTTON_FACE_HOVER, BUTTON_RING, BUTTON_TEXT);
    }

    bool AccentButton(const char* label, ImVec2 size)
    {
        return Chrome(label, size, accent, accent, 0, TEXT_ON_ACCENT);
    }

    bool DangerButton(const char* label, ImVec2 size)
    {
        /*
         * The hover face is the same as the resting face: the reference gives
         * Delete and Log out no hover state, and uses #3A2A2E only as their 1px
         * inner ring.
         */
        return Chrome(label, size, DANGER_FACE, DANGER_FACE, DANGER_RING, DANGER_TEXT);
    }
}
