#include "controls.h"
#include "../defs.h"
#include "../style.h"
#include "../menu.h"

#include <cctype>
#include <cmath>
#include <cstdio>

/*
 * The colour control: a mode-aware swatch on the row, and behind it a
 * fixed-size popup with mode chips, stop chips, an optional pulse-speed bar, an
 * SV square, hue and alpha strips, an editable hex/RGB readout with copy and
 * paste, and a session-scoped recent palette. ResolveColor, the accessor the
 * rest of the app reads a ColorValue through, also lives here.
 *
 * Owns PickerState, and with it the lossy direction of the round trip. While a
 * picker is open the stop under edit is held as hue/saturation/value, and the
 * RGB in the ColorValue is the derived copy. AdoptStop and PublishStop are the
 * only two doors between them, and every write to a stop from outside (text
 * parse, paste, a recent swatch) has to come back through AdoptStop.
 *
 * Owns the ParseColor text formats, the recent-palette ring, and the panel's
 * hand-computed height.
 *
 * Not here: no persistence of the recent palette, which is session-scoped and
 * absent from the .cfg file (config.cpp serialises the ColorValue and nothing
 * else). No undo. Nothing animates the pulse: ResolveColor evaluates it from
 * ImGui::GetTime at draw time. The gradient modes are rendered on the swatch
 * only. No eyedropper, no palette import.
 */
namespace menu
{
    using namespace menu::theme;

    /*
     * A namespace with no name keeps everything inside it private to this one
     * .cpp file, the way an unexported top-level value in a JavaScript module
     * is private to that module. PickerState and the recent palette below are
     * unreachable from anywhere else in the project.
     */
    namespace
    {
        /*
         * ImSaturate and friends live in imgui_internal.h; these few lines are
         * cheaper than taking a dependency on ImGui's private header.
         */
        float Saturate(float value) { return value < 0.0f ? 0.0f : (value > 1.0f ? 1.0f : value); }
        float Smallest(float first, float second) { return first < second ? first : second; }

        /**
         * Dark checkerboard, so a partly transparent colour is distinguishable
         * from a dark opaque one.
         */
        void Checkerboard(ImDrawList* drawList, ImVec2 topLeft, ImVec2 bottomRight, float step)
        {
            drawList->AddRectFilled(topLeft, bottomRight, Hex(0x2E2E38));
            bool offset = false;
            for (float y = topLeft.y; y < bottomRight.y; y += step, offset = !offset)
                for (float x = topLeft.x + (offset ? step : 0.0f); x < bottomRight.x;
                     x += step * 2.0f)
                    drawList->AddRectFilled(ImVec2(x, y),
                                            ImVec2(Smallest(x + step, bottomRight.x),
                                                   Smallest(y + step, bottomRight.y)),
                                            Hex(0x14141A));
        }

        /** The checkerboard with the colour laid over it, for any swatch. */
        void ColorRect(ImDrawList* drawList, ImVec2 topLeft, ImVec2 bottomRight, ImU32 color,
                       float step)
        {
            Checkerboard(drawList, topLeft, bottomRight, step);
            drawList->AddRectFilled(topLeft, bottomRight, color);
        }

        /**
         * Four floats to one packed 32-bit colour.
         *
         * The [4] in the parameter is documentation only. C++ passes arrays as a
         * bare pointer to the first element, so nothing here checks or even
         * knows the length: hand it a shorter array and it reads past the end.
         */
        ImU32 Pack(const float rgba[4])
        {
            return ImGui::ColorConvertFloat4ToU32(ImVec4(rgba[0], rgba[1], rgba[2], rgba[3]));
        }

        /*
         * ---- picker geometry, in design pixels ----
         *
         * Every one of these must go through theme::Scaled() before it touches a
         * rectangle, as must cardRadius and friends. A literal that skips
         * Scaled() is correct at 100% and wrong everywhere else, and the menu
         * exposes interface scale as a live slider (interfaceScale), so the
         * defect only shows up once somebody drags it.
         */
        constexpr float POPUP_WIDTH          = 272.0f;
        constexpr float POPUP_PADDING        = 12.0f;
        constexpr float POPUP_HEADER_HEIGHT  = 36.0f;  /* the title, then the first row */
        constexpr float POPUP_ROW_HEIGHT     = 26.0f;
        constexpr float PICKER_FIELD_HEIGHT  = 150.0f;
        constexpr float STRIP_HEIGHT         = 12.0f;
        constexpr float POPUP_GAP            = 8.0f;
        constexpr float SWATCH_WIDTH         = 42.0f;
        constexpr float SWATCH_HEIGHT        = 16.0f;
        constexpr float HANDLE_WIDTH         = 5.0f;
        constexpr float MARKER_RADIUS        = 4.5f;
        constexpr float CHIP_WIDTH           = 26.0f;

        /**
         * Colours you have set recently, newest first. Session-scoped: this is
         * a scratch palette for going back a step, not a saved theme. It lives
         * outside ColorValue entirely, so it is not in the .cfg round trip and
         * putting it there would need a new section of its own.
         *
         * A fixed array plus a separate count, not a growable list: there is no
         * allocation anywhere in this file, and no garbage collector to tidy up
         * after one.
         */
        constexpr int RECENT_SLOTS = 8;
        ImU32         recentColors[RECENT_SLOTS]{};
        int           recentColorCount = 0;

        /**
         * Move-to-front insert. Filing the same colour twice moves it rather
         * than duplicating it, so eight slots hold eight distinct colours.
         */
        void RememberColor(ImU32 color)
        {
            for (int i = 0; i < recentColorCount; ++i)
                if (recentColors[i] == color)
                {
                    for (int j = i; j > 0; --j)
                        recentColors[j] = recentColors[j - 1];
                    recentColors[0] = color;
                    return;
                }

            if (recentColorCount < RECENT_SLOTS)
                ++recentColorCount;
            for (int j = recentColorCount - 1; j > 0; --j)
                recentColors[j] = recentColors[j - 1];
            recentColors[0] = color;
        }

        /**
         * The stop being edited, in hue/saturation/value, for as long as one
         * picker is open.
         *
         * Storing only RGB would lose the hue whenever value or saturation hits
         * zero: black and white have no hue to convert back from, so the marker
         * would snap to red the moment you dragged into a corner.
         */
        struct PickerState
        {
            /** The ColorValue this state belongs to, compared by address only. */
            const void* owner = nullptr;
            /**
             * The popup that owns it. Two swatches can show the same colour (the ESP preview and its card): matched by
             * value alone, the closed one cleared the open one's state every frame and the hue snapped to red near grey.
             */
            ImGuiID ownerId = 0;
            /** The tab and stop the hex field was typed for, so a click on another chip doesn't redirect the text. */
            int   editTab = 0, editStop = 0;
            /** Which stop is under edit: 0 primary, 1 secondary, 2 tertiary. */
            int   stop = 0;
            /** Which colour is under edit: 0 the row's own, then the Colors among its extras. */
            int   tab = 0;
            /** The colour that tab edits: an extra that hides or shows moves the tabs along. */
            const ColorValue* tabColor = nullptr;
            /** Height of the extras rows as measured on the last frame they were drawn. */
            float extrasHeight = 0.0f;
            /** How the readout is written: 0 hex, 1 rgb. */
            int   format = 0;
            /** The authoritative colour while the picker is open. */
            float hue = 0.0f, saturation = 0.0f, value = 0.0f, alpha = 1.0f;
            /** The editable readout's buffer. */
            char  text[32] = "";
            /** True while the readout field has focus. */
            bool  editing = false;
            /** Edited since the last time the colour was filed as recent. */
            bool  dirty = false;
        };
        PickerState pickerState;

        /** Hidden while it does nothing, as on a card (menu.cpp). */
        bool Hidden(const Control& extra)
        {
            return (extra.hideWhenOn && *extra.hideWhenOn) || (extra.hideWhenOff && !*extra.hideWhenOff) ||
                   (extra.hideWhenZero && *extra.hideWhenZero == 0);
        }

        /**
         * The four floats of one stop.
         *
         * The return is a pointer INTO the caller's ColorValue, not a copy of
         * it, so writing through it edits that struct in place. In Java this
         * would be handing back the float[] field itself.
         */
        float* StopOf(ColorValue& value, int stop)
        {
            return stop == 0 ? value.primary : (stop == 1 ? value.secondary : value.tertiary);
        }

        /**
         * RGB into the HSV state: the only way a write to a stop from outside
         * the picker (text parse, paste, a recent swatch, a stop or mode chip)
         * becomes what the markers are placed from.
         *
         * Skip it after such a write and pickerState still holds the old colour,
         * so the next PublishStop puts that back and the new value is thrown
         * away a frame later.
         *
         * The last three arguments of ColorConvertRGBtoHSV are declared float&,
         * so they are outputs: the call assigns straight into pickerState.
         */
        void AdoptStop(ColorValue& value)
        {
            const float* stopRgba = StopOf(value, pickerState.stop);
            ImGui::ColorConvertRGBtoHSV(stopRgba[0], stopRgba[1], stopRgba[2],
                                        pickerState.hue, pickerState.saturation,
                                        pickerState.value);
            pickerState.alpha = stopRgba[3];
        }

        /**
         * HSV back out to the ColorValue: the only way the picker's state
         * reaches the variable the rest of the app reads. Run once per frame,
         * after the drags and before anything formats the colour for display.
         */
        void PublishStop(ColorValue& value)
        {
            float* stopRgba = StopOf(value, pickerState.stop);
            ImGui::ColorConvertHSVtoRGB(pickerState.hue, pickerState.saturation,
                                        pickerState.value,
                                        stopRgba[0], stopRgba[1], stopRgba[2]);
            stopRgba[3] = pickerState.alpha;
        }

        /** The given hue/saturation/value as a fully opaque packed colour. */
        ImU32 Opaque(float hue, float saturation, float value)
        {
            float red, green, blue;
            ImGui::ColorConvertHSVtoRGB(hue, saturation, value, red, green, blue);
            return ImGui::ColorConvertFloat4ToU32(ImVec4(red, green, blue, 1.0f));
        }

        /**
         * Writes one stop into the readout buffer.
         *
         * @param textFormat  0 for #RRGGBBAA, anything else for "r, g, b, a"
         * @param out         the buffer written, never longer than outSize
         */
        void FormatValue(const float rgba[4], int textFormat, char* out, int outSize)
        {
            const int red   = static_cast<int>(rgba[0] * 255.0f + 0.5f);
            const int green = static_cast<int>(rgba[1] * 255.0f + 0.5f);
            const int blue  = static_cast<int>(rgba[2] * 255.0f + 0.5f);
            const int alpha = static_cast<int>(rgba[3] * 255.0f + 0.5f);
            if (textFormat == 0)
                std::snprintf(out, outSize, "#%02X%02X%02X%02X", red, green, blue, alpha);
            else
                std::snprintf(out, outSize, "%d, %d, %d, %d", red, green, blue, alpha);
        }

        /**
         * Accepts what the field shows and what a browser or another tool is
         * likely to hand over: #RGB, #RRGGBB, #RRGGBBAA, bare hex, or a comma
         * or space separated 0-255 triple/quad.
         *
         * @param out  the four channels, written only when the parse succeeded
         * @return     false for anything unrecognised, leaving `out` untouched
         */
        bool ParseColor(const char* text, float out[4])
        {
            while (*text == ' ' || *text == '#')
                ++text;

            int red, green, blue, alpha;
            if (std::sscanf(text, "%d,%d,%d,%d", &red, &green, &blue, &alpha) == 4 ||
                std::sscanf(text, "%d %d %d %d", &red, &green, &blue, &alpha) == 4)
            {
                out[0] = Saturate(red / 255.0f);  out[1] = Saturate(green / 255.0f);
                out[2] = Saturate(blue / 255.0f); out[3] = Saturate(alpha / 255.0f);
                return true;
            }
            if (std::sscanf(text, "%d,%d,%d", &red, &green, &blue) == 3 ||
                std::sscanf(text, "%d %d %d", &red, &green, &blue) == 3)
            {
                out[0] = Saturate(red / 255.0f);  out[1] = Saturate(green / 255.0f);
                out[2] = Saturate(blue / 255.0f); out[3] = 1.0f;
                return true;
            }

            int digits = 0;
            while (std::isxdigit(static_cast<unsigned char>(text[digits])))
                ++digits;
            if (digits != 3 && digits != 6 && digits != 8)
                return false;

            unsigned packed = 0;
            /*
             * Unreachable today, and kept anyway. The digit count above has
             * already established that `text` starts with 3, 6 or 8 hex
             * digits, so this sscanf cannot currently fail. That test is the
             * only thing holding the guarantee: this function's whole job is
             * untrusted text, from a typed field and from the clipboard, and
             * dropping the check means a future caller that reaches here by
             * another route reads `packed` uninitialised and writes a garbage
             * colour into the stop.
             */
            if (std::sscanf(text, "%x", &packed) != 1)
                return false;

            if (digits == 3)
            {
                const unsigned red4   = (packed >> 8) & 0xF;
                const unsigned green4 = (packed >> 4) & 0xF;
                const unsigned blue4  = packed & 0xF;
                out[0] = (red4 * 17) / 255.0f;  out[1] = (green4 * 17) / 255.0f;
                out[2] = (blue4 * 17) / 255.0f; out[3] = 1.0f;
            }
            else if (digits == 6)
            {
                out[0] = ((packed >> 16) & 0xFF) / 255.0f; out[1] = ((packed >> 8) & 0xFF) / 255.0f;
                out[2] = (packed & 0xFF) / 255.0f;         out[3] = 1.0f;
            }
            else
            {
                out[0] = ((packed >> 24) & 0xFF) / 255.0f; out[1] = ((packed >> 16) & 0xFF) / 255.0f;
                out[2] = ((packed >> 8) & 0xFF) / 255.0f;  out[3] = (packed & 0xFF) / 255.0f;
            }
            return true;
        }

        /**
         * Drags anywhere inside the rect while held, reporting 0..1 per axis.
         * Interaction runs before the drawing that reads it, so the marker
         * never trails the cursor by a frame.
         *
         * Both axes are reported top-down and left-to-right, screen order. The
         * SV square wants value the other way up and flips at the call site;
         * moving that flip in here without also fixing the marker placement
         * (or the reverse) inverts the square, so dragging to the top gives
         * black.
         *
         * @param outX  may be null when the axis is not wanted
         * @param outY  may be null when the axis is not wanted. Both are written
         *              only while the drag is live, so a caller may pass the
         *              address of the state it is editing directly
         */
        bool DragArea(const char* id, ImVec2 topLeft, ImVec2 bottomRight, float* outX, float* outY)
        {
            ImGui::SetCursorScreenPos(topLeft);
            ImGui::InvisibleButton(id, ImVec2(bottomRight.x - topLeft.x,
                                              bottomRight.y - topLeft.y));
            if (!ImGui::IsItemActive())
                return false;

            const ImVec2 mouse = ImGui::GetIO().MousePos;
            if (outX)
                *outX = Saturate((mouse.x - topLeft.x) /
                                 (bottomRight.x - topLeft.x > 1.0f ? bottomRight.x - topLeft.x
                                                                   : 1.0f));
            if (outY)
                *outY = Saturate((mouse.y - topLeft.y) /
                                 (bottomRight.y - topLeft.y > 1.0f ? bottomRight.y - topLeft.y
                                                                   : 1.0f));
            return true;
        }

        /** The white grip that rides the hue and alpha strips. */
        void DrawHandle(ImDrawList* drawList, float centerX, ImVec2 topLeft, ImVec2 bottomRight)
        {
            const ImVec2 handleTopLeft(centerX - Scaled(HANDLE_WIDTH) * 0.5f,
                                       topLeft.y - Scaled(2.0f));
            const ImVec2 handleBottomRight(handleTopLeft.x + Scaled(HANDLE_WIDTH),
                                           bottomRight.y + Scaled(2.0f));
            drawList->AddRectFilled(handleTopLeft, handleBottomRight, Hex(0xFFFFFF));
            drawList->AddRect(handleTopLeft, handleBottomRight, OUTLINE);
        }

        /** The picker's body colour: the config popup's (PopupFrame). */
        ImU32 PanelFill() { return Mix(CARD_BG, HOVER_BG, 0.6f); }

        /**
         * Rounds a fill drawn square: a ring in the panel's colour over what lies
         * outside the rounded edge. A ring as thick as the radius reaches the
         * square corner, which sits radius * (sqrt 2 - 1) past the arc.
         */
        void RoundOff(ImDrawList* drawList, ImVec2 topLeft, ImVec2 bottomRight, float radius)
        {
            const float half = radius * 0.5f;
            drawList->AddRect(ImVec2(topLeft.x - half, topLeft.y - half),
                              ImVec2(bottomRight.x + half, bottomRight.y + half), PanelFill(),
                              radius + half, 0, radius);
        }

        /**
         * A row of choices in one sunken track with the chosen one lifted, as the
         * page tabs (Enemy / Local / Viewmodel). Returns the segment clicked, or -1.
         * `marks`, when given, puts a bar of that colour under each segment.
         */
        int Segments(const char* id, ImVec2 topLeft, ImVec2 bottomRight, const char* const* names,
                     int count, int selected, const ImU32* marks = nullptr)
        {
            ImDrawList* drawList = ImGui::GetWindowDrawList();
            ImFont*     font = Panel::GetFonts().monospace;
            const float radius = Scaled(7.0f), inset = Scaled(2.0f);
            drawList->AddRectFilled(topLeft, bottomRight, SUNKEN_BG, radius);
            drawList->AddRect(topLeft, bottomRight, INPUT_RING, radius);
            const float width = (bottomRight.x - topLeft.x - inset * 2.0f) / count;
            int picked = -1;
            ImGui::PushID(id);
            for (int i = 0; i < count; ++i)
            {
                const ImVec2 min(topLeft.x + inset + width * i, topLeft.y + inset);
                const ImVec2 max(min.x + width, bottomRight.y - inset);
                ImGui::SetCursorScreenPos(min);
                ImGui::PushID(i);
                ImGui::InvisibleButton("##segment", ImVec2(width, max.y - min.y));
                if (ImGui::IsItemClicked())
                    picked = i;
                const float hover = HoverFade(ImGui::GetItemID(), ImGui::IsItemHovered());
                ImGui::PopID();
                if (i == selected)
                {
                    drawList->AddRectFilled(min, max, Mix(SELECTED_BG, accent, 0.2f), radius - inset);
                    drawList->AddRect(min, max, Mix(INPUT_RING, accent, 0.7f), radius - inset);
                }
                const ImVec2 size = font->CalcTextSizeA(font->FontSize, FLT_MAX, 0.0f, names[i]);
                drawList->AddText(font, font->FontSize,
                                  ImVec2(std::floor((min.x + max.x - size.x) * 0.5f),
                                         std::floor((min.y + max.y - size.y) * 0.5f)),
                                  i == selected ? TEXT_TITLE : Mix(TEXT_DIM, TEXT_LABEL, hover), names[i]);
                if (marks)
                    drawList->AddRectFilled(ImVec2(min.x + Scaled(8.0f), max.y - Scaled(4.0f)),
                                            ImVec2(max.x - Scaled(8.0f), max.y - Scaled(2.0f)), marks[i],
                                            Scaled(1.0f));
            }
            ImGui::PopID();
            return picked;
        }

        /** A square icon button: copy (two sheets) or paste (a clipboard). */
        bool IconButton(const char* id, ImVec2 topLeft, ImVec2 bottomRight, bool paste)
        {
            ImGui::SetCursorScreenPos(topLeft);
            ImGui::InvisibleButton(id, ImVec2(bottomRight.x - topLeft.x, bottomRight.y - topLeft.y));
            const bool  clicked = ImGui::IsItemClicked();
            const float hover = HoverFade(ImGui::GetItemID(), ImGui::IsItemHovered());
            ImDrawList* drawList = ImGui::GetWindowDrawList();
            FramedRect(drawList, topLeft, bottomRight, Mix(BUTTON_FACE, BUTTON_FACE_HOVER, hover), BUTTON_RING);
            const ImU32  ink = Mix(TEXT_LABEL, TEXT_TITLE, hover);
            const ImVec2 mid((topLeft.x + bottomRight.x) * 0.5f, (topLeft.y + bottomRight.y) * 0.5f);
            const float  s = Scaled(4.5f), line = Scaled(1.4f);
            if (paste)
            {
                drawList->AddRect(ImVec2(mid.x - s, mid.y - s + Scaled(1.0f)), ImVec2(mid.x + s, mid.y + s + Scaled(1.5f)), ink, Scaled(1.5f), 0, line);
                drawList->AddRectFilled(ImVec2(mid.x - s * 0.5f, mid.y - s - Scaled(1.0f)), ImVec2(mid.x + s * 0.5f, mid.y - s + Scaled(2.0f)), ink, Scaled(1.0f));
            }
            else
            {
                drawList->AddRect(ImVec2(mid.x - s + Scaled(2.5f), mid.y - s - Scaled(0.5f)), ImVec2(mid.x + s + Scaled(1.0f), mid.y + s - Scaled(2.5f)), ink, Scaled(1.5f), 0, line);
                drawList->AddRect(ImVec2(mid.x - s - Scaled(1.0f), mid.y - s + Scaled(2.5f)), ImVec2(mid.x + s - Scaled(2.5f), mid.y + s + Scaled(0.5f)), ink, Scaled(1.5f), 0, line);
            }
            return clicked;
        }

        /** A small labelled button in the panel's button style. */
        bool Chip(const char* id, ImVec2 topLeft, ImVec2 bottomRight, const char* label,
                  bool active)
        {
            ImGui::SetCursorScreenPos(topLeft);
            ImGui::InvisibleButton(id, ImVec2(bottomRight.x - topLeft.x,
                                              bottomRight.y - topLeft.y));
            const bool clicked = ImGui::IsItemClicked();
            const bool hovered = ImGui::IsItemHovered();

            /*
             * Asked for unconditionally, including on the frames this chip is
             * active and its face is the flat accent instead. The call is what
             * advances the ramp and keeps the slot alive, so skipping it while
             * a chip is selected would leave a stale ramp to jump back into the
             * moment the selection moved elsewhere.
             *
             * Every caller wraps its Chip in a PushID, so the ids the four mode
             * chips, the three stop chips and the format/copy/paste buttons
             * hand over here are already distinct despite sharing labels. Two
             * chips reaching this with one id would share a ramp and light each
             * other up.
             */
            const float hoverAmount = HoverFade(ImGui::GetItemID(), hovered);

            ImDrawList* drawList = ImGui::GetWindowDrawList();
            FramedRect(drawList, topLeft, bottomRight,
                       active ? accent : Mix(BUTTON_FACE, BUTTON_FACE_HOVER, hoverAmount),
                       BUTTON_RING);

            ImFont* labelFont = Panel::GetFonts().groupHeader;
            const ImVec2 labelSize =
                labelFont->CalcTextSizeA(labelFont->FontSize, FLT_MAX, 0.0f, label);
            drawList->AddText(labelFont, labelFont->FontSize,
                              ImVec2((topLeft.x + bottomRight.x - labelSize.x) * 0.5f,
                                     (topLeft.y + bottomRight.y - labelSize.y) * 0.5f),
                              active ? TEXT_ON_ACCENT : BUTTON_TEXT, label);
            return clicked;
        }
    }

    ImU32 ResolveColor(const ColorValue& value)
    {
        if (value.mode != 3)
            return Pack(value.primary);

        /*
         * Pulse: a cosine between the two stops, so the ends dwell slightly and
         * the motion reads as a breath rather than a sawtooth.
         *
         * Read from GetTime rather than stored, which makes this a function of
         * the frame: calling it twice in one frame agrees with itself, and
         * caching the result across frames freezes the pulse.
         */
        const float fraction = 0.5f - 0.5f * std::cos(static_cast<float>(ImGui::GetTime()) *
                                                      value.speed * 6.2831853f);
        float blend[4];
        for (int i = 0; i < 4; ++i)
            blend[i] = value.primary[i] + (value.secondary[i] - value.primary[i]) * fraction;
        return Pack(blend);
    }

    bool ColorSwatch(const char* label, ColorValue* value, const Control* extras, int extrasCount,
                     const ImVec2* inlineTopRight)
    {
        /*
         * `color` is a reference, which makes it another name for the caller's
         * ColorValue rather than a copy of it. Every write below lands in the
         * Settings struct directly, with nothing to copy back at the end.
         */
        ColorValue&  color     = *value;
        ImDrawList*  drawList  = ImGui::GetWindowDrawList();
        const float  rowWidth  = ImGui::CalcItemWidth();
        const ImVec2 cursor    = ImGui::GetCursorScreenPos();
        /* On another control's row the swatch ends at the corner given, and that row draws the label. */
        const ImVec2 origin    = inlineTopRight ? ImVec2(inlineTopRight->x - rowWidth, inlineTopRight->y)
                                                : cursor;
        const float  rowHeight = Scaled(layout.rowHeight);

        if (!inlineTopRight)
            drawList->AddText(ImVec2(origin.x, origin.y + (rowHeight - ImGui::GetFontSize()) * 0.5f),
                              TEXT_LABEL, label);

        /* Swatch previews the mode, not just the first stop. */
        const ImVec2 swatchMin(origin.x + rowWidth - Scaled(SWATCH_WIDTH),
                               origin.y + (rowHeight - Scaled(SWATCH_HEIGHT)) * 0.5f);
        const ImVec2 swatchMax(swatchMin.x + Scaled(SWATCH_WIDTH),
                               swatchMin.y + Scaled(SWATCH_HEIGHT));

        /*
         * Hit test before any of the swatch is painted, as everywhere in this
         * cluster. OpenPopup is deferred until after the swatch is drawn only
         * so the click can seed PickerState from the colour just shown.
         */
        ImGui::PushID(label);
        const ImGuiID popupId = ImGui::GetID("##picker");
        ImGui::SetCursorScreenPos(swatchMin);
        ImGui::InvisibleButton("##swatch", ImVec2(swatchMax.x - swatchMin.x,
                                                  swatchMax.y - swatchMin.y));
        const bool openRequested = ImGui::IsItemClicked();

        Checkerboard(drawList, swatchMin, swatchMax, Scaled(4.0f));
        switch (color.mode)
        {
        case 1:
            drawList->AddRectFilledMultiColor(swatchMin, swatchMax, Pack(color.primary),
                                              Pack(color.secondary), Pack(color.secondary),
                                              Pack(color.primary));
            break;
        case 2:
        {
            const float mid = (swatchMin.x + swatchMax.x) * 0.5f;
            drawList->AddRectFilledMultiColor(swatchMin, ImVec2(mid, swatchMax.y),
                                              Pack(color.primary), Pack(color.secondary),
                                              Pack(color.secondary), Pack(color.primary));
            drawList->AddRectFilledMultiColor(ImVec2(mid, swatchMin.y), swatchMax,
                                              Pack(color.secondary), Pack(color.tertiary),
                                              Pack(color.tertiary), Pack(color.secondary));
            break;
        }
        default:
            drawList->AddRectFilled(swatchMin, swatchMax, ResolveColor(color));
            break;
        }
        drawList->AddRect(ImVec2(swatchMin.x - 1, swatchMin.y - 1),
                          ImVec2(swatchMax.x + 1, swatchMax.y + 1), POPUP_RING);
        drawList->AddRect(swatchMin, swatchMax, OUTLINE);

        if (openRequested)
        {
            pickerState.owner = value;
            pickerState.ownerId = popupId;
            pickerState.stop = 0;
            pickerState.tab = 0;
            pickerState.extrasHeight = 0.0f;
            pickerState.editing = false;
            AdoptStop(color);
            ImGui::OpenPopup("##picker");
        }

        /*
         * Row bottom-left, undoing the move up to the swatch, so the rectangle
         * Panel::DrawContent builds for the right-click hotkey editor covers the
         * row and not just the strip below the swatch.
         */
        ImGui::SetCursorScreenPos(inlineTopRight ? cursor : ImVec2(origin.x, origin.y + rowHeight));

        bool changed = false;
        bool extrasChanged = false;

        /*
         * What the picker can edit: the row's own colour, then every Color among
         * the extras, as tabs. `edited` is bound once per frame, so on the frame
         * a tab is clicked the body still draws the previous tab's colour.
         */
        constexpr int MAX_TABS = 4;
        ColorValue* tabColors[MAX_TABS] = { value };
        const char* tabNames[MAX_TABS]  = { "Colour" };
        int         tabCount = 1;
        int         extraRowCount = 0;
        for (int i = 0; i < extrasCount; ++i)
        {
            if (Hidden(extras[i]))
                continue;
            if (extras[i].type != ControlType::Color)
                ++extraRowCount;
            else if (tabCount < MAX_TABS)
            {
                tabColors[tabCount] = static_cast<ColorValue*>(extras[i].value);
                tabNames[tabCount++] = extras[i].label;
            }
        }
        const bool  open = pickerState.ownerId == popupId;
        if (open && pickerState.tab > 0 &&
            (pickerState.tab >= tabCount || tabColors[pickerState.tab] != pickerState.tabColor))
        {
            /* Stay on the same colour where it moved to, or on the row's own once it is hidden. */
            pickerState.tab = tabCount - 1;
            while (pickerState.tab > 0 && tabColors[pickerState.tab] != pickerState.tabColor)
                --pickerState.tab;
            if (pickerState.tab == 0)
            {
                pickerState.stop = 0;
                pickerState.editing = false;
                AdoptStop(color);
            }
        }
        ColorValue& edited = *tabColors[open && pickerState.tab < tabCount ? pickerState.tab : 0];

        /*
         * The panel has no layout engine: its height is added up by hand from
         * the rows the current mode will show, because SetNextWindowSize has to
         * be called before BeginPopup. The body below reads edited.mode live, so
         * on the frame a mode chip is clicked the two disagree for one frame.
         * Switching to Pulse adds a speed row this sum never budgeted for, and
         * the recent-swatch row spills past the panel background until the next
         * frame catches up.
         */
        const int   stopCount  = COLOR_MODE_STOP_COUNTS[edited.mode < 0 || edited.mode > 3
                                                            ? 0 : edited.mode];
        const float panelWidth = Scaled(POPUP_WIDTH);
        const float innerWidth = panelWidth - Scaled(POPUP_PADDING) * 2.0f;
        const float row = Scaled(POPUP_ROW_HEIGHT), gap = Scaled(POPUP_GAP);
        const float pickerHeight =
            Scaled(POPUP_HEADER_HEIGHT) +
            (tabCount > 1 ? row + gap : 0.0f) + row + gap +                 /* colour tabs, mode */
            (stopCount > 1 ? row + gap : 0.0f) + (edited.mode == 3 ? row + gap : 0.0f) +
            Scaled(PICKER_FIELD_HEIGHT) + gap + Scaled(STRIP_HEIGHT) + gap + Scaled(STRIP_HEIGHT) + gap +
            row + gap + row + gap +                                         /* H S V, hex */
            Scaled(SWATCH_HEIGHT) + Scaled(POPUP_PADDING) +                 /* recent */
            (extraRowCount == 0 ? 0.0f : gap * 2.0f);
        /* The extras get what the screen has left under that, and scroll in it when they need more. */
        const float extrasHeight = extraRowCount == 0 ? 0.0f
            : std::fmin(open && pickerState.extrasHeight > 0.0f
                            ? pickerState.extrasHeight
                            : extraRowCount * (Scaled(layout.rowHeight) + Scaled(layout.controlGap)) -
                                  Scaled(layout.controlGap),
                        std::fmax(ImGui::GetIO().DisplaySize.y - Scaled(8.0f) - pickerHeight, Scaled(layout.rowHeight) * 3.0f));
        const float panelHeight = pickerHeight + extrasHeight;

        /* Under the swatch, right edges level, but kept on screen: with extras the panel is tall. */
        ImVec2 panelPos(swatchMax.x - panelWidth, swatchMax.y + Scaled(4.0f));
        const float screenBottom = ImGui::GetIO().DisplaySize.y - Scaled(4.0f);
        if (panelPos.y + panelHeight > screenBottom)
            panelPos.y = screenBottom - panelHeight;
        if (panelPos.y < 0.0f)
            panelPos.y = 0.0f;
        if (panelPos.x < 0.0f)
            panelPos.x = 0.0f;
        ImGui::SetNextWindowPos(panelPos);
        ImGui::SetNextWindowSize(ImVec2(panelWidth, panelHeight));
        /*
         * Pushed on both paths and popped once after the if/else, so there must
         * be no early return anywhere between here and that pop. One added
         * inside the popup body leaves the style stack unbalanced, which trips
         * ImGui's end-of-frame assert in debug and silently mis-pads every
         * window submitted afterwards in release.
         */
        const ImVec2 cardPadding = ImGui::GetStyle().WindowPadding;
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
                /*
         * NoBackground because the body below is hand-drawn at
         * Scaled(panelRadius), while ImGui would fill the identical rect first
         * at style.PopupRounding, which tracks cardRadius. The two are on
         * different Style sliders and can never agree, so ImGui's opaque fill
         * would survive in all four corners outside the arc we stroke: exactly
         * the wedge rounding the body to panelRadius was meant to remove.
         */
        if (ImGui::BeginPopup("##picker", ImGuiWindowFlags_NoBackground))
        {
            /*
             * The popup can outlive the click that opened it (ImGui restores an
             * open popup across frames), so re-seed if some other ColorSwatch
             * has taken the state in the meantime.
             */
            if (pickerState.ownerId != popupId)
            {
                pickerState.owner = value;
                pickerState.ownerId = popupId;
                pickerState.stop = 0;
                pickerState.tab = 0;
                AdoptStop(edited);
            }

            ImDrawList*  popupDrawList = ImGui::GetWindowDrawList();
            const ImVec2 windowTopLeft = ImGui::GetWindowPos();
            const ImVec2 windowBottomRight = ImVec2(windowTopLeft.x + panelWidth,
                                                    windowTopLeft.y + panelHeight);
            PopupFrame(popupDrawList, windowTopLeft, windowBottomRight); /* the config popup's card and shadow */

            char caption[48];
            std::snprintf(caption, sizeof(caption), "%s", label);
            for (char* letter = caption; *letter; ++letter)
                *letter = static_cast<char>(std::toupper(static_cast<unsigned char>(*letter)));
            ImFont* capsFont = Panel::GetFonts().groupHeader;
            ImFont* monoFont = Panel::GetFonts().monospace;
            const float contentLeft = windowTopLeft.x + Scaled(POPUP_PADDING);
            popupDrawList->AddText(capsFont, capsFont->FontSize,
                                   ImVec2(contentLeft, windowTopLeft.y + Scaled(13.0f)), TEXT_CARD_TITLE, caption);
            float rowTop = windowTopLeft.y + Scaled(POPUP_HEADER_HEIGHT);

            /* ---- colour tabs, only when the extras bring colours of their own ---- */
            if (tabCount > 1)
            {
                const int tab = Segments("##tabs", ImVec2(contentLeft, rowTop),
                                         ImVec2(contentLeft + innerWidth, rowTop + row), tabNames, tabCount,
                                         pickerState.tab);
                if (tab >= 0 && tab != pickerState.tab)
                {
                    /* An external write to PickerState, like a stop change: adopt the new colour. */
                    pickerState.tab = tab;
                    pickerState.tabColor = tabColors[tab];
                    pickerState.stop = 0;
                    AdoptStop(*tabColors[tab]);
                }
                rowTop += row + gap;
            }

            /* ---- mode ---- */
            {
                const int mode = Segments("##mode", ImVec2(contentLeft, rowTop),
                                          ImVec2(contentLeft + innerWidth, rowTop + row), COLOR_MODE_NAMES, 4,
                                          edited.mode);
                if (mode >= 0 && mode != edited.mode)
                {
                    edited.mode = mode;
                    if (pickerState.stop >= COLOR_MODE_STOP_COUNTS[mode])
                    {
                        pickerState.stop = 0;
                        AdoptStop(edited);
                    }
                    changed = true;
                }
                rowTop += row + gap;
            }

            /* ---- stop, only when the mode has more than one: each marked in its own colour ---- */
            if (stopCount > 1)
            {
                static const char* const STOP_LABELS[] = { "1", "2", "3" };
                ImU32 marks[3];
                for (int i = 0; i < stopCount; ++i)
                    marks[i] = Pack(StopOf(edited, i));
                const int stop = Segments("##stops", ImVec2(contentLeft, rowTop),
                                          ImVec2(contentLeft + innerWidth, rowTop + row), STOP_LABELS, stopCount,
                                          pickerState.stop, marks);
                if (stop >= 0 && stop != pickerState.stop)
                {
                    pickerState.stop = stop;
                    AdoptStop(edited);
                }
                rowTop += row + gap;
            }

            /* ---- pulse speed ---- */
            if (edited.mode == 3)
            {
                const ImVec2 barTopLeft(contentLeft, rowTop);
                const ImVec2 barBottomRight(contentLeft + innerWidth, rowTop + row);
                float speedFraction = (edited.speed - 0.1f) / 9.9f;
                if (DragArea("##speed", barTopLeft, barBottomRight, &speedFraction, nullptr))
                {
                    edited.speed = 0.1f + speedFraction * 9.9f;
                    changed = true;
                }
                const float radius = Scaled(7.0f);
                popupDrawList->AddRectFilled(barTopLeft, barBottomRight, SUNKEN_BG, radius);
                popupDrawList->AddRectFilled(barTopLeft, ImVec2(barTopLeft.x + innerWidth * Saturate(speedFraction), barBottomRight.y),
                                             Mix(SUNKEN_BG, accent, 0.55f), radius);
                popupDrawList->AddRect(barTopLeft, barBottomRight, INPUT_RING, radius);
                char speedText[24];
                std::snprintf(speedText, sizeof(speedText), "Pulse  %.1f / s", static_cast<double>(edited.speed));
                popupDrawList->AddText(monoFont, monoFont->FontSize,
                                       ImVec2(barTopLeft.x + Scaled(9.0f), barTopLeft.y + (row - monoFont->FontSize) * 0.5f),
                                       TEXT_STRONG, speedText);
                rowTop += row + gap;
            }

            /* ---- saturation (across) by brightness (down), in the hue ---- */
            const float  fieldRadius = Scaled(7.0f);
            const ImVec2 svMin(contentLeft, rowTop);
            const ImVec2 svMax(contentLeft + innerWidth, rowTop + Scaled(PICKER_FIELD_HEIGHT));
            if (DragArea("##sv", svMin, svMax, &pickerState.saturation, &pickerState.value))
            {
                pickerState.value = 1.0f - pickerState.value;
                changed = true;
            }
            const ImU32 hueColor = Opaque(pickerState.hue, 1.0f, 1.0f);
            popupDrawList->AddRectFilledMultiColor(svMin, svMax, Hex(0xFFFFFF), hueColor, hueColor, Hex(0xFFFFFF));
            popupDrawList->AddRectFilledMultiColor(svMin, svMax, Hex(0x000000, 0), Hex(0x000000, 0), Hex(0x000000), Hex(0x000000));
            RoundOff(popupDrawList, svMin, svMax, fieldRadius);
            popupDrawList->AddRect(svMin, svMax, IM_COL32(255, 255, 255, 18), fieldRadius);
            const ImU32  solidColor = Opaque(pickerState.hue, pickerState.saturation, pickerState.value);
            const ImVec2 marker(svMin.x + (svMax.x - svMin.x) * pickerState.saturation,
                                svMin.y + (svMax.y - svMin.y) * (1.0f - pickerState.value));
            popupDrawList->AddCircleFilled(marker, Scaled(7.0f), solidColor, 20);
            popupDrawList->AddCircle(marker, Scaled(7.0f), Hex(0xFFFFFF), 20, Scaled(2.0f));
            popupDrawList->AddCircle(marker, Scaled(8.5f), IM_COL32(0, 0, 0, 90), 20, Scaled(1.0f));

            /* A round knob riding a pill bar, filled with what the bar is at that point. */
            const auto knob = [&](float x, ImVec2 barMin, ImVec2 barMax, ImU32 fill) {
                const float  half = Scaled(5.0f);
                const ImVec2 min(x - half, barMin.y - Scaled(3.0f)), max(x + half, barMax.y + Scaled(3.0f));
                popupDrawList->AddRectFilled(ImVec2(min.x - 1.0f, min.y - 1.0f), ImVec2(max.x + 1.0f, max.y + 1.0f), IM_COL32(0, 0, 0, 90), half + 1.0f);
                popupDrawList->AddRectFilled(min, max, Hex(0xFFFFFF), half);
                popupDrawList->AddRectFilled(ImVec2(min.x + Scaled(2.0f), min.y + Scaled(2.0f)),
                                             ImVec2(max.x - Scaled(2.0f), max.y - Scaled(2.0f)), fill, half - Scaled(2.0f));
            };

            /* ---- hue ---- */
            rowTop = svMax.y + gap;
            const float  barRadius = Scaled(STRIP_HEIGHT) * 0.5f;
            const ImVec2 hueMin(contentLeft, rowTop);
            const ImVec2 hueMax(contentLeft + innerWidth, rowTop + Scaled(STRIP_HEIGHT));
            if (DragArea("##hue", ImVec2(hueMin.x, hueMin.y - Scaled(3.0f)), ImVec2(hueMax.x, hueMax.y + Scaled(3.0f)), &pickerState.hue, nullptr))
                changed = true;
            const float segmentWidth = (hueMax.x - hueMin.x) / 6.0f;
            for (int i = 0; i < 6; ++i)
            {
                const ImU32 leftColor  = Opaque(i / 6.0f, 1.0f, 1.0f);
                const ImU32 rightColor = Opaque((i + 1) / 6.0f, 1.0f, 1.0f);
                popupDrawList->AddRectFilledMultiColor(ImVec2(hueMin.x + segmentWidth * i, hueMin.y),
                                                       ImVec2(hueMin.x + segmentWidth * (i + 1), hueMax.y),
                                                       leftColor, rightColor, rightColor, leftColor);
            }
            RoundOff(popupDrawList, hueMin, hueMax, barRadius);
            knob(hueMin.x + (hueMax.x - hueMin.x) * pickerState.hue, hueMin, hueMax, hueColor);

            /* ---- opacity ---- */
            rowTop = hueMax.y + gap;
            const ImVec2 alphaMin(contentLeft, rowTop);
            const ImVec2 alphaMax(contentLeft + innerWidth, rowTop + Scaled(STRIP_HEIGHT));
            if (DragArea("##alpha", ImVec2(alphaMin.x, alphaMin.y - Scaled(3.0f)), ImVec2(alphaMax.x, alphaMax.y + Scaled(3.0f)), &pickerState.alpha, nullptr))
                changed = true;
            Checkerboard(popupDrawList, alphaMin, alphaMax, Scaled(4.0f));
            popupDrawList->AddRectFilledMultiColor(alphaMin, alphaMax, solidColor & 0x00FFFFFFu, solidColor, solidColor,
                                                   solidColor & 0x00FFFFFFu);
            RoundOff(popupDrawList, alphaMin, alphaMax, barRadius);
            knob(alphaMin.x + (alphaMax.x - alphaMin.x) * pickerState.alpha, alphaMin, alphaMax,
                 (solidColor & 0x00FFFFFFu) | (ImU32(pickerState.alpha * 255.0f + 0.5f) << 24));

            if (changed)
                PublishStop(edited);

            /* A number field: a sunken box with the text inside, no frame of ImGui's own. */
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0, 0));
            ImGui::PushStyleColor(ImGuiCol_FrameBg, 0);
            ImGui::PushStyleColor(ImGuiCol_Text, TEXT_STRONG);
            ImGui::PushFont(monoFont);
            const auto field = [&](ImVec2 min, ImVec2 max) {
                FramedRect(popupDrawList, min, max, SUNKEN_BG, INPUT_RING);
                ImGui::SetCursorScreenPos(ImVec2(min.x + Scaled(8.0f), min.y + (max.y - min.y - monoFont->FontSize) * 0.5f));
                ImGui::SetNextItemWidth(max.x - min.x - Scaled(12.0f));
            };
            bool typing = false;

            /* ---- H S V: the hue in degrees, saturation and brightness in percent ---- */
            rowTop = alphaMax.y + gap;
            {
                popupDrawList->AddText(monoFont, monoFont->FontSize, ImVec2(contentLeft, rowTop + (row - monoFont->FontSize) * 0.5f),
                                       TEXT_DIM, "HSV");
                const float boxWidth = Scaled(54.0f), boxGap = Scaled(5.0f);
                float* const targets[3] = { &pickerState.hue, &pickerState.saturation, &pickerState.value };
                const float  scales[3] = { 360.0f, 100.0f, 100.0f };
                static const char* const IDS[3] = { "##hsvh", "##hsvs", "##hsvv" };
                for (int i = 0; i < 3; ++i)
                {
                    const ImVec2 min(contentLeft + innerWidth - (boxWidth + boxGap) * (3 - i) + boxGap, rowTop);
                    const ImVec2 max(min.x + boxWidth, rowTop + row);
                    field(min, max);
                    int number = int(std::lround(*targets[i] * scales[i]));
                    if (ImGui::InputScalar(IDS[i], ImGuiDataType_S32, &number, nullptr, nullptr, "%d"))
                    {
                        *targets[i] = Saturate(float(number) / scales[i]);
                        changed = true;
                    }
                    typing |= ImGui::IsItemActive();
                    if (ImGui::IsItemHovered() && !ImGui::IsItemActive() && ImGui::GetIO().MouseWheel != 0.0f)
                    {
                        *targets[i] = Saturate(*targets[i] + ImGui::GetIO().MouseWheel / scales[i]);
                        changed = true;
                    }
                }
                if (changed)
                    PublishStop(edited);
                rowTop += row + gap;
            }

            /* ---- hex, copy, paste ---- */
            const float* liveStop = StopOf(edited, pickerState.stop);
            pickerState.format = 0;
            if (!pickerState.editing)
                FormatValue(liveStop, pickerState.format, pickerState.text, sizeof(pickerState.text));
            const float iconSize = row;
            const ImVec2 fieldMin(contentLeft, rowTop);
            const ImVec2 fieldMax(contentLeft + innerWidth - (iconSize + Scaled(5.0f)) * 2.0f, rowTop + row);
            field(fieldMin, fieldMax);
            ImGui::InputText("##value", pickerState.text, sizeof(pickerState.text));
            if (ImGui::IsItemActivated())
            {
                pickerState.editTab = pickerState.tab;
                pickerState.editStop = pickerState.stop;
            }
            /* While the field has focus the text is the user's: don't overwrite it with the live colour. */
            pickerState.editing = ImGui::IsItemActive();
            if (ImGui::IsItemDeactivatedAfterEdit())
            {
                /*
                 * Into the tab and stop it was typed for: clicking another chip commits the text on that same click,
                 * after the chip had already moved the selection (red typed for stop 1 landed in stop 2).
                 */
                float parsed[4];
                ColorValue& target = *tabColors[pickerState.editTab < tabCount ? pickerState.editTab : 0];
                if (ParseColor(pickerState.text, parsed))
                {
                    float* stopRgba = StopOf(target, pickerState.editStop);
                    for (int i = 0; i < 4; ++i)
                        stopRgba[i] = parsed[i];
                    if (&target == &edited && pickerState.editStop == pickerState.stop)
                        AdoptStop(edited);
                    changed = true;
                }
            }
            ImGui::PopFont();
            ImGui::PopStyleColor(2);
            ImGui::PopStyleVar();
            pickerState.editing |= typing;

            const ImVec2 copyMin(fieldMax.x + Scaled(5.0f), rowTop), copyMax(copyMin.x + iconSize, rowTop + row);
            if (IconButton("##copy", copyMin, copyMax, false))
            {
                char clipText[32];
                FormatValue(liveStop, 0, clipText, sizeof(clipText));
                ImGui::SetClipboardText(clipText);
            }
            const ImVec2 pasteMin(copyMax.x + Scaled(5.0f), rowTop), pasteMax(pasteMin.x + iconSize, rowTop + row);
            if (IconButton("##paste", pasteMin, pasteMax, true))
            {
                float parsed[4];
                const char* clipboard = ImGui::GetClipboardText();
                if (clipboard && ParseColor(clipboard, parsed))
                {
                    float* stopRgba = StopOf(edited, pickerState.stop);
                    for (int i = 0; i < 4; ++i)
                        stopRgba[i] = parsed[i];
                    AdoptStop(edited);
                    changed = true;
                }
            }

            /* ---- recently used ---- */
            rowTop += row + gap;
            const float slotWidth = (innerWidth - Scaled(5.0f) * (RECENT_SLOTS - 1)) / RECENT_SLOTS;
            for (int i = 0; i < RECENT_SLOTS; ++i)
            {
                const ImVec2 slotTopLeft(contentLeft + (slotWidth + Scaled(5.0f)) * i, rowTop);
                const ImVec2 slotBottomRight(slotTopLeft.x + slotWidth, rowTop + Scaled(SWATCH_HEIGHT));
                const float  slotRadius = Scaled(4.0f);
                if (i < recentColorCount)
                {
                    ImGui::SetCursorScreenPos(slotTopLeft);
                    ImGui::PushID(300 + i);
                    ImGui::InvisibleButton("##recent", ImVec2(slotBottomRight.x - slotTopLeft.x, slotBottomRight.y - slotTopLeft.y));
                    if (ImGui::IsItemClicked())
                    {
                        const ImVec4 picked = ImGui::ColorConvertU32ToFloat4(recentColors[i]);
                        float* stopRgba = StopOf(edited, pickerState.stop);
                        stopRgba[0] = picked.x; stopRgba[1] = picked.y;
                        stopRgba[2] = picked.z; stopRgba[3] = picked.w;
                        AdoptStop(edited);
                        changed = true;
                    }
                    ImGui::PopID();
                    ColorRect(popupDrawList, slotTopLeft, slotBottomRight, recentColors[i], Scaled(4.0f));
                    RoundOff(popupDrawList, slotTopLeft, slotBottomRight, slotRadius);
                    popupDrawList->AddRect(slotTopLeft, slotBottomRight, IM_COL32(255, 255, 255, 24), slotRadius);
                }
                else
                {
                    popupDrawList->AddRectFilled(slotTopLeft, slotBottomRight, SUNKEN_BG, slotRadius);
                    popupDrawList->AddRect(slotTopLeft, slotBottomRight, INPUT_RING, slotRadius);
                }
            }

            /*
             * Filed once the gesture ends, not every frame, or a single drag
             * would fill all eight slots with shades it merely passed through.
             *
             * Testing `changed` on the release frame cannot work: the drag has
             * already gone inactive by then, so `changed` is false and the two
             * conditions are never true together. Latch instead.
             */
            if (changed)
                pickerState.dirty = true;
            if (pickerState.dirty && !ImGui::IsMouseDown(ImGuiMouseButton_Left) &&
                !pickerState.editing)
            {
                RememberColor(Pack(StopOf(edited, pickerState.stop)));
                pickerState.dirty = false;
            }

            /*
             * ---- extras: what the colour is tied to (a material, its shine) ----
             * Drawn by the same controls a card uses, at the popup's width. Kept
             * out of `changed`, which would file a recent colour for every drag
             * of a slider down here.
             */
            if (extraRowCount > 0)
            {
                rowTop += Scaled(SWATCH_HEIGHT) + Scaled(POPUP_GAP);
                popupDrawList->AddLine(ImVec2(contentLeft, rowTop),
                                       ImVec2(contentLeft + innerWidth, rowTop), RULE);
                rowTop += Scaled(POPUP_GAP);
                /* As wide as the panel, or it would cut a slider's knob off at its end stops. */
                ImGui::SetCursorScreenPos(ImVec2(windowTopLeft.x, rowTop));
                ImGui::BeginChild("##extras", ImVec2(panelWidth, extrasHeight));
                ImGui::PushItemWidth(innerWidth);
                /* A dropdown down here opens its own popup, which wants the padding this one zeroed. */
                ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, cardPadding);
                const float extrasTop = ImGui::GetCursorScreenPos().y;
                ImGui::SetCursorScreenPos(ImVec2(contentLeft, extrasTop));
                for (int i = 0; i < extrasCount; ++i)
                {
                    const Control& extra = extras[i];
                    if (Hidden(extra))
                        continue;
                    switch (extra.type)
                    {
                    case ControlType::Toggle:
                        extrasChanged |= Checkbox(extra.label, static_cast<bool*>(extra.value));
                        break;
                    case ControlType::SliderInt:
                        extrasChanged |= Slider(extra.label, static_cast<int*>(extra.value),
                                                static_cast<int>(extra.minValue),
                                                static_cast<int>(extra.maxValue), extra.unit);
                        break;
                    case ControlType::SliderFloat:
                        extrasChanged |= Slider(extra.label, static_cast<float*>(extra.value),
                                                extra.minValue, extra.maxValue, extra.decimals,
                                                extra.unit, extra.dial);
                        break;
                    case ControlType::Dropdown:
                        extrasChanged |= Dropdown(extra.label, static_cast<int*>(extra.value),
                                                  extra.options, extra.optionCount);
                        break;
                    default:
                        continue; /* Colors are the tabs above; nothing else belongs in a picker */
                    }
                    /* One full gap under each row, as between the rows of a card. */
                    const float rowBottom = ImGui::GetItemRectMax().y + Scaled(layout.controlGap);
                    const float cursorY   = ImGui::GetCursorScreenPos().y;
                    ImGui::SetCursorScreenPos(
                        ImVec2(contentLeft, cursorY > rowBottom ? cursorY : rowBottom));
                }
                ImGui::PopStyleVar();
                ImGui::PopItemWidth();
                /* Less the gap under the last row: the panel's own padding follows it. */
                pickerState.extrasHeight = ImGui::GetCursorScreenPos().y - extrasTop - Scaled(layout.controlGap);
                ImGui::SetCursorScreenPos(ImVec2(contentLeft, extrasTop + pickerState.extrasHeight));
                ImGui::EndChild();
            }

            ImGui::EndPopup();
        }
        else if (pickerState.ownerId == popupId)
        {
            /*
             * Closed. Flush anything the gesture above did not already file:
             * dismissing the popup mid-drag never reaches the release test.
             */
            if (pickerState.dirty)
                RememberColor(Pack(StopOf(edited, pickerState.stop)));
            pickerState.dirty = false;
            pickerState.owner = nullptr;
            pickerState.ownerId = 0;
            pickerState.editing = false;
        }
        ImGui::PopStyleVar();
        ImGui::PopID();
        return changed || extrasChanged;
    }
}
