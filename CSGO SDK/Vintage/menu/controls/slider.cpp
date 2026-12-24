#include "controls.h"
#include "dialmath.h"
#include "../style.h"
#include <cmath>
#include "../menu.h"

#include <cstdio>
#include <cstdlib>

/*
 * The two Slider overloads, one for whole numbers and one for floats
 * (ControlType::SliderInt and ControlType::SliderFloat), and the
 * click-to-edit numeric readout they share.
 *
 * Both public functions are thin: the work is three file-private stages that
 * must run in this order, Grab (hit test), DrawRow (paint), ReadoutField (the
 * growing edit field). The order is not stylistic. Grab has to precede the
 * painting or the whole widget renders from last frame's value and trails the
 * cursor during a drag; DrawRow has to precede ReadoutField because DrawRow is
 * the only place the readout's text is measured, and so the only place
 * Row::valueMin and Row::valueMax are filled in.
 *
 * Owns Row, the single source of truth for a row's rectangles, and Editing, the
 * one readout field that may be open anywhere in the application. Owns the
 * open/retract animation, which is one ramp run in either direction.
 *
 * The float overload can also be drawn as a round dial (GrabDial and DrawDial in
 * place of Grab and DrawRow); its angle maths is in dialmath.h.
 *
 * Not here: no fine-adjust modifier, no logarithmic mapping, and
 * no per-slider stored state at all. The Row is rebuilt every frame and the
 * fade lives in one global, which is what makes "one field at a time" a
 * structural fact rather than a rule anything has to enforce.
 *
 * The Editing here is unrelated to the PickerState of the same spirit in
 * color.cpp; they are separate globals in separate anonymous namespaces.
 */
namespace menu
{
    using namespace menu::theme;

    /*
     * A namespace with no name makes everything inside it private to this one
     * .cpp file, the way a top-level value in a JavaScript module that is never
     * exported is private to that module. No other file can name Row, Grab or
     * editingReadout, let alone call them.
     */
    namespace
    {
        /**
         * Where one slider row lives on screen.
         *
         * Computed once, then shared by the interaction and the drawing so the
         * two can never disagree about which rectangle they are talking about.
         */
        struct Row
        {
            /** Top-left corner of the label line. */
            ImVec2 origin;
            /** Top-left corner of the track, or of the square around a dial. */
            ImVec2 barMin;
            /** Bottom-right corner of the same. */
            ImVec2 barMax;
            /**
             * Top-left corner of the numeric readout, which doubles as a button.
             *
             * Zero until DrawRow has measured the text: hit-test it before then
             * and the rect is (0,0) to (0,0), so the field never opens from the
             * number and on some layouts opens from the corner of the screen
             * instead.
             */
            ImVec2 valueMin;
            /** Bottom-right corner of the readout, filled in beside valueMin. */
            ImVec2 valueMax;
            /** Full row width, taken from ImGui::CalcItemWidth. */
            float  width;
        };

        /**
         * The readout the user has clicked into, identified by the address of
         * the value it edits. One at a time, so a single slot is enough.
         */
        struct Editing
        {
            /**
             * Compared for identity and never dereferenced. It cannot be: the
             * int and the float overload both funnel int* and float* through
             * this same const void* and the type is not recorded anywhere.
             *
             * A void* is C++ for "a pointer to something, and the type has been
             * erased". Java would reach for Object plus instanceof; here there
             * is no instanceof to fall back on, so comparing the address is the
             * only operation left that is safe.
             */
            const void* owner = nullptr;
            /** The last frame the open field was drawn. A row that stops being drawn never reports its text as done. */
            int frame = 0;
            /**
             * What the user has typed so far, in a fixed 24-character buffer
             * rather than a growable string. Nothing in this file allocates, so
             * an over-long entry is truncated by snprintf instead of growing.
             */
            char  text[24] = "";
            /** 0 is the plain number, 1 the open field. Animated both ways. */
            float fade = 0.0f;

            /**
             * Committed, but still on screen shrinking back to the number. The
             * owner is held until the ramp reaches zero, or the field would
             * vanish on the frame it is committed and there would be nothing
             * left to animate.
             */
            bool  closing = false;
        };

        /**
         * The one readout field open anywhere in the application.
         *
         * A variable declared at file scope like this exists for the whole run
         * of the program, not for the length of a call, which is what makes
         * "only one field at a time" a fact about the storage rather than a
         * rule anything has to police.
         */
        Editing editingReadout;

        /** How fast the field grows and retracts, in fade units per second. */
        constexpr float FADE_SPEED = 8.0f;

        /** The value box at the row's end, design pixels: wide enough for "-180°". */
        constexpr float VALUE_BOX = 46.0f;
        /** The extra height a row takes for its track line, under the label. */
        constexpr float STACK_EXTRA = 16.0f;

        /** A dial's diameter and the radius of the handle on its rim, design pixels. */
        constexpr float DIAL_SIZE   = 72.0f;
        constexpr float DIAL_HANDLE = 5.0f;

        /** Clamps to the 0..1 range every fraction in this file is measured in. */
        float Saturate(float value)
        {
            return value < 0.0f ? 0.0f : (value > 1.0f ? 1.0f : value);
        }

        /**
         * Reserves the row and reports where the user is grabbing the track, as
         * a fraction of its width.
         *
         * This runs BEFORE anything is drawn on purpose. Draw first and the
         * track, the knob and the numeric readout all render from the value the
         * mouse had last frame, so the whole widget trails the cursor.
         *
         * The & on the last two parameters is C++ for "the caller's own
         * variable, not a copy of it": assigning to them here writes straight
         * into the caller's Row and float. It is how one C++ function hands
         * back more than one thing, and Java has no equivalent.
         *
         * @param row       filled in with this row's rectangles
         * @param fraction  written only while the track is actually held
         * @return          true while the user is dragging the track
         */
        bool Grab(const void* id, Row& row, float& fraction)
        {
            // label and value on the first line, the track the full width of the row under them. (A one-line layout
            // with the track beside the label was tried: no menu column is wide enough to give it a usable track)
            row.width  = ImGui::CalcItemWidth();
            row.origin = ImGui::GetCursorScreenPos();
            const float rowHeight = Scaled(layout.rowHeight);
            const float barLeft  = row.origin.x;
            const float barRight = row.origin.x + row.width;
            const float barTop   = std::floor(row.origin.y + rowHeight + Scaled(STACK_EXTRA) * 0.5f - Scaled(layout.trackHeight));
            row.barMin = ImVec2(barLeft, barTop);
            row.barMax = ImVec2(barRight, row.barMin.y + Scaled(layout.trackHeight));

            // grab area centred on the track, no taller than the space the row reserves under the label, so it never
            // pushes the next row down
            const float grabHeight = Scaled(STACK_EXTRA) + Scaled(layout.trackHeight);
            ImGui::SetCursorScreenPos(ImVec2(row.barMin.x - Scaled(4.0f), (row.barMin.y + row.barMax.y - grabHeight) * 0.5f));
            ImGui::PushID(id); // the value's address, not the label: a label may change mid-drag
            ImGui::InvisibleButton("##track", ImVec2(barRight - barLeft + Scaled(8.0f), grabHeight));
            ImGui::PopID();
            if (!ImGui::IsItemActive())
                return false;

            const float span = row.barMax.x - row.barMin.x > 1.0f ? row.barMax.x - row.barMin.x : 1.0f;
            fraction = Saturate((ImGui::GetIO().MousePos.x - row.barMin.x) / span);
            return true;
        }

        /**
         * Grab for a dial: reserves the row and, while the circle is held,
         * points `degrees` at the mouse.
         */
        bool GrabDial(const void* id, Row& row, float& degrees)
        {
            row.width  = ImGui::CalcItemWidth();
            row.origin = ImGui::GetCursorScreenPos();
            const float size = std::floor(Scaled(DIAL_SIZE));
            row.barMin = ImVec2(std::floor(row.origin.x + (row.width - size) * 0.5f),
                                std::floor(row.origin.y + Scaled(layout.rowHeight)));
            row.barMax = ImVec2(row.barMin.x + size, row.barMin.y + size);

            // reaches past the rim by the handle's radius, so all of the handle can be grabbed
            const float reach = Scaled(DIAL_HANDLE);
            ImGui::SetCursorScreenPos(ImVec2(row.barMin.x - reach, row.barMin.y - reach));
            ImGui::PushID(id);
            ImGui::InvisibleButton("##dial", ImVec2(size + reach * 2.0f, size + reach * 2.0f));
            ImGui::PopID();
            if (!ImGui::IsItemActive())
                return false;

            const ImGuiIO& io = ImGui::GetIO();
            degrees = DialAngle(io.MousePos.x - (row.barMin.x + row.barMax.x) * 0.5f,
                                io.MousePos.y - (row.barMin.y + row.barMax.y) * 0.5f, !io.KeyShift);
            return true;
        }

        /**
         * Draws the number in the box row.valueMin..valueMax, against its right
         * edge or centred in it. Nothing while its field is open.
         */
        void DrawReadout(const Row& row, const char* valueText, bool centred, bool editing)
        {
            ImDrawList* drawList = ImGui::GetWindowDrawList();
            ImFont*     monoFont = Panel::GetFonts().monospace;

            const float valueWidth =
                monoFont->CalcTextSizeA(monoFont->FontSize, FLT_MAX, 0.0f, valueText).x;
            const float spare      = row.valueMax.x - row.valueMin.x - valueWidth;
            const float valueRight = row.valueMax.x - (centred ? std::floor(spare * 0.5f) : 0.0f);

            /*
             * The readout is a bare rectangle tested against the mouse, not a
             * submitted ImGui item, so it has no id of its own to key a ramp
             * on. The most recently submitted item is the track InvisibleButton
             * that Grab or GrabDial put down, nothing between there and here submits
             * another, and no other ramp claims that id, so it serves as this
             * row's. Submit an ImGui item anywhere between the two and the ramp
             * is filed under that item instead, which two rows can then share:
             * hover one number and both brighten.
             *
             * Asked for on EVERY frame the row is drawn, including the frames
             * the edit field is open, which is why it sits above that branch
             * rather than inside it. A ramp only advances on the frames it is
             * asked about: left inside, it would freeze at whatever it held
             * when the field opened, and the number would come back at full
             * hover brightness when the field retracted with the pointer
             * somewhere else entirely.
             *
             * The IsWindowHovered term is the same shield ReadoutField needs,
             * for the same reason: IsMouseHoveringRect clips against the
             * CURRENT window only and never asks which window the mouse is
             * actually over, so a dropdown popup or a modal parked across this
             * row does not stop the rect from reporting a hit. Without it the
             * number lights up and grows its hairline through whatever is
             * covering it, advertising a click target that belongs to the
             * overlay.
             */
            const float hoverAmount =
                HoverFade(ImGui::GetItemID(),
                          !editing && ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows |
                                                   ImGuiHoveredFlags_NoPopupHierarchy) &&
                              ImGui::IsMouseHoveringRect(row.valueMin, row.valueMax));

            if (!editing)
            {
                drawList->AddText(monoFont, monoFont->FontSize,
                                  ImVec2(valueRight - valueWidth, row.valueMax.y - monoFont->FontSize),
                                  Mix(TEXT_STRONG, TEXT_TITLE, hoverAmount), valueText);

                /*
                 * A hairline under the number on hover: the only hint that the
                 * readout is not just a label. It rides the same ramp as the
                 * text, resting at TEXT_DIM with the alpha taken out, since its
                 * resting state is nothing drawn rather than a second colour.
                 * Left as a hard on/off it would snap in under a number that is
                 * still fading. AddLine discards a fully transparent colour, so
                 * an untouched row still costs nothing.
                 */
                drawList->AddLine(ImVec2(valueRight - valueWidth, row.valueMax.y),
                                  ImVec2(valueRight, row.valueMax.y),
                                  Mix(TEXT_DIM & 0x00FFFFFFu, TEXT_DIM, hoverAmount));
            }
        }

        /**
         * Draws label, readout, track, fill and knob.
         *
         * `fraction` is derived from the value being shown, so the knob always
         * sits on the number beside it.
         *
         * The readout is skipped while its field is open, and its rectangle is
         * written back into `row` so the caller can put the field exactly there.
         *
         * @param row      read for its geometry, and written where the readout
         *                 was measured
         * @param editing  true while this row's field is open
         */
        void DrawRow(Row& row, const char* label, const char* valueText, float fraction,
                     bool editing)
        {
            ImDrawList* drawList = ImGui::GetWindowDrawList();

            const float rowHeight = Scaled(layout.rowHeight);
            const float textTop   = std::floor(row.origin.y + (rowHeight - ImGui::GetFontSize()) * 0.5f);
            drawList->AddText(ImVec2(row.origin.x, textTop), TEXT_LABEL, label);

            row.valueMin = ImVec2(row.origin.x + row.width - Scaled(VALUE_BOX), textTop);
            row.valueMax = ImVec2(row.origin.x + row.width, textTop + ImGui::GetFontSize());
            DrawReadout(row, valueText, false, editing);

            const float trackRadius = (row.barMax.y - row.barMin.y) * 0.5f;
            drawList->AddRectFilled(row.barMin, row.barMax, Hex(0x272C37), trackRadius);

            const float knobRadius = Scaled(layout.knobWidth) * 0.5f;
            const float knobX = row.barMin.x + knobRadius + (row.barMax.x - row.barMin.x - knobRadius * 2.0f) * fraction;
            if (knobX > row.barMin.x)
                drawList->AddRectFilled(row.barMin, ImVec2(knobX, row.barMax.y), accent, trackRadius);

            const ImVec2 knobCentre(knobX, (row.barMin.y + row.barMax.y) * 0.5f);
            drawList->AddCircleFilled(knobCentre, knobRadius + Scaled(3.0f), (accent & 0x00FFFFFFu) | 0x5A000000u);
            drawList->AddCircleFilled(knobCentre, knobRadius, KNOB);
            ImGui::SetCursorScreenPos(ImVec2(row.origin.x, row.origin.y + rowHeight + Scaled(STACK_EXTRA)));
        }

        /** DrawRow for a dial: label, circle, and under it the direction in words and the readout. */
        void DrawDial(Row& row, const char* label, const char* valueText, float degrees, bool editing)
        {
            ImDrawList* drawList = ImGui::GetWindowDrawList();
            const float fontSize = ImGui::GetFontSize();
            drawList->AddText(ImVec2(row.origin.x, std::floor(row.origin.y + (Scaled(layout.rowHeight) - fontSize) * 0.5f)),
                              TEXT_LABEL, label);

            const ImVec2 centre((row.barMin.x + row.barMax.x) * 0.5f, (row.barMin.y + row.barMax.y) * 0.5f);
            const float  radius = (row.barMax.x - row.barMin.x) * 0.5f;
            const auto   at = [&](float angle, float distance) {
                const float radians = angle / DEGREES_PER_RADIAN;
                return ImVec2(centre.x + std::sin(radians) * distance, centre.y - std::cos(radians) * distance);
            };
            drawList->AddCircleFilled(centre, radius, SUNKEN_BG);
            drawList->AddCircle(centre, radius, Hex(0x272C37), 0, Scaled(1.5f));
            for (int direction = 0; direction < DIRECTION_COUNT; ++direction)
                drawList->AddLine(at(direction * DIRECTION_STEP, radius * 0.80f),
                                  at(direction * DIRECTION_STEP, radius * 0.90f), TEXT_FAINT, Scaled(1.0f));

            const ImVec2 handle = at(degrees, radius);
            drawList->AddLine(centre, handle, accent, Scaled(1.5f));
            drawList->AddCircleFilled(handle, Scaled(DIAL_HANDLE), accent);

            const char* direction = DirectionName(degrees);
            const float wordsTop  = std::floor(row.barMax.y + Scaled(8.0f));
            drawList->AddText(ImVec2(std::floor(centre.x - ImGui::CalcTextSize(direction).x * 0.5f), wordsTop),
                              TEXT_LABEL, direction);

            const float valueTop = std::floor(wordsTop + fontSize + Scaled(3.0f));
            row.valueMin = ImVec2(std::floor(centre.x - Scaled(VALUE_BOX) * 0.5f), valueTop);
            row.valueMax = ImVec2(row.valueMin.x + Scaled(VALUE_BOX), valueTop + fontSize);
            DrawReadout(row, valueText, true, editing);
            ImGui::SetCursorScreenPos(ImVec2(row.origin.x, row.valueMax.y + Scaled(4.0f)));
        }

        /**
         * Opens the field on a click, draws it while open, and reports the typed
         * text once on the frame it is committed.
         *
         * @param id       the address of the value being edited, used only as an
         *                 identity, never read through
         * @param row      a borrowed read-only view of the caller's Row. The
         *                 const& costs nothing to pass and cannot be written to,
         *                 so no copy of the geometry can drift out of date
         * @param current  the text the field opens seeded with
         * @param outText  set to the typed text on the frame it is committed
         * @return         true when `outText` holds something worth parsing
         */
        bool ReadoutField(const void* id, const Row& row, const char* current,
                          const char** outText)
        {
            // left open on a row that went away (its card hid, the menu closed): let go, or it came back later with the
            // old text, on whatever that row edits by then
            if (editingReadout.owner && ImGui::GetFrameCount() - editingReadout.frame > 1)
            {
                editingReadout.owner   = nullptr;
                editingReadout.closing = false;
            }
            if (editingReadout.owner == id)
                editingReadout.frame = ImGui::GetFrameCount();

            /*
             * The window-hovered term has to come first, because the readout is
             * the one control in the menu that is hit-tested by hand. Every
             * sibling goes through an InvisibleButton, and ImGui shields those
             * for free by refusing to make an item hovered while another window
             * is above it. IsMouseHoveringRect performs no such check: it clips
             * against the CURRENT window and stops there, so a click landing on
             * a dropdown popup or a modal that happens to cover this row opens
             * the readout editor underneath it as well. That click is consumed
             * twice, and since the panel toggle key is gated on WantTextInput,
             * the field it silently opened keeps the toggle dead until the user
             * thinks to click somewhere else.
             */
            if (editingReadout.owner != id &&
                ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows |
                                                   ImGuiHoveredFlags_NoPopupHierarchy) &&
                ImGui::IsMouseHoveringRect(row.valueMin, row.valueMax) &&
                ImGui::IsMouseClicked(ImGuiMouseButton_Left))
            {
                editingReadout.owner   = id;
                editingReadout.frame   = ImGui::GetFrameCount();
                editingReadout.closing = false;
                editingReadout.fade    = 0.0f;
                std::snprintf(editingReadout.text, sizeof(editingReadout.text), "%s", current);
                ImGui::SetKeyboardFocusHere();
            }

            /*
             * Tested after the click, not before: the focus request above only
             * survives one frame, so the InputText it is meant for has to be
             * submitted on this frame rather than the next.
             */
            if (editingReadout.owner != id)
                return false;

            /*
             * One ramp, run in whichever direction the field is going. Opening
             * and retracting are then the same animation, and the retract can
             * never look like a different effect played backwards.
             */
            const float direction = editingReadout.closing ? -1.0f : 1.0f;
            editingReadout.fade =
                Saturate(editingReadout.fade + direction * ImGui::GetIO().DeltaTime * FADE_SPEED);

            /*
             * The only place the owner is released. Clearing it on commit
             * instead deletes the field on the frame it is confirmed, leaving
             * nothing on screen to shrink, and the retract never plays.
             */
            if (editingReadout.closing && editingReadout.fade <= 0.0f)
            {
                editingReadout.owner   = nullptr;
                editingReadout.closing = false;
                return false;
            }

            /*
             * The field is an overlay, not part of the flow. Without putting the
             * cursor back, the InputText leaves it up at the readout and every
             * control after this one is laid out from there, so the whole card
             * shifts and its height changes the moment a field opens.
             */
            const ImVec2 resumeCursor = ImGui::GetCursorScreenPos();

            ImDrawList* drawList = ImGui::GetWindowDrawList();
            ImFont*     monoFont = Panel::GetFonts().monospace;

            /*
             * Four characters, because no readout declared in defs.cpp is
             * longer than four: "1000" for inventoryPatternSeed, "-180" for
             * playerListYaw, "20.0" for oliveSmoothing. The font is monospaced,
             * so one worst case sizes them all. Anything wider is empty box
             * drawing the eye to a control that is only momentarily active.
             */
            const float grownWidth =
                monoFont->CalcTextSizeA(monoFont->FontSize, FLT_MAX, 0.0f, "8888").x + Scaled(12.0f);
            const float numberWidth = row.valueMax.x - row.valueMin.x;
            const float fieldWidth  =
                numberWidth + (grownWidth - numberWidth) * editingReadout.fade;
            /*
             * Exactly the label line, not a pixel taller. Any overshoot puts
             * the frame into the row above, which on a card this dense is the
             * difference between aligned and nearly aligned.
             */
            const ImVec2 fieldMin(row.valueMax.x - fieldWidth, row.valueMin.y);
            const ImVec2 fieldMax(row.valueMax.x, row.valueMax.y);

            /*
             * Every layer fades together, outline included. FramedRect draws its
             * ring and outline opaque from the first frame, which is what made
             * the field snap into existence around a number that was fading in.
             *
             * Same face, ring and 2px radius as the colour picker's hex field,
             * so the two text inputs in the app are the same object.
             *
             * The frame settles at 30%, not solid: it should read as the row
             * making room for an editor rather than a separate widget landing
             * on top of one. The text stays fully opaque, since a translucent
             * number is just harder to read.
             */
            constexpr float FRAME_OPACITY = 0.30f;
            const auto frameAlpha =
                static_cast<unsigned>(255.0f * editingReadout.fade * FRAME_OPACITY);
            const ImU32 face = (SUNKEN_BG & 0x00FFFFFFu) | (frameAlpha << 24);
            const ImU32 ring = (INPUT_RING & 0x00FFFFFFu) | (frameAlpha << 24);
            const ImU32 edge = (OUTLINE & 0x00FFFFFFu) | (frameAlpha << 24);

            drawList->AddRectFilled(fieldMin, fieldMax, face, Scaled(cardRadius));
            drawList->AddRect(ImVec2(fieldMin.x - 1.0f, fieldMin.y - 1.0f),
                              ImVec2(fieldMax.x + 1.0f, fieldMax.y + 1.0f), ring,
                              Scaled(cardRadius));
            drawList->AddRect(fieldMin, fieldMax, edge, Scaled(cardRadius));

            if (editingReadout.closing)
            {
                ImGui::SetCursorScreenPos(resumeCursor);
                return false;
            }

            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, 0.0f));
            ImGui::PushStyleColor(ImGuiCol_FrameBg, 0);
            ImGui::PushStyleColor(ImGuiCol_Text, TEXT_TITLE);
            ImGui::PushFont(monoFont);

            ImGui::SetCursorScreenPos(
                ImVec2(fieldMin.x + Scaled(5.0f),
                       fieldMin.y + ((fieldMax.y - fieldMin.y) - monoFont->FontSize) * 0.5f));
            ImGui::SetNextItemWidth(fieldWidth - Scaled(9.0f));
            ImGui::PushID(id);
            /*
             * CharsDecimal is what keeps the parse honest, and it is the same
             * flag the bind editor's value field in hotkeys.cpp carries, so
             * the two typed-number fields in the menu accept the same
             * alphabet. Both callers below read this back with atoi or atof,
             * neither of which reports failure: without the filter a pasted
             * word commits as 0 and "nan" commits as a NaN that then fails
             * every min/max comparison and survives the clamp.
             */
            const bool entered = ImGui::InputText("##value", editingReadout.text,
                                                  sizeof(editingReadout.text),
                                                  ImGuiInputTextFlags_EnterReturnsTrue |
                                                  ImGuiInputTextFlags_CharsDecimal |
                                                  ImGuiInputTextFlags_AutoSelectAll);
            const bool done = entered || ImGui::IsItemDeactivated();
            ImGui::PopID();

            ImGui::PopFont();
            ImGui::PopStyleColor(2);
            ImGui::PopStyleVar();
            ImGui::SetCursorScreenPos(resumeCursor);

            if (!done)
                return false;

            /* Hand the text back once, then let the frame retract on its own. */
            *outText = editingReadout.text;
            editingReadout.closing = true;
            return true;
        }
    }

    /*
     * `value` is a pointer to the caller's own int, so `*value = ...` edits the
     * variable in the Settings struct itself. Nothing is copied back afterwards,
     * and the bool return only reports that the edit happened.
     */
    bool Slider(const char* label, int* value, int minValue, int maxValue, const char* unit)
    {
        const float span = static_cast<float>(maxValue - minValue);

        Row row{};
        /*
         * Seeded at zero rather than from *value, because the re-derive below
         * overwrites it unconditionally and nothing reads it before then. The
         * initialiser still has to be here: `fraction` goes into Grab by
         * reference and Grab returns without writing it whenever the track is
         * not held, so leaving it uninitialised would hand the next reader an
         * indeterminate float.
         */
        float fraction = 0.0f;
        bool  changed  = false;

        if (Grab(value, row, fraction))
        {
            const int grabbed = minValue + static_cast<int>(fraction * span + 0.5f);
            changed = (grabbed != *value);
            *value  = grabbed;
        }

        /*
         * Re-derive from the value actually held, so the knob snaps to whole
         * steps with the readout instead of floating between them. The float
         * overload deliberately skips this: there is no rounding there to
         * disagree with.
         */
        fraction = span > 0.0f ? (*value - minValue) / span : 0.0f;

        char readoutText[32];
        std::snprintf(readoutText, sizeof(readoutText), "%d%s", *value, unit);
        /*
         * `&& !editingReadout.closing` is what keeps the number drawn underneath
         * the frame for the whole retract. Pass a plain owner test and the
         * readout shrinks into an empty gap and pops back at the end.
         */
        DrawRow(row, label, readoutText, fraction,
                editingReadout.owner == value && !editingReadout.closing);

        /*
         * Seeded without the unit. The field parses a bare number only, so
         * showing "41%" would hand back text it cannot read again.
         */
        char plainText[24];
        std::snprintf(plainText, sizeof(plainText), "%d", *value);
        const char* typedText = nullptr;
        if (ReadoutField(value, row, plainText, &typedText))
        {
            const int parsed  = std::atoi(typedText);
            const int clamped = parsed < minValue ? minValue
                                                  : (parsed > maxValue ? maxValue : parsed);
            changed = changed || (clamped != *value);
            *value  = clamped;
        }
        return changed;
    }

    bool Slider(const char* label, float* value, float minValue, float maxValue, int decimals,
                const char* unit, bool dial)
    {
        /*
         * Indexed rather than built with a second snprintf every frame.
         *
         * `static` inside a function body does not mean a fresh local each
         * call: there is one copy of these two tables for the whole program,
         * built once, the way a private static field works in Java.
         */
        static const char* const UNIT_FORMATS[]  = { "%.0f%s", "%.1f%s", "%.2f%s", "%.3f%s" };
        static const char* const PLAIN_FORMATS[] = { "%.0f", "%.1f", "%.2f", "%.3f" };
        const int places = decimals < 0 ? 0 : (decimals > 3 ? 3 : decimals);

        const float span = maxValue - minValue;

        Row   row{};
        float fraction = span > 0.0f ? (*value - minValue) / span : 0.0f;
        bool  changed  = false;

        float grabbed = *value;
        if (dial ? GrabDial(value, row, grabbed) : Grab(value, row, fraction))
        {
            if (!dial)
                grabbed = minValue + fraction * span;
            changed = (grabbed != *value);
            *value  = grabbed;
        }

        /*
         * No re-derive of `fraction` here, unlike the int overload: the grabbed
         * value is stored exactly, so the knob is already on the number.
         */
        char readoutText[32];
        std::snprintf(readoutText, sizeof(readoutText), UNIT_FORMATS[places],
                      static_cast<double>(*value), unit);
        /* See the same test in the int overload for why `closing` is folded in. */
        const bool editing = editingReadout.owner == value && !editingReadout.closing;
        if (dial)
            DrawDial(row, label, readoutText, *value, editing);
        else
            DrawRow(row, label, readoutText, fraction, editing);

        /*
         * PLAIN_FORMATS rather than UNIT_FORMATS, for the same reason as in the
         * int overload.
         */
        char plainText[24];
        std::snprintf(plainText, sizeof(plainText), PLAIN_FORMATS[places],
                      static_cast<double>(*value));
        const char* typedText = nullptr;
        if (ReadoutField(value, row, plainText, &typedText))
        {
            const auto  parsed  = static_cast<float>(std::atof(typedText));
            const float clamped = parsed < minValue ? minValue
                                                    : (parsed > maxValue ? maxValue : parsed);
            changed = changed || (clamped != *value);
            *value  = clamped;
        }
        return changed;
    }
}
