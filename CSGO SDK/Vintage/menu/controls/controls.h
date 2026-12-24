#pragma once
#include "imgui.h"
#include "../vars.h"

/*
 * The whole public surface of the hand-drawn widget cluster: the card and
 * column scaffolding, six value controls, three button colourways, and the one
 * accessor that turns a ColorValue into a colour.
 *
 * This file is a header, which in C++ is the published interface and nothing
 * else. There is no `import` here: a .cpp that writes #include "controls.h"
 * has the text of this file pasted in by the preprocessor before compilation
 * starts, so what it learns is exactly the declarations below. The bodies live
 * in the .cpp files beside it (button.cpp, checkbox.cpp, slider.cpp,
 * combobox.cpp, color.cpp, group.cpp) and a caller never sees them.
 *
 * Everything below sits in `namespace menu`. A namespace is a name prefix and
 * nothing more: it stops menu::Button colliding with any other Button in the
 * program. Callers either spell the prefix or write `using namespace menu;`
 * once. It is not a class, it holds no state, and it is never instantiated.
 *
 * THE CALLING CONVENTION, which every value control obeys.
 *
 * Label first, then a pointer to the caller's own variable, then whatever
 * bounds the control needs. Those `bool*` and `int*` parameters are the part
 * a Java or JavaScript reader has no model for. `value` is not a copy of the
 * setting and not a box around it: it is the memory address of the caller's
 * variable, and the control writes straight through that address. By the time
 * the call returns the caller's variable has already changed. The closest
 * thing in JavaScript is passing an object so the callee can assign to a field
 * on it, except that here the "object" is the plain variable itself.
 *
 * The bool return therefore does not carry the new value, because the caller
 * already has it. It means "the value moved on this frame", and that is what
 * lets Panel::DrawContent fire OnChanged without keeping a shadow copy of
 * every setting to compare against.
 *
 * Nothing here takes ownership of the pointer or stores it anywhere. Each
 * control reads and writes it during the call and then forgets it, so a
 * pointer to a variable that outlives the call is safe. Nothing is garbage
 * collected, so a pointer to something already destroyed is not safe, and the
 * compiler will not catch that for you.
 *
 * Buttons are the exception in both respects: they hold no value, take no
 * pointer, and return true on mouse-press. BeginCard, EndCard and the column
 * calls return nothing at all.
 *
 * THE WIDTH CONVENTION. No value control takes a width. Each one reads
 * ImGui::CalcItemWidth(), which BeginCard has pushed to the card's inner
 * width, and lays itself out right-aligned inside that. Change the width by
 * pushing a different item width, never by passing a size.
 *
 * Deliberately not here: no geometry type is exported. A slider's rectangles
 * (Row) and the picker's HSV state (PickerState) are file-private to
 * slider.cpp and color.cpp, so nothing outside can hold a stale copy of
 * either. ColorValue belongs to vars.h. Hotkeys are not a control concept:
 * right-click-to-bind is hit-tested by Panel::DrawContent against the row
 * rectangle, not by anything in this file, which is why the cursor contract
 * below matters.
 *
 * Every control here hit-tests before it draws, and every one except Checkbox
 * restores the layout cursor to the row's natural bottom-left before
 * returning. See the per-file headers for what breaks if either is reversed.
 */
namespace menu
{
    struct Control;

    /** Width of a Checkbox's switch, for whatever shares its row. */
    constexpr float TOGGLE_TRACK_WIDTH = 32.0f;

    /**
     * Opens a titled card. Everything submitted until the matching EndCard is
     * drawn inside it, and PushItemWidth is set to the card's inner width, so
     * controls inside need no size of their own.
     *
     * Must be closed by EndCard inside the same ImGui window: a NextGridColumn
     * between the two corrupts the draw list. See EndCard in group.cpp.
     */
    void BeginCard(const char* title);

    /**
     * Closes the card and paints its background behind the content that was
     * just submitted, which is the only point at which the card's height is
     * known.
     */
    void EndCard();

    /**
     * Splits the remaining content area into `columnCount` equal columns with
     * the reference gap. Call NextGridColumn() between them and EndGrid()
     * after the last one.
     *
     * Each column is a separate ImGui child window with its own scrolling and
     * its own draw list, so a card must open and close within one column.
     */
    void BeginGrid(int columnCount, float reservedRight = 0.0f);
    void NextGridColumn();
    void EndGrid();

    /**
     * Toggle row, drawn as a sliding switch: label left, track right. Clicking
     * anywhere on the row width toggles, the label included.
     *
     * The one control that leaves the layout cursor where ImGui put it, so a
     * toggle row (and only a toggle row) picks up ImGuiStyle::ItemSpacing.y
     * after it. That is what keeps the toggle column aligned with the slider
     * and combo columns beside it.
     *
     * @param value  the caller's bool, flipped in place on a click
     * @return       true only on the frame the click landed
     */
    bool Checkbox(const char* label, bool* value);

    /**
     * Slider over a whole-number range, with `unit` appended to the readout
     * only (the click-to-edit field shows and parses the bare number).
     *
     * The knob is placed from the snapped value, so it never sits between
     * steps while the number beside it reads a whole one.
     *
     * @param value  the caller's int, written in place as the knob moves
     * @param unit   readout suffix such as "%" or " ms", "" for none
     */
    bool Slider(const char* label, int* value, int minValue, int maxValue,
                const char* unit = "");

    /**
     * Slider over a float range. `decimals` selects one of four fixed printf
     * formats and is clamped to 0..3; `unit` is readout-only, as in the whole
     * number overload above.
     *
     * `dial` draws it as a round dial instead of a bar (Control::dial): a
     * click or drag points it at the mouse, in whole degrees, and Shift turns
     * off the snap to the 8 directions.
     *
     * Two functions may share the name Slider because C++ chooses between them
     * from the argument types, exactly as Java overloads resolve. The choice is
     * made once at compile time from the type of `value`, so there is no
     * runtime dispatch and no JavaScript equivalent.
     */
    bool Slider(const char* label, float* value, float minValue, float maxValue,
                int decimals = 2, const char* unit = "", bool dial = false);

    /**
     * Single-choice dropdown. `*selectedIndex` is always a valid slot in
     * `options`: there is no "nothing selected" sentinel, and the popup closes
     * on a pick.
     *
     * An array parameter in C++ carries no length, which is why `optionCount`
     * has to travel beside it. The two consts say that neither the array's
     * entries nor the text behind them may be rewritten here. Pass a count
     * larger than the array really is and the popup reads past the end, with
     * no exception and no bounds check to stop it.
     *
     * @param selectedIndex  the caller's int, overwritten with the picked slot
     * @param optionCount    how many entries of `options` to offer
     */
    bool Dropdown(const char* label, int* selectedIndex, const char* const options[],
                  int optionCount, const char* glyphs = nullptr);

    /**
     * Like Dropdown, but `mask` is a bitmask and every option toggles its own
     * bit. The button summarises the selection rather than naming one option.
     *
     * Bit N is options[N], and the popup deliberately stays open across picks.
     * The mask reuses the same int slot Dropdown would fill with an index, so
     * config and hotkeys need no extra case, but that also means reading a
     * MultiSelect control's slot as an index gives nonsense. `optionCount`
     * must stay under 32; nothing here enforces it.
     */
    bool MultiSelect(const char* label, int* mask, const char* const options[],
                     int optionCount);

    /* A Dropdown drawn as a grid of weapon icon font glyphs; glyphs[i] stands for options[i]. */
    bool IconPicker(const char* label, int* selectedIndex, const char* const options[],
                    const char* glyphs, int optionCount);

    /**
     * Swatch on the row that previews the whole ColorValue (both gradients and
     * the pulse, not just the first stop), plus the picker popup behind it.
     */
    bool ColorSwatch(const char* label, ColorValue* value, const Control* extras = nullptr,
                     int extrasCount = 0, const ImVec2* inlineTopRight = nullptr);

    /**
     * Free-text row: label left, an editable field right. The caller's buffer
     * is edited in place, so what is typed is live immediately and there is no
     * commit step.
     *
     * The field refuses anything the .cfg format reserves ('#', '=', braces)
     * and anything outside printable ASCII, because this value is written into
     * that format verbatim and drawn with an atlas that carries Latin only.
     * See textbox.cpp for why filtering beats escaping here.
     *
     * @param value     the caller's buffer, always left null-terminated
     * @param capacity  its size in bytes, terminator included. A C array does
     *                  not carry its own length, so this has to travel beside
     *                  the pointer; passing more than the buffer really holds
     *                  is a write past the end with nothing to catch it.
     * @return          true on a frame the text changed
     */
    bool TextBox(const char* label, char* value, int capacity);

    /**
     * The colour a ColorValue shows right now: the single stop for Solid, the
     * first stop for the gradients, the oscillating blend for Pulse.
     *
     * Pulse is evaluated from ImGui::GetTime() at call time rather than from
     * stored state, so this is a function of the frame. Calling it twice in one
     * frame is free and agrees with itself; caching the result across frames
     * freezes the pulse.
     *
     * @param value  a borrowed read-only view of the caller's ColorValue. The
     *               & means no copy is made however large the struct grows,
     *               and the const means this function cannot write back
     *               through it.
     * @return       the resolved colour packed into one 32-bit ImU32, the form
     *               every ImGui draw call wants
     */
    ImU32 ResolveColor(const ColorValue& value);

    /**
     * Footer and modal button. A zero component of `size` means "measure that
     * axis from the label".
     *
     * Unlike the value controls these advance the layout cursor normally, so
     * they can be laid out with SameLine like any ImGui button. All three
     * return true on mouse-press, not on release.
     */
    bool Button(const char* label, ImVec2 size = ImVec2(0, 0));

    /**
     * A row that opens a panel (panelrow.cpp): the label and a chevron; a click shows `rows` in a popup beside it.
     * True when one of them changed, and its id in *changedId.
     */
    bool PanelRow(const char* label, const Control* rows, int rowCount, const char** changedId = nullptr);

    /**
     * The small popups (a › panel, the ESP editor's right-click menus) dressed like the Configs popup: a soft shadow,
     * its body and double ring, and its caps title. BeginSmallPopup opens the popup by id (false: not open) and draws
     * the frame and the title; EndSmallPopup closes it. Call End only when Begin returned true.
     */
    bool BeginSmallPopup(const char* id, const char* title, float width);
    void EndSmallPopup();

    /** The small popups' frame on its own, for a popup that sizes and fills itself (the skin editor): shadow, body, ring. */
    void PopupFrame(ImDrawList* drawList, ImVec2 min, ImVec2 max);

    /** Between two rows of a small popup: the row gap with a hairline across it, as between a card's rows. */
    void SmallPopupDivider();

    /**
     * Filled accent, no ring and no hover shift: the one affirmative action.
     * Same auto-size rule and same press-not-release return as Button.
     */
    bool AccentButton(const char* label, ImVec2 size = ImVec2(0, 0));

    /**
     * Red destructive action. Also has no hover shift, by design.
     */
    bool DangerButton(const char* label, ImVec2 size = ImVec2(0, 0));
}
