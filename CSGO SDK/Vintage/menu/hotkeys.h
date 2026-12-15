#pragma once
#include "imgui.h"

/*
 * The keybind system, from the outside: one key, one mode and one target value
 * per control. Include this to bind, draw, describe or persist a key.
 *
 * This file is the published interface and hotkeys.cpp is the body. C++ has no
 * `import`: the `#include` above is the preprocessor literally pasting imgui.h
 * in, and every .cpp that wants a hotkey pastes this file in the same way. What
 * you see below is the promise; the code that keeps it lives in hotkeys.cpp.
 *
 * Owns the Hotkey record, and with it the split between the four fields that go
 * to disk (control, key, mode, activeValue) and the four that only exist for
 * the session (engaged, previousValue, hasPreviousValue, pressGlow).
 *
 * Owns no storage: the fixed table, the capture state machine and all the
 * drawing are in hotkeys.cpp. Owns no persistence: the keybinds block of the
 * .cfg file is read and written by config.cpp, which spells modes with
 * HOTKEY_MODE_NAMES and values with DescribeValue. Owns no modal: only the
 * small right-click editor is declared here, the list-and-detail dialog is
 * Panel::DrawHotkeyManager. The combo that opens the menu itself is unrelated.
 *
 * Nothing here refuses a ControlType::Color control; that gate is the type test
 * in Panel's row handler, backed by ReadValue and WriteValue quietly doing
 * nothing.
 */

namespace menu
{
    /*
     * A forward declaration: it tells the compiler that a type called Control
     * exists somewhere without pasting defs.h in here. That is enough to
     * declare pointers and references to it, which is all this header needs,
     * and it keeps every .cpp that includes hotkeys.h from also paying for
     * defs.h.
     */
    struct Control;

    /**
     * How a bound key drives its control.
     *
     * In Hold mode the control takes `activeValue` while the key is down, and
     * on release goes back to whatever it held immediately before the press. In
     * Toggle mode each press flips between `activeValue` and whatever the
     * control held immediately before that press.
     *
     * Both modes capture the restore target on every engaging press, not once,
     * so untoggling, editing the control by hand and pressing again restores
     * the hand-set value rather than something from minutes ago.
     */
    enum class HotkeyMode { Hold, Toggle };

    /**
     * Chip labels, and also the exact spelling stored in the .cfg file.
     *
     * The writer prints HOTKEY_MODE_NAMES[mode] and the loader compares against
     * the literal "Toggle". Renaming these to "HOLD"/"TOGGLE" makes every saved
     * Toggle hotkey load back as Hold, silently and with no parse error.
     *
     * `inline` on a variable in a header means every .cpp that pastes this file
     * in shares the one array. It is not what allows the array to sit in a
     * header: a const at namespace scope is already private to its own file in
     * C++, so without `inline` each .cpp would simply carry its own private
     * duplicate at its own address. `inline` is what collapses them into one.
     */
    inline const char* const HOTKEY_MODE_NAMES[] = { "Hold", "Toggle" };

    /**
     * One key bound to one control.
     *
     * `activeValue` is a float because it has to cover every ControlType a
     * control can be: 0 or 1 for a Toggle, an option index for a Dropdown, a
     * bitmask for a MultiSelect, the number itself for a SliderInt or a
     * SliderFloat. The Control's own `type` says how to read it back, so
     * nothing is lost. A per-type union would need a tag that duplicates
     * control->type and would have to be kept in step with it forever.
     */
    struct Hotkey
    {
        /**
         * The control this hotkey drives, borrowed from the static tables
         * BuildControls fills in, and compared by pointer: it is the identity
         * of the hotkey, not storage it owns.
         *
         * Nothing here is garbage collected. This field is a raw address, and
         * holding it does not keep the thing at that address alive. Rebuilding
         * those tables into fresh memory while hotkeys exist leaves every
         * hotkey pointing at freed memory, and Apply dereferences them all on
         * the next frame.
         */
        const Control* control = nullptr;

        /** The ImGui key code driving it, and 0 when nothing is bound yet. */
        int key = 0;

        /** Hold or Toggle. See HotkeyMode for what each one does on a press. */
        HotkeyMode mode = HotkeyMode::Hold;

        /** What the control becomes while the hotkey is engaged. */
        float activeValue = 1.0f;

        /** Toggle latched, or hold key down. Session only, never saved. */
        bool engaged = false;

        /**
         * The value to put back when the hotkey disengages. Session only, never
         * saved, and only meaningful while `hasPreviousValue` is set: Apply
         * clears that flag on every disengage, so a later Remove can never
         * write back a target that has gone stale.
         */
        float previousValue = 0.0f;
        bool  hasPreviousValue = false;

        /**
         * The press ramp, 0 to 1, that drives the keycap animation. Session
         * only, never saved.
         */
        float pressGlow = 0.0f;
    };

    namespace hotkeys
    {
        /**
         * The control's hotkey, or null when it has none.
         *
         * The pointer that comes back aims straight at the table entry, so
         * writing through it edits the stored hotkey rather than a copy. It is
         * good for this frame only: Remove compacts the table by moving the
         * tail entry into the hole, so any Hotkey* or index kept across a
         * Remove now names a different control. Panel holds
         * selectedHotkeyControl as a Control* for exactly this reason.
         */
        Hotkey* Find(const Control* control);

        /**
         * Find, or a new hotkey seeded with the opposite of where the control
         * currently sits.
         *
         * @return the hotkey, or null once the table is full or `control` is
         *         itself null
         */
        Hotkey* FindOrCreate(const Control* control);

        /**
         * Restores the control from `previousValue` if a key is still holding
         * it, then drops the slot. See the Find note about invalidation.
         */
        void Remove(const Control* control, bool restore = true); // restore: put an engaged bind's row back first

        /** How many hotkeys are currently in the table. */
        int Count();

        /**
         * The hotkey at a table position, bounds-checked, for the manager list
         * and the config writer. Same one-frame lifetime as Find.
         *
         * @return the hotkey, or null when `index` is out of range
         */
        Hotkey* At(int index);

        /**
         * Applies every hotkey to its control, and advances the press ramps.
         *
         * Call once per frame before the controls are drawn, so a key pressed
         * this frame is already reflected in what the user sees. Called
         * afterwards instead, a key lands a frame late and a Hold hotkey loses
         * to a drag on the same control, because the drag would write last.
         */
        void Apply();

        /**
         * The name to print on a keycap.
         *
         * @param useShortName swaps the long ImGui spellings for ones that fit
         *                     a narrow cap: MouseX1 becomes M4, LeftShift
         *                     becomes LSHIFT
         * @return             text owned by ImGui or by this module, never by
         *                     the caller: read it, do not free it, and do not
         *                     hold it across frames
         */
        const char* KeyName(int key, bool useShortName = false);

        /**
         * Whether a key may be assigned to a control at all.
         *
         * The single source of truth for that question, and deliberately so:
         * the capture scan in Keycap and the loader in config.cpp both ask it,
         * and before they shared it the loader accepted three keys the UI
         * refuses. A hand-written `key = MouseLeft` installed a bind that no
         * click could ever undo, because every attempt to open the editor and
         * clear it was itself the key firing the bind.
         *
         * Rejects anything outside ImGui's named-key range, both mouse buttons
         * and Escape. Escape is not unbindable by taste: capture consumes it as
         * the cancel, so a bound Escape could never be captured in the first
         * place.
         */
        bool IsBindableKey(int key);

        /**
         * Confines a value to what its control can actually hold.
         *
         * The bound is per ControlType rather than minValue/maxValue alone,
         * because only the two sliders use those: a Dropdown is an index into
         * `options`, a MultiSelect a bitmask over them, a Toggle 0 or 1.
         * Clamping a Dropdown to its (unset, so 0..0) slider range would pin
         * every dropdown bind to its first option.
         *
         * NaN comes back as the low end. It arrives here as `set = nan` in a
         * hand-edited file, and left alone it reaches the int cast in
         * WriteValue, which is undefined behaviour rather than a wrong number.
         */
        float ClampValue(const Control& control, float value);

        /**
         * Bit i set means hotkey i shares its key with another hotkey.
         *
         * Indices are positions in the table, so a mask outlives its meaning
         * the moment Remove runs. The 32-bit result is what pins
         * HOTKEY_CAPACITY at 32.
         *
         * Mode is deliberately ignored: Hold on one control and Toggle on
         * another is still a clash, because Apply runs both handlers off the
         * same keypress. Unbound entries (key == 0) never conflict.
         *
         * Recomputed from scratch on every call, and Keycap calls it for every
         * cap it draws, so the manager list pays it once per row.
         */
        unsigned ConflictMask();

        /**
         * The other control fighting over this hotkey's key, for the manager's
         * Conflict row. Null when there is no clash.
         */
        const Control* ConflictPartner(int index);

        /** The control currently waiting for a key, or null. */
        const Control* CapturingControl();

        /**
         * Whether any capture is armed. The manager uses it to swallow its own
         * close affordances, so Escape cancels the rebind instead of the
         * dialog.
         */
        bool IsCapturing();

        /**
         * Disarms and clears the frame guard. Every path that closes or leaves
         * a keybind surface calls it, or the next surface opens already armed.
         */
        void CancelCapture();

        /**
         * True once after MANAGE ALL is clicked, so the caller can open the
         * manager. One-shot: reading it clears it.
         */
        bool TakeManagerRequest();

        /**
         * Which control the manager should select. The take above does not
         * clear it, so read it in the same frame the flag comes back true;
         * later it names whichever control last used MANAGE ALL, which after a
         * Remove may have no hotkey at all.
         */
        const Control* ManagerRequestControl();

        /**
         * The keycap, and the one place key capture lives: clicking it arms,
         * the next frame's keypress binds, Escape cancels.
         *
         * The seat well is drawn in the 3px band below `bottomRight` and the
         * hit rect covers it, so callers have to budget height plus 3.
         *
         * @param id           ImGui id for the invisible button under the cap
         * @param topLeft      top left corner of the cap face
         * @param bottomRight  bottom right corner of the cap face
         *
         * There is deliberately no `outside` colour parameter, though the shape
         * of the drawing code invites one. It had one, every caller chose a
         * surface colour for it thoughtfully, and nothing could ever read it:
         * the carved bottom corners land inside the seat well rather than on
         * the caller's surface, so SUNKEN_BG is the only correct value and it
         * is hardcoded. Adding the parameter back puts two pale notches under
         * every bound cap.
         *
         * @param isLarge      true for the big editor and detail cap: only
         *                     those physically seat, the 52x16 caps in the
         *                     manager list change colour but never move
         */
        void Keycap(const char* id, const Control* control, ImVec2 topLeft, ImVec2 bottomRight,
                    bool isLarge);

        /**
         * The Hold/Toggle pair, drawn inside the given rectangle, and shared by
         * the right-click editor and the manager's detail pane. Clicking either
         * chip creates the hotkey if the control has none yet.
         */
        void ModeChips(const Control* control, ImVec2 topLeft, ImVec2 bottomRight);

        /**
         * The target value, drawn inside the given rectangle: On/Off chips for
         * a Toggle, otherwise a two-ended stepper over Dropdown indices or
         * MultiSelect bitmasks.
         *
         * Only call it for Toggle, Dropdown and MultiSelect. A SliderInt or
         * SliderFloat arriving here has an optionCount of 0, so the stepper's
         * mask is 0 and both arrows pin the hotkey to zero.
         */
        void ValuePicker(const Control* control, ImVec2 topLeft, ImVec2 bottomRight);

        /**
         * Queues the right-click editor for a control, disarming any capture
         * left over from the last one.
         */
        void OpenEditor(const Control* control);

        /**
         * Draws the ##bind_editor popup. Call after the main window has ended,
         * so the popup is not clipped by it.
         */
        void DrawEditor();

        /**
         * Writes a human-readable value for a hotkey, in the control's own
         * words, into the caller's buffer.
         *
         * Also the persistence format: config.cpp writes this text verbatim as
         * the `set = ...` token and parses it back by control type, matching
         * the literal "on" for a Toggle, an option name for a Dropdown, and
         * atof for everything else. Rewording the Toggle case to "enabled"
         * reloads every saved Toggle hotkey as off.
         *
         * @param out     buffer the caller owns, filled and null-terminated
         * @param outSize its capacity in bytes, terminator included
         */
        void DescribeValue(const Hotkey& hotkey, char* out, int outSize);

        /**
         * The control's live value described the same way, for the manager's
         * "Right now" row.
         *
         * `const Control&` is a borrowed, read-only view of the caller's
         * struct, not a copy of it: passing a large struct this way costs
         * nothing, and the compiler refuses any attempt in here to modify it.
         * Java would hand over the object itself and merely trust the callee;
         * the `const` makes that trust enforceable.
         */
        void DescribeCurrentValue(const Control& control, char* out, int outSize);
    }
}
