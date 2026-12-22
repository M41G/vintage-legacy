#include "hotkeys.h"

#include "defs.h"
#include "menu.h"
#include "style.h"
#include "controls/controls.h"

/*
 * For SetKeyOwner. ImGui closes a popup on Escape during NewFrame, before any
 * of our code runs, so a capture that wants to swallow Escape has to claim the
 * key rather than merely watch for it. This is the sanctioned way to do that.
 */
#include "imgui_internal.h"

#include <cmath>     /* std::floor, for rounding a typed SliderInt value */
#include <cstdio>
#include <cstdlib>   /* std::atof, for the typed value field */
#include <cstring>

/*
 * The whole keybind implementation: a fixed 32-entry table, the per-frame Apply
 * that drives Hold and Toggle and advances the press ramps, the capture state
 * machine (which lives inside the keycap widget, because arming is a click on
 * the cap), conflict detection, the value describers that double as the on-disk
 * format, and three pieces of UI drawn here: Keycap, ModeChips and ValuePicker,
 * plus the ##bind_editor popup.
 *
 * Does not draw the keybind manager: its list, tally and conflict footer are
 * Panel::DrawHotkeyManager, which merely calls back into Keycap, ModeChips,
 * ValuePicker and DescribeValue. Does not touch files, that is config.cpp. Does
 * not decide what is bindable: the row handler in menu.cpp refuses a
 * ControlType::Color row before OpenEditor is ever reached. Does not own the
 * Controls it points at, which are static tables from BuildControls used purely
 * as identity keys.
 */

namespace menu::hotkeys
{
    using namespace menu::theme;

    /*
     * An unnamed namespace makes everything inside it private to this one .cpp
     * file, the way a top-level name in a JavaScript module is invisible until
     * it is exported. The table below is therefore not reachable from menu.cpp
     * or config.cpp: they have to go through the functions declared in
     * hotkeys.h.
     */
    namespace
    {
        /**
         * Fixed capacity, so hotkeys cost no allocation and the table can be
         * walked every frame. Well past what a menu this size can use.
         *
         * 32 specifically: ConflictMask returns a 32-bit unsigned and shifts by
         * the hotkey index, and the manager footer prints a hardcoded "%d of 32
         * bound". Raising this alone gives 1u << 32 for the extra hotkeys, so
         * their conflicts go undetected and the tally lies.
         */
        constexpr int HOTKEY_CAPACITY = 32;
        Hotkey        hotkeyTable[HOTKEY_CAPACITY];
        int           hotkeyCount = 0;

        const Control* editorControl = nullptr;
        const Control* armedControl = nullptr;
        bool           openEditorRequested = false;

        /**
         * The frame the cap was clicked, so the scan in Keycap can ignore that
         * same frame's mouse state.
         */
        int captureFrame = -1;

        const Control* managerTarget = nullptr;
        bool           managerRequestPending = false;

        /**
         * Hold-to-repeat for the value stepper's arrows.
         *
         * A bind has to be aimed at one exact option, so the step stays at one
         * increment and the RATE is what accelerates. Growing the step instead
         * would fly past options on a long Dropdown and leave the far end of a
         * MultiSelect mask unreachable.
         *
         * The delay is what keeps a single click a single step: without it,
         * one deliberate press would fire several times before the finger
         * lifted.
         */
        constexpr float STEP_REPEAT_DELAY = 0.35f;   /* seconds before repeating */
        constexpr float STEP_RATE_SLOW    = 12.0f;   /* steps per second at first */
        constexpr float STEP_RATE_FAST    = 90.0f;   /* and after a second of holding */

        /**
         * Only one arrow can hold ImGui's active id at a time, so one pair of
         * counters serves every stepper in the menu. They are reset on the
         * press rather than on release, so a second press never inherits the
         * speed the previous hold had built up.
         */
        float stepHeldSeconds = 0.0f;
        float stepRepeatAccum = 0.0f;

        /**
         * The typed value being edited in the bind editor's field.
         *
         * One buffer, because only one editor is open at a time. It is
         * refreshed from the hotkey whenever the field does not hold ImGui's
         * active id, so it never fights what is being typed into it.
         */
        char fieldText[24] = "";

        /**
         * Widens any control's storage into the float slot Hotkey::activeValue
         * uses.
         *
         * Control::value is a `void*`: a pointer to something, with the type
         * erased. Control::type is the tag that says what it really points at,
         * so the static_cast below is the reader trusting that tag. Java would
         * hold an Object and use instanceof; here nothing checks, and a wrong
         * tag reinterprets the bits instead of throwing.
         *
         * Colours read as 0 because they are not bindable, one of the three
         * places that is enforced (the others are WriteValue and the row
         * handler in menu.cpp).
         *
         * Actions read as 0 for a harder reason. A Colour at least HAS storage
         * behind it; an Action's Control::value is null by design, so it has to
         * be named before the default below, which casts that null to int* and
         * reads through it.
         *
         * This is not reached only through the hotkey table. DefaultTargetValue
         * and DescribeCurrentValue both call it on a bare Control, with no
         * Hotkey anywhere, so a button row that merely gets asked what it is
         * currently set to comes through here.
         */
        float ReadValue(const Control& control)
        {
            switch (control.type)
            {
            case ControlType::Toggle:      return *static_cast<bool*>(control.value) ? 1.0f : 0.0f;
            case ControlType::SliderFloat: return *static_cast<float*>(control.value);
            case ControlType::Color:       return 0.0f;
            case ControlType::Action:      return 0.0f;
            case ControlType::Text:        return 0.0f;
            default:                       return static_cast<float>(*static_cast<int*>(control.value));
            }
        }

        /**
         * The inverse: narrows the float slot back into the control's own bool,
         * float or int. SliderInt, Dropdown and MultiSelect all share the int
         * case, a MultiSelect's bitmask included.
         *
         * Colour and Action both do nothing, and again for different reasons.
         * A Colour has storage this cannot sensibly narrow into; an Action has
         * no storage at all, so falling to the default below would write an int
         * through a null pointer. Apply calls this on every engaged hotkey every
         * frame, which is why an Action that ever reached the table would not
         * fail once but on every frame after it.
         */
        void WriteValue(const Control& control, float value)
        {
            /*
             * Clamped here, and not only where the value was read, because this
             * is the last thing between activeValue and the control's own
             * storage. Apply reaches it every frame for every engaged hotkey,
             * so it covers the config loader and any later producer of a value
             * alike, and the int cast below is undefined behaviour for NaN and
             * for anything past INT_MAX rather than merely a wrong number.
             */
            const float safe = ClampValue(control, value);
            switch (control.type)
            {
            case ControlType::Toggle:      *static_cast<bool*>(control.value) = safe >= 0.5f; break;
            case ControlType::SliderFloat: *static_cast<float*>(control.value) = safe; break;
            case ControlType::Color:       break;
            case ControlType::Action:      break;
            /*
             * Text is a no-op for the same reason Colour is, and it is the one
             * that would do real damage if it fell through: `value` points at a
             * char buffer, so the default arm below would write four bytes of
             * int over the first four characters of the user's menu name. The
             * bind can never be created through the UI and config.cpp drops one
             * out of a hand-edited file, but this is the arm that makes those
             * two guards belt and braces rather than the only thing standing
             * between a typo and a corrupted string.
             */
            case ControlType::Text:        break;
            default:                       *static_cast<int*>(control.value) = static_cast<int>(safe); break;
            }
        }

        /** Clamps to the 0..1 range. */
        float Saturate(float value) { return value < 0.0f ? 0.0f : (value > 1.0f ? 1.0f : value); }

        /**
         * A small labelled chip, the shape the picker and the modals share.
         *
         * Paints with the `active` the caller worked out before the click was
         * known, so a chip shows its old state for the one frame it is clicked.
         * That is inherent to submitting the button and its paint together:
         * closing the lag means moving the draw below the click test in every
         * caller. That caveat is about the ACTIVE state only, which is still an
         * instant swap to the accent and still correct. The HOVER no longer
         * swaps at all, it ramps.
         *
         * The ramp is keyed on this chip's own item id, so every caller that
         * routes through here eases: the mode chips, the value chips and the
         * editor's MANAGE button. Each of those pushes its own id before
         * calling, which is what keeps two chips from sharing one ramp and
         * cross-fading each other.
         *
         * HoverFade is called unconditionally, never under `if (hovered)`. That
         * call is what advances the fade out and what keeps the slot alive;
         * guarding it leaves the last-hovered chip lit forever.
         *
         * @return true on the frame the chip is clicked
         */
        bool Chip(const char* id, ImVec2 topLeft, ImVec2 bottomRight, const char* text, bool active)
        {
            ImGui::SetCursorScreenPos(topLeft);
            ImGui::InvisibleButton(id, ImVec2(bottomRight.x - topLeft.x, bottomRight.y - topLeft.y));
            const bool  clicked     = ImGui::IsItemClicked();
            const float hoverAmount = HoverFade(ImGui::GetItemID(), ImGui::IsItemHovered());

            // drawn as the page tabs are: the picked one lit with an accent edge, the others sunken, in the body face
            // (the tracked caps face and a solid accent fill read as a different menu)
            ImDrawList* drawList = ImGui::GetWindowDrawList();
            FramedRect(drawList, topLeft, bottomRight,
                       active ? SELECTED_BG : Mix(SUNKEN_BG, HOVER_BG, hoverAmount),
                       active ? Mix(INPUT_RING, accent, 0.65f) : INPUT_RING, Scaled(buttonRadius));

            ImFont* font = Panel::GetFonts().body;
            const float  size = font->FontSize * 0.93f;
            const ImVec2 textSize = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text);
            drawList->AddText(font, size,
                              ImVec2(std::floor((topLeft.x + bottomRight.x - textSize.x) * 0.5f),
                                     std::floor((topLeft.y + bottomRight.y - textSize.y) * 0.5f)),
                              active ? TEXT_TITLE : Mix(TEXT_LABEL, TEXT_TITLE, hoverAmount), text);
            return clicked;
        }
    }

    /* -------------------------------------------------- what a bind may hold -- */

    bool IsBindableKey(int key)
    {
        if (key < ImGuiKey_NamedKey_BEGIN || key >= ImGuiKey_NamedKey_END)
            return false;

        /*
         * ImGui's named-key range covers the mouse buttons as well as the
         * keyboard, and the two that drive the menu cannot be given away: a
         * control bound to MouseLeft is unreachable by the mouse that would
         * clear it, and MouseRight would re-open the bind editor on every use.
         * Escape is excluded because capture spends it as the cancel, so it
         * could never be assigned through the UI to begin with.
         */
        return key != ImGuiKey_MouseLeft && key != ImGuiKey_MouseRight &&
               key != ImGuiKey_Escape;
    }

    float ClampValue(const Control& control, float value)
    {
        float low  = 0.0f;
        float high = 0.0f;
        switch (control.type)
        {
        case ControlType::Toggle:
            high = 1.0f;
            break;

        /*
         * An index into `options`, not a slider position, so optionCount is the
         * bound and minValue/maxValue are both still 0 on these controls.
         * Clamping a Dropdown to its unset slider range would pin every
         * dropdown bind to its first option.
         */
        case ControlType::Dropdown:
            high = static_cast<float>(control.optionCount > 0 ? control.optionCount - 1 : 0);
            break;

        /*
         * A bitmask over the same options, so every bit up to optionCount is
         * legal and nothing above them is. Shifting by the count needs it below
         * the width of an int, which OPTION_CAPACITY already guarantees; the
         * guard is here so a future capacity rise cannot turn this into
         * undefined behaviour quietly.
         */
        case ControlType::MultiSelect:
            high = control.optionCount > 0 && control.optionCount < 31
                       ? static_cast<float>((1 << control.optionCount) - 1)
                       : 0.0f;
            break;

        /* The two sliders, the only types whose range really is their range. */
        default:
            low  = control.minValue;
            high = control.maxValue;
            break;
        }

        /*
         * Written as `!(value >= low)` rather than `value < low` so NaN takes
         * the low end. NaN compares false against everything, so the ordered
         * form would hand it straight back, and it only ever gets this far by
         * being typed into a .cfg file.
         */
        return !(value >= low) ? low : (value > high ? high : value);
    }

    /* ------------------------------------------------------------ the table -- */

    Hotkey* Find(const Control* control)
    {
        for (int i = 0; i < hotkeyCount; ++i)
            if (hotkeyTable[i].control == control)
                return &hotkeyTable[i];
        return nullptr;
    }

    /**
     * What a hotkey for this control should aim at before anyone has aimed it.
     *
     * Shared by FindOrCreate and by the editor's readout, which has to show the
     * pending value on a control that has no Hotkey yet. Two copies of this rule
     * is how the popup came to display 0 for a field of view sitting at 180: the
     * readout guessed zero, and the moment an arrow was clicked the hotkey was
     * created at 180 and jumped.
     *
     * @return the opposite of where a Toggle sits, since flipping is what a
     *         bound switch is for, and the CURRENT value for everything else,
     *         so a fresh bind does nothing surprising the first time it fires
     */
    float DefaultTargetValue(const Control& control)
    {
        if (control.type == ControlType::Toggle)
            return ReadValue(control) >= 0.5f ? 0.0f : 1.0f;
        return ReadValue(control);
    }

    Hotkey* FindOrCreate(const Control* control)
    {
        if (!control)
            return nullptr;
        if (Hotkey* existing = Find(control))
            return existing;
        if (hotkeyCount >= HOTKEY_CAPACITY)
            return nullptr;

        Hotkey& hotkey = hotkeyTable[hotkeyCount++];
        hotkey = Hotkey{};
        hotkey.control = control;
        /*
         * A Toggle defaults to the opposite of where it sits, which is what
         * someone binding a switch almost always wants.
         *
         * Everything else defaults to where it ALREADY sits. The flip is
         * meaningless for them: a Dropdown on index 0 would get index 1, an
         * arbitrary second option, and a 0..180 slider would get 1, a value
         * indistinguishable from off. Seeding from the current value means a
         * fresh bind does nothing surprising the first time it fires, and the
         * editor's ValuePicker is where it gets aimed somewhere else.
         */
        hotkey.activeValue = DefaultTargetValue(*control);
        return &hotkey;
    }

    void Remove(const Control* control, bool restore)
    {
        for (int i = 0; i < hotkeyCount; ++i)
            if (hotkeyTable[i].control == control)
            {
                /*
                 * Put the control back before forgetting how to. Compacting
                 * first would overwrite the only record of `previousValue`, so
                 * a control unbound while its Hold key is down would stay stuck
                 * at the hotkey's value forever.
                 */
                if (restore && hotkeyTable[i].engaged && hotkeyTable[i].hasPreviousValue)
                    WriteValue(*control, hotkeyTable[i].previousValue);
                /*
                 * Disarm a capture aimed at the control being removed. Left
                 * armed, armedControl points at a control whose hotkey is gone
                 * and IsCapturing() never goes false again: the cap sits on
                 * "PRESS ANY KEY" forever, and the manager header keeps routing
                 * Escape and the click-off into cancelling a capture instead of
                 * closing the dialog, so the dialog cannot be dismissed.
                 *
                 * Here rather than at the call site, the way OpenEditor, CLEAR
                 * and MANAGE each disarm their own transition. config.cpp's
                 * load wipe removes every hotkey and has no such call, so a
                 * capture armed when a config is loaded is only caught here.
                 *
                 * That wipe is no longer unconditional: it is armed by the
                 * file's `keybinds` header, so loading a settings-only config
                 * never reaches this and leaves an armed capture armed. Nothing
                 * dangles either way, because armedControl points into the
                 * static defs tables rather than at a Hotkey, and the capture
                 * is still aimed at a control the user can see.
                 */
                if (armedControl == control)
                    CancelCapture();
                /*
                 * Swap-remove: the tail entry lands in the hole, so every index
                 * past this one now names a different control. Indices,
                 * ConflictMask bit positions and any Hotkey* handed out by Find
                 * or At are frame-local for exactly this reason.
                 */
                hotkeyTable[i] = hotkeyTable[--hotkeyCount];
                return;
            }
    }

    int Count() { return hotkeyCount; }

    Hotkey* At(int index) { return (index >= 0 && index < hotkeyCount) ? &hotkeyTable[index] : nullptr; }

    /* ------------------------------------------------------------ key names -- */

    const char* KeyName(int key, bool useShortName)
    {
        if (key == 0)
            return "-";

        const char* fullName = ImGui::GetKeyName(static_cast<ImGuiKey>(key));
        if (!useShortName)
            return fullName;

        /*
         * ImGui's spellings are correct and far too long for a 52px cap.
         *
         * `static` on a local means one instance shared by every call, built
         * once and living for the rest of the program, not a fresh array each
         * time the function runs. Java's nearest equivalent is a private static
         * final field. It also makes returning a pointer into this table safe:
         * the strings outlive the call.
         */
        struct KeyAbbreviation { const char* longName; const char* shortName; };
        static const KeyAbbreviation KEY_ABBREVIATIONS[] = {
            { "MouseMiddle", "MMB" },   { "MouseX1", "M4" },        { "MouseX2", "M5" },
            { "MouseWheelY", "WHEEL" }, { "MouseWheelX", "WHEELX" },
            { "LeftShift", "LSHIFT" },  { "RightShift", "RSHIFT" },
            { "LeftCtrl", "LCTRL" },    { "RightCtrl", "RCTRL" },
            { "LeftAlt", "LALT" },      { "RightAlt", "RALT" },
            { "PrintScreen", "PRTSC" }, { "Backspace", "BKSP" },    { "CapsLock", "CAPS" },
            { "LeftBracket", "[" },     { "RightBracket", "]" },
        };
        for (const KeyAbbreviation& abbreviation : KEY_ABBREVIATIONS)
            if (std::strcmp(fullName, abbreviation.longName) == 0)
                return abbreviation.shortName;
        return fullName;
    }

    /**
     * Mode is not part of the test on purpose: two hotkeys on one key clash
     * even when one is Hold and the other Toggle, because Apply runs both
     * handlers off the same press. That is the case that actually misbehaves,
     * so it is the last one that should be excused.
     */
    unsigned ConflictMask()
    {
        unsigned mask = 0;
        for (int i = 0; i < hotkeyCount; ++i)
        {
            if (hotkeyTable[i].key == 0)
                continue;
            for (int j = i + 1; j < hotkeyCount; ++j)
                if (hotkeyTable[j].key == hotkeyTable[i].key)
                {
                    mask |= (1u << i);
                    mask |= (1u << j);
                }
        }
        return mask;
    }

    const Control* ConflictPartner(int index)
    {
        const Hotkey* hotkey = At(index);
        if (!hotkey || hotkey->key == 0)
            return nullptr;
        for (int i = 0; i < hotkeyCount; ++i)
            if (i != index && hotkeyTable[i].key == hotkey->key)
                return hotkeyTable[i].control;
        return nullptr;
    }

    const Control* CapturingControl() { return armedControl; }

    bool IsCapturing() { return armedControl != nullptr; }

    void CancelCapture()
    {
        armedControl = nullptr;
        captureFrame = -1;
    }

    /**
     * Only the flag is consumed; managerTarget stays as it was, so the caller
     * has to read ManagerRequestControl in the same frame it takes the flag.
     * Read later it names whichever control last pressed MANAGE ALL.
     */
    bool TakeManagerRequest()
    {
        const bool pending = managerRequestPending;
        managerRequestPending = false;
        return pending;
    }

    const Control* ManagerRequestControl() { return managerTarget; }

    /* --------------------------------------------------------- descriptions -- */

    /**
     * This text is not only shown, it is stored: config.cpp writes it as the
     * `set = ...` token and parses it back by control type. The Toggle case has
     * to keep spelling it "on", the Dropdown case has to keep printing the
     * option name, and every other case has to stay something atof can read.
     */
    void DescribeValue(const Hotkey& hotkey, char* out, int outSize)
    {
        if (!hotkey.control)
        {
            std::snprintf(out, outSize, "-");
            return;
        }

        const Control& control = *hotkey.control;
        switch (control.type)
        {
        case ControlType::Toggle:
            std::snprintf(out, outSize, hotkey.activeValue >= 0.5f ? "on" : "off");
            break;
        case ControlType::Dropdown:
        {
            const int optionIndex = static_cast<int>(hotkey.activeValue);
            std::snprintf(out, outSize, "%s",
                          (optionIndex >= 0 && optionIndex < control.optionCount)
                              ? control.options[optionIndex]
                              : "?");
            break;
        }
        case ControlType::MultiSelect:
        {
            /*
             * A count, not the mask, so this one does not survive a save: the
             * loader has no MultiSelect case and runs atof over "3 selected",
             * storing 3. Bits 0, 2 and 4 (mask 21) come back as bits 0 and 1.
             */
            int chosen = 0;
            const int mask = static_cast<int>(hotkey.activeValue);
            for (int i = 0; i < control.optionCount; ++i)
                if (mask & (1 << i)) ++chosen;
            std::snprintf(out, outSize, "%d selected", chosen);
            break;
        }
        case ControlType::SliderInt:
            std::snprintf(out, outSize, "%d%s", static_cast<int>(hotkey.activeValue),
                          control.unit);
            break;
        case ControlType::SliderFloat:
            /*
             * The control's own decimal count, so a bind reads the way the row
             * it targets reads. Printing a float through the %d below instead
             * showed 4.2 as "4", which is a value the slider can never hold.
             */
            std::snprintf(out, outSize, "%.*f%s", control.decimals < 0 ? 0 : control.decimals,
                          static_cast<double>(hotkey.activeValue), control.unit);
            break;
        default:
            std::snprintf(out, outSize, "%d", static_cast<int>(hotkey.activeValue));
            break;
        }
    }

    void DescribeCurrentValue(const Control& control, char* out, int outSize)
    {
        /*
         * A throwaway Hotkey built on the stack purely to reuse the describer.
         * It is not in the table, nobody else can see it, and it ceases to
         * exist at the closing brace: no `new`, no free, and nothing to clean
         * up. Storing its address anywhere would leave a dangling pointer the
         * moment this function returns.
         */
        Hotkey probe{};
        probe.control     = &control;
        probe.activeValue = ReadValue(control);
        DescribeValue(probe, out, outSize);
    }

    /* --------------------------------------------------------------- apply -- */

    /**
     * Once per frame, before any control is drawn. Panel calls it straight
     * after the pending-tab flush and before the first widget: run afterwards,
     * a key pressed this frame would not show until the next one, and a Hold
     * hotkey would lose to a drag on the same control because the drag writes
     * last.
     */
    void Apply()
    {
        const float deltaSeconds = ImGui::GetIO().DeltaTime;

        /*
         * Read once, and every bound key below is gated on it, exactly as the
         * panel toggle key in menu.cpp already is.
         *
         * The IsKeyDown and IsKeyPressed overloads used below are the public
         * ones, which ask with ImGuiKeyOwner_Any, and TestKeyOwner returns
         * early for Any without ever consulting ActiveIdUsingAllKeyboardKeys.
         * That flag is the whole guard an active InputText installs to keep
         * the alphabet to itself, so ungated a hotkey bound to A fires on
         * every "a" typed into the search box, the config NEW name field, a
         * colour hex field, a slider readout or this file's own bind value
         * field. WriteValue goes around OnChanged, so nothing reports it, but
         * the autosave still writes the corrupted value to the .cfg.
         *
         * Gating the READ rather than skipping the loop body is what makes a
         * Hold hotkey that was engaged when a field took focus fall into the
         * release branch below and put its control back. Skipping the whole
         * hotkey instead latches it on for as long as the field holds focus.
         *
         * Not the capture scan in Keycap, which must stay owner-agnostic for
         * the reason its own comment gives.
         *
         * WantTextInput, NOT WantCaptureKeyboard. The latter is
         * (ActiveId != 0) || a modal being open, so it is true for ANY held
         * item: gating on it would drop every bound key for the whole of a
         * slider drag or a title-bar drag, breaking the promise above that a
         * Hold hotkey keeps asserting while its own control is dragged.
         * WantTextInput is raised only while an InputText owns the keyboard,
         * which is exactly the five fields this has to lose to.
         */
        const bool keyboardCaptured = ImGui::GetIO().WantTextInput;

        for (int i = 0; i < hotkeyCount; ++i)
        {
            /*
             * The `&` makes this an alias for the table entry, not a copy of
             * it, so every assignment below lands in the table. Drop the `&`
             * and C++ copies the struct: the ramp and the latch would be
             * updated on a temporary that dies at the end of this iteration,
             * and no key would ever appear to do anything.
             */
            Hotkey& hotkey = hotkeyTable[i];
            if (!hotkey.control)
                continue;

            /*
             * The ramp runs first, so the cap is lit on the same frame the key
             * takes effect and stays lit while the cap is armed for capture.
             */
            const bool  armed      = (armedControl == hotkey.control);
            const float targetGlow = (hotkey.engaged || armed) ? 1.0f : 0.0f;
            /*
             * Both modes ease at the same rate: the large cap physically seats
             * either way, and the throw is the whole point of the animation.
             * The rates are per-second, so Saturate is what keeps a long frame
             * from producing a factor above 1, which would overshoot the seat
             * and spring back, reading as a glitch rather than a press.
             */
            const float rampRate = (targetGlow > hotkey.pressGlow) ? 9.0f : 11.0f;
            hotkey.pressGlow += (targetGlow - hotkey.pressGlow) * Saturate(deltaSeconds * rampRate);

            /*
             * Below the ramp, not above it: an unbound row is exactly the one
             * being armed, and hoisting this early-out would freeze its glow at
             * zero while the user stares at the cap waiting for it to light.
             */
            if (hotkey.key == 0)
                continue;

            const auto key = static_cast<ImGuiKey>(hotkey.key);

            if (hotkey.mode == HotkeyMode::Hold)
            {
                const bool down = !keyboardCaptured && ImGui::IsKeyDown(key);
                if (down && !hotkey.engaged)
                {
                    /*
                     * Captured on the press edge, so what comes back on release
                     * is what the control held just before the key went down,
                     * not the value the loop below keeps asserting.
                     */
                    hotkey.previousValue = ReadValue(*hotkey.control);
                    hotkey.hasPreviousValue = true;
                    hotkey.engaged = true;
                    WriteValue(*hotkey.control, hotkey.activeValue);
                }
                else if (down)
                {
                    /*
                     * Keep asserting, so dragging the control does not silently
                     * win against the key.
                     */
                    WriteValue(*hotkey.control, hotkey.activeValue);
                }
                else if (hotkey.engaged)
                {
                    if (hotkey.hasPreviousValue)
                        WriteValue(*hotkey.control, hotkey.previousValue);
                    hotkey.engaged = false;
                    /*
                     * Cleared with the latch, so a later Remove cannot write
                     * back a restore target that has since stopped meaning
                     * anything.
                     */
                    hotkey.hasPreviousValue = false;
                }
            }
            else if (!keyboardCaptured && ImGui::IsKeyPressed(key, false))
            {
                /*
                 * Decided from the row, not the latch: the row can already sit at
                 * the bound value (ticked by hand, or loaded from a config saved
                 * while toggled on), and a latch-only toggle then wrote the value
                 * the row already had on both presses, so the key did nothing.
                 */
                const float current = ReadValue(*hotkey.control);
                if (std::fabs(current - hotkey.activeValue) > 0.001f)
                {
                    /*
                     * Re-read on every engaging press, not only the first:
                     * untoggle, move the control by hand, press again, and the
                     * restore target is the hand-set value, not one from
                     * minutes ago.
                     */
                    hotkey.previousValue = ReadValue(*hotkey.control);
                    hotkey.hasPreviousValue = true;
                    hotkey.engaged = true;
                    WriteValue(*hotkey.control, hotkey.activeValue);
                }
                else
                {
                    // back to what it was before; with nothing remembered, a switch flips and a
                    // dropdown goes to its first option ("Off")
                    float back = current;
                    if (hotkey.hasPreviousValue && std::fabs(hotkey.previousValue - current) > 0.001f)
                        back = hotkey.previousValue;
                    else if (hotkey.control->type == ControlType::Toggle)
                        back = current >= 0.5f ? 0.0f : 1.0f;
                    else if (hotkey.control->type == ControlType::Dropdown)
                        back = 0.0f;
                    WriteValue(*hotkey.control, back);
                    hotkey.engaged = false;
                    hotkey.hasPreviousValue = false;
                }
            }

            /*
             * Moved off the bound value some other way (unticked by hand, a config load): no longer engaged, or the
             * keybind list kept showing it on while the feature was off.
             */
            if (hotkey.mode != HotkeyMode::Hold && hotkey.engaged && std::fabs(ReadValue(*hotkey.control) - hotkey.activeValue) > 0.001f)
            {
                hotkey.engaged = false;
                hotkey.hasPreviousValue = false;
            }
        }
    }

    /* -------------------------------------------------------------- keycap -- */

    void Keycap(const char* id, const Control* control, ImVec2 topLeft, ImVec2 bottomRight,
                bool isLarge)
    {
        if (!control)
            return;

        ImDrawList*   drawList = ImGui::GetWindowDrawList();
        const Hotkey* hotkey   = Find(control);

        const bool bound   = hotkey && hotkey->key;
        const bool engaged = hotkey && hotkey->engaged;
        const bool armed   = (armedControl == control);
        /*
         * With no Hotkey yet there is no ramp to read, because capture is armed
         * before FindOrCreate ever runs and Apply only ramps rows already in
         * the table. Snapping to armed keeps the very first arming click from
         * drawing an unlit cap, which is the one moment the feedback matters.
         */
        const float glow     = hotkey ? hotkey->pressGlow : (armed ? 1.0f : 0.0f);
        const bool  isToggle = hotkey && hotkey->mode == HotkeyMode::Toggle;

        /*
         * ConflictMask is index-based and all we hold is a Control*, so the bit
         * is recovered from where Find landed in the table. Find only ever
         * returns &hotkeyTable[i], so subtracting the base gives exactly the
         * index ConflictMask numbered its bits by. Hand this a Hotkey copied
         * out of the table and the subtraction is meaningless: the cap would
         * lose its danger ring while the manager footer still counted the
         * clash.
         */
        bool conflict = false;
        if (hotkey)
        {
            const auto index = static_cast<int>(hotkey - hotkeyTable);
            conflict = (ConflictMask() & (1u << index)) != 0;
        }

        /*
         * Anchored at `topLeft` and covering the cap plus its 3px seat band:
         * the hit rect never moves, only the drawn face does. Derived from the
         * animated capTopLeft/capBottomRight instead, the target slides out
         * from under the cursor mid-press and the cap becomes impossible to
         * click twice in a row.
         *
         * The button also has to be submitted here, above the armed block, so
         * there is an item id to hand SetKeyOwner.
         */
        ImGui::SetCursorScreenPos(topLeft);
        ImGui::InvisibleButton(id, ImVec2(bottomRight.x - topLeft.x,
                                          (bottomRight.y - topLeft.y) + Scaled(3.0f)));
        const ImGuiID capId = ImGui::GetItemID();
        if (ImGui::IsItemClicked())
        {
            /*
             * Clicking an already-armed cap disarms it, so the cap is its own
             * way out and Escape is not the only one.
             */
            armedControl = armed ? nullptr : control;
            captureFrame = ImGui::GetFrameCount();
        }

        if (armed)
        {
            /*
             * Claim Escape, or ImGui's nav-cancel closes the popup around us
             * before the loop below ever sees the key, and the user loses the
             * dialog trying to back out of a rebind. Ownership is not sticky,
             * so this has to be re-issued every armed frame.
             */
            ImGui::SetKeyOwner(ImGuiKey_Escape, capId);

            /*
             * Not before the next frame: ImGui's named-key range includes the
             * mouse buttons, so the click that armed capture would otherwise be
             * read as the key and bind MouseLeft to itself.
             */
            if (ImGui::GetFrameCount() > captureFrame)
            {
                for (int keyCode = ImGuiKey_NamedKey_BEGIN; keyCode < ImGuiKey_NamedKey_END; ++keyCode)
                {
                    /*
                     * Skipped before the press test rather than left to
                     * IsBindableKey below, because these two must not end the
                     * capture either: the click that opens a surface while one
                     * is armed would otherwise read as a cancel. Escape is the
                     * opposite case and does fall through, since cancelling is
                     * exactly what it is for.
                     */
                    if (keyCode == ImGuiKey_MouseLeft || keyCode == ImGuiKey_MouseRight)
                        continue;
                    /*
                     * The ownership-agnostic overload, deliberately: claiming
                     * Escape above must not hide it from this scan. Escape is
                     * meant to be seen here, skipped for assignment, and
                     * consumed as the cancel. An owner-filtered check leaves
                     * capture armed forever and the next real key binds
                     * instead.
                     */
                    if (!ImGui::IsKeyPressed(static_cast<ImGuiKey>(keyCode), false))
                        continue;

                    /*
                     * Escape cancels, and the hotkey is left untouched. Asked
                     * through the shared predicate rather than compared against
                     * Escape here, so this scan and the config loader cannot
                     * drift apart about what counts as a bindable key.
                     */
                    if (IsBindableKey(keyCode))
                    {
                        if (Hotkey* edited = FindOrCreate(control))
                        {
                            edited->key = keyCode;
                            Panel::Changed(control->id); // here, not in FindOrCreate or Remove: a config load uses those
                        }
                    }
                    armedControl = nullptr;
                    break;
                }
            }
        }

        /* ---- mode carried by geometry, not a word ---- */
        const float seatDepth = Scaled(3.0f);
        ImVec2      capTopLeft = topLeft;
        ImVec2      capBottomRight = bottomRight;

        /*
         * A well the cap seats into, in both modes. The difference is not the
         * geometry but how long the cap stays down: Hold rises on release,
         * Toggle stays seated until it is pressed again.
         */
        FramedRect(drawList, ImVec2(topLeft.x, topLeft.y + seatDepth),
                   ImVec2(bottomRight.x, bottomRight.y + seatDepth), SUNKEN_BG, SUNKEN_RING,
                   Scaled(cardRadius));

        /*
         * A latched Toggle sits in a lit recess, so a cap that is down because
         * it was thrown reads differently from one held down by a finger.
         */
        if (isToggle && glow > 0.01f)
        {
            const ImU32 floorTint = (accent & 0x00FFFFFFu) |
                                    (static_cast<unsigned>(120.0f * glow) << 24);
            drawList->AddRectFilled(ImVec2(topLeft.x + 1.0f, topLeft.y + seatDepth),
                                    ImVec2(bottomRight.x - 1.0f, bottomRight.y + seatDepth),
                                    floorTint, Scaled(cardRadius));
        }

        /*
         * Large caps only. Letting the manager's 52x16 list caps travel drops
         * them 3px into the row rule below and the whole column reads as
         * misaligned, so those change colour and stay put.
         */
        const float travel = isLarge ? seatDepth * glow : 0.0f;
        capTopLeft.y += travel;
        capBottomRight.y += travel;

        /* ---- face ---- */
        if (engaged)
        {
            drawList->AddRectFilled(capTopLeft, capBottomRight, accent, Scaled(cardRadius));
        }
        else if (armed)
        {
            drawList->AddRectFilled(capTopLeft, capBottomRight, Tinted(BUTTON_FACE, 0.30f),
                                    Scaled(cardRadius));
        }
        else if (bound)
        {
            /*
             * The gradient cannot round both ends, so the top is capped and the
             * bottom corners are painted back out in SUNKEN_BG.
             *
             * SUNKEN_BG specifically, and not the surface the caller draws on.
             * CarveCorners has to be handed what actually lies beyond the arc,
             * and beyond THESE corners is the seat well: it is drawn just above
             * at exactly this cap's x-range, and the cap face is that same rect
             * shifted down by a travel that never exceeds the seat depth, so
             * the bottom carve strips are always inside the well. Painting the
             * caller's surface into them instead gives every bound cap two pale
             * notches at its bottom corners, because POPUP_BG, LIST_WELL_BG and
             * MODAL_BODY_BG are all lighter than SUNKEN_BG.
             *
             * That is why Keycap takes no outside parameter: it had one, every
             * call site chose a colour for it thoughtfully, and nothing could
             * ever read it.
             */
            VerticalGradient(drawList, capTopLeft, capBottomRight, BUTTON_FACE_HOVER, BUTTON_FACE,
                             Scaled(cardRadius), ImDrawFlags_RoundCornersTop);
            CarveCorners(drawList, capTopLeft, capBottomRight, Scaled(cardRadius), SUNKEN_BG,
                         false, true);
        }
        else
        {
            drawList->AddRectFilled(capTopLeft, capBottomRight, SUNKEN_BG, Scaled(cardRadius));
        }

        const ImU32 ringColor =
            armed ? accent : (conflict ? DANGER_RING : (bound ? BUTTON_RING : SUNKEN_RING));
        FramedRect(drawList, capTopLeft, capBottomRight, 0, ringColor, Scaled(cardRadius));
        if (bound && !engaged && !armed)
            drawList->AddLine(ImVec2(capTopLeft.x + 1, capTopLeft.y + 1),
                              ImVec2(capBottomRight.x - 1, capTopLeft.y + 1), BUTTON_RING);

        /* ---- legend, engraved ---- */
        const Fonts& fonts = Panel::GetFonts();
        ImFont*      font = fonts.groupHeader;
        const char*  text = "SET";
        ImU32        textColor = TEXT_DIM;

        if (armed)
        {
            text = isLarge ? "PRESS ANY KEY" : "...";
            textColor = TEXT_TITLE;
        }
        else if (bound)
        {
            font = fonts.title;
            textColor = engaged ? TEXT_ON_ACCENT : TEXT_TITLE;
            const float roomForText = (capBottomRight.x - capTopLeft.x) - Scaled(16.0f);

            text = KeyName(hotkey->key, false);
            if (font->CalcTextSizeA(font->FontSize, FLT_MAX, 0.0f, text).x > roomForText)
            {
                text = KeyName(hotkey->key, true);
                if (font->CalcTextSizeA(font->FontSize, FLT_MAX, 0.0f, text).x > roomForText)
                    font = fonts.tabLabel;
            }
        }

        const ImVec2 textSize = font->CalcTextSizeA(font->FontSize, FLT_MAX, 0.0f, text);
        const ImVec2 textPos((capTopLeft.x + capBottomRight.x - textSize.x) * 0.5f,
                             (capTopLeft.y + capBottomRight.y - textSize.y) * 0.5f);

        drawList->PushClipRect(ImVec2(capTopLeft.x + 1, capTopLeft.y + 1),
                               ImVec2(capBottomRight.x - 1, capBottomRight.y - 1), true);
        /*
         * Twice: a dark pass a pixel low, then the real one. One extra AddText,
         * and it reads as stamped into the cap rather than printed on it.
         */
        drawList->AddText(font, font->FontSize, ImVec2(textPos.x, textPos.y + 1.0f), OUTLINE, text);
        drawList->AddText(font, font->FontSize, textPos, textColor, text);
        drawList->PopClipRect();
    }

    void ModeChips(const Control* control, ImVec2 topLeft, ImVec2 bottomRight)
    {
        if (!control)
            return;
        const Hotkey* hotkey = Find(control);
        const float   gap = Scaled(3.0f);
        const float   chipWidth = ((bottomRight.x - topLeft.x) - gap) * 0.5f;

        for (int i = 0; i < 2; ++i)
        {
            const ImVec2 chipTopLeft(topLeft.x + (chipWidth + gap) * i, topLeft.y);
            const ImVec2 chipBottomRight(chipTopLeft.x + chipWidth, bottomRight.y);
            ImGui::PushID(i);
            if (Chip("##mode", chipTopLeft, chipBottomRight, HOTKEY_MODE_NAMES[i],
                     hotkey && static_cast<int>(hotkey->mode) == i))
                if (Hotkey* edited = FindOrCreate(control))
                {
                    edited->mode = static_cast<HotkeyMode>(i);
                    Panel::Changed(control->id);
                }
            ImGui::PopID();
        }
    }

    /**
     * The typed field a slider hotkey is aimed with.
     *
     * A stepper is right for a Dropdown, where the values are named options and
     * there are a handful of them. It is wrong for a number: aiming a 1 to 130
     * slider meant holding an arrow down and watching it climb. This is the
     * same framed input the colour picker's hex field and the slider readout
     * use, so the three places the menu asks for a typed value look alike.
     *
     * The buffer is refreshed from the hotkey whenever the field is NOT the
     * active item, which is what lets an outside change (a Clear, or opening
     * the editor on a different control) show up without fighting whatever is
     * being typed.
     */
    void ValueField(const Control* control, ImVec2 topLeft, ImVec2 bottomRight)
    {
        Hotkey*     hotkey  = Find(control);
        const float current = hotkey ? hotkey->activeValue : DefaultTargetValue(*control);
        ImDrawList* drawList = ImGui::GetWindowDrawList();

        const Fonts& fonts = Panel::GetFonts();
        drawList->AddText(fonts.groupHeader, fonts.groupHeader->FontSize,
                          ImVec2(topLeft.x + Scaled(2.0f),
                                 (topLeft.y + bottomRight.y - fonts.groupHeader->FontSize) * 0.5f),
                          TEXT_LABEL, "VALUE");

        /*
         * The unit sits AFTER the number, the way the slider row it aims at
         * writes it, so "14 t" reads the same in both places. That means
         * reserving its width on the right first and hanging the field off what
         * is left, rather than pinning the field to the row edge.
         */
        const float unitWidth =
            (control->unit && control->unit[0])
                ? fonts.monospace->CalcTextSizeA(fonts.monospace->FontSize, FLT_MAX, 0.0f,
                                                 control->unit).x + Scaled(5.0f)
                : 0.0f;

        /*
         * Four characters wide, sized from the font rather than guessed, and
         * deliberately the same rule the slider readout's own field uses:
         * "1000" for inventoryPatternSeed, "-180" for playerListYaw, "20.0"
         * for oliveSmoothing. The face is monospaced, so one worst case sizes
         * them all, and the two places the menu accepts a typed number end up
         * the same size rather than merely similar.
         *
         * A longer value is not lost, InputText scrolls it; what is avoided is
         * empty box, which on a popup this narrow is the difference between a
         * field and a gap.
         */
        const float  fieldWidth =
            fonts.monospace->CalcTextSizeA(fonts.monospace->FontSize, FLT_MAX, 0.0f, "8888").x +
            Scaled(12.0f);
        const ImVec2 fieldBottomRight(bottomRight.x - unitWidth, bottomRight.y);
        const ImVec2 fieldTopLeft(fieldBottomRight.x - fieldWidth, topLeft.y);
        FramedRect(drawList, fieldTopLeft, fieldBottomRight, SUNKEN_BG, INPUT_RING,
                   Scaled(cardRadius));

        const int decimals = (control->type == ControlType::SliderInt) ? 0
                           : (control->decimals < 0)                   ? 0
                           : (control->decimals > 3)                   ? 3
                                                                       : control->decimals;

        ImGui::PushID(control);
        /*
         * GetID has to be asked for the same label the InputText below submits,
         * with the same id stack pushed, or the comparison never matches and
         * the buffer is rewritten under the cursor on every keystroke.
         */
        const ImGuiID fieldId = ImGui::GetID("##bindvalue");
        if (ImGui::GetActiveID() != fieldId)
            std::snprintf(fieldText, sizeof(fieldText), "%.*f", decimals,
                          static_cast<double>(current));

        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, 0.0f));
        ImGui::PushStyleColor(ImGuiCol_FrameBg, 0);
        ImGui::PushStyleColor(ImGuiCol_Text, TEXT_VALUE);
        ImGui::PushFont(fonts.monospace);
        ImGui::SetCursorScreenPos(
            ImVec2(fieldTopLeft.x + Scaled(6.0f),
                   (fieldTopLeft.y + fieldBottomRight.y - fonts.monospace->FontSize) * 0.5f));
        ImGui::SetNextItemWidth(fieldWidth - Scaled(12.0f));
        const bool entered = ImGui::InputText("##bindvalue", fieldText, sizeof(fieldText),
                                              ImGuiInputTextFlags_EnterReturnsTrue |
                                              ImGuiInputTextFlags_CharsDecimal |
                                              ImGuiInputTextFlags_AutoSelectAll);
        const bool committed = entered || ImGui::IsItemDeactivatedAfterEdit();
        ImGui::PopFont();
        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar();
        ImGui::PopID();

        if (committed)
        {
            /*
             * Clamped rather than refused, so a typo cannot aim a key somewhere
             * the slider itself can never go. config::ApplyValue clamps the
             * same bounds on load, so an out-of-range value could not survive a
             * save anyway.
             */
            float typed = static_cast<float>(std::atof(fieldText));
            /*
             * Rounded to the control's own precision, and before the clamp so
             * a value rounded onto a bound still lands on it.
             *
             * atof keeps the fraction, and nothing downstream does: DescribeValue
             * prints a SliderInt through %d, WriteValue narrows it with a cast,
             * and config.cpp stores what DescribeValue printed. So typing 14.7
             * left activeValue at 14.7 while the readout, the .cfg and the value
             * actually applied all said 14, and a bind that survived a save then
             * differed from the one in memory. Cast-to-int truncates toward zero
             * and would turn -14.7 into -14, so this rounds rather than casting.
             */
            if (control->type == ControlType::SliderInt)
                typed = std::floor(typed + 0.5f);
            if (typed < control->minValue) typed = control->minValue;
            if (typed > control->maxValue) typed = control->maxValue;
            if (Hotkey* edited = FindOrCreate(control))
            {
                edited->activeValue = typed;
                Panel::Changed(control->id);
            }
        }

        /* Display only, and never parsed back: the field holds the bare number. */
        if (unitWidth > 0.0f)
            drawList->AddText(fonts.monospace, fonts.monospace->FontSize,
                              ImVec2(fieldBottomRight.x + Scaled(5.0f),
                                     (topLeft.y + bottomRight.y - fonts.monospace->FontSize) * 0.5f),
                              TEXT_DIM, control->unit);
    }

    void ValuePicker(const Control* control, ImVec2 topLeft, ImVec2 bottomRight)
    {
        if (!control)
            return;

        /* A number is typed, not stepped. */
        if (control->type == ControlType::SliderInt ||
            control->type == ControlType::SliderFloat)
        {
            ValueField(control, topLeft, bottomRight);
            return;
        }

        Hotkey*     hotkey   = Find(control);
        ImDrawList* drawList = ImGui::GetWindowDrawList();

        if (control->type == ControlType::Toggle)
        {
            const float gap = Scaled(3.0f);
            const float chipWidth = ((bottomRight.x - topLeft.x) - gap) * 0.5f;
            for (int i = 0; i < 2; ++i)
            {
                const ImVec2 chipTopLeft(topLeft.x + (chipWidth + gap) * i, topLeft.y);
                const ImVec2 chipBottomRight(chipTopLeft.x + chipWidth, bottomRight.y);
                ImGui::PushID(200 + i);
                const bool selected = hotkey && (hotkey->activeValue >= 0.5f) == (i == 1);
                if (Chip("##val", chipTopLeft, chipBottomRight, i == 1 ? "On" : "Off", selected))
                    if (Hotkey* edited = FindOrCreate(control))
                    {
                        edited->activeValue = (i == 1) ? 1.0f : 0.0f;
                        Panel::Changed(control->id);
                    }
                ImGui::PopID();
            }
            return;
        }

        /*
         * A two-ended stepper. The forward-only chip this replaces cost five
         * clicks to go back one on a six-option Dropdown.
         *
         * Two kinds of stepping share it. A Dropdown wraps through its
         * options, and a MultiSelect steps as a bitmask over optionCount.
         * Both slider types were handed to ValueField above, because aiming a
         * 1 to 130 range meant holding an arrow down and watching it climb.
         *
         * Holding an arrow repeats, and the RATE accelerates while the STEP
         * stays at one option. Growing the step instead would skip options on
         * a long list and make the far end of a MultiSelect mask unreachable.
         *
         * Colour and Action never reach here at all: DrawEditor leaves the
         * value row out for both, because neither has a single number to aim
         * a key at.
         */
        FramedRect(drawList, topLeft, bottomRight, SUNKEN_BG, INPUT_RING, Scaled(cardRadius));

        Hotkey probe{};
        probe.control     = control;
        probe.activeValue = hotkey ? hotkey->activeValue : DefaultTargetValue(*control);
        char text[48];
        DescribeValue(probe, text, sizeof(text));

        ImFont*      monoFont = Panel::GetFonts().monospace;
        const ImVec2 textSize = monoFont->CalcTextSizeA(monoFont->FontSize, FLT_MAX, 0.0f, text);
        drawList->AddText(monoFont, monoFont->FontSize,
                          ImVec2((topLeft.x + bottomRight.x - textSize.x) * 0.5f,
                                 (topLeft.y + bottomRight.y - textSize.y) * 0.5f),
                          TEXT_VALUE, text);

        const float arrowWidth = Scaled(16.0f);
        for (int side = 0; side < 2; ++side)
        {
            const ImVec2 arrowTopLeft(side == 0 ? topLeft.x : bottomRight.x - arrowWidth, topLeft.y);
            const ImVec2 arrowBottomRight(arrowTopLeft.x + arrowWidth, bottomRight.y);
            ImGui::PushID(300 + side);
            ImGui::SetCursorScreenPos(arrowTopLeft);
            ImGui::InvisibleButton("##step",
                                   ImVec2(arrowWidth, arrowBottomRight.y - arrowTopLeft.y));
            /*
             * Read here rather than beside the triangle below, because this is
             * the one point where the arrow is the item ImGui last submitted.
             * The PushID(300 + side) above is what gives the two arrows two
             * separate ramps; without it both would key the same slot and each
             * would fade the other out.
             */
            const float hoverAmount = HoverFade(ImGui::GetItemID(), ImGui::IsItemHovered());

            /*
             * One step on press, then repeats while the arrow is held. Only
             * one arrow can hold ImGui's active id at a time, so a single pair
             * of counters serves both.
             */
            int repeats = ImGui::IsItemClicked() ? 1 : 0;
            if (ImGui::IsItemActive())
            {
                if (repeats > 0)
                {
                    stepHeldSeconds = 0.0f;
                    stepRepeatAccum = 0.0f;
                }
                else
                {
                    const float deltaSeconds = ImGui::GetIO().DeltaTime;
                    stepHeldSeconds += deltaSeconds;
                    if (stepHeldSeconds > STEP_REPEAT_DELAY)
                    {
                        /*
                         * The rate ramps over the second after the delay, so a
                         * nudge stays a nudge and a long hold crosses a wide
                         * range without becoming uncontrollable at the far end.
                         */
                        const float ramp     = Saturate((stepHeldSeconds - STEP_REPEAT_DELAY));
                        const float perSecond = STEP_RATE_SLOW +
                                                (STEP_RATE_FAST - STEP_RATE_SLOW) * ramp;
                        const float interval  = 1.0f / perSecond;
                        stepRepeatAccum += deltaSeconds;
                        while (stepRepeatAccum >= interval)
                        {
                            stepRepeatAccum -= interval;
                            ++repeats;
                        }
                    }
                }
            }

            if (repeats > 0)
            {
                if (Hotkey* edited = FindOrCreate(control))
                {
                    const int direction = (side == 0) ? -1 : 1;

                    /*
                     * Reading back from the hotkey that FindOrCreate may have
                     * just created, so the first click steps ONE increment from
                     * the seed rather than from zero.
                     */
                    if (control->type == ControlType::Dropdown)
                    {
                        const int count = control->optionCount > 0 ? control->optionCount : 1;
                        int stepped = static_cast<int>(edited->activeValue) + direction * repeats;
                        /* Modulo of a negative is negative in C++, so bias first. */
                        stepped = ((stepped % count) + count) % count;
                        edited->activeValue = static_cast<float>(stepped);
                    }
                    else
                    {
                        const int mask = (1 << control->optionCount) - 1;
                        int stepped = static_cast<int>(edited->activeValue) + direction * repeats;
                        edited->activeValue = static_cast<float>(stepped & mask);
                    }
                    Panel::Changed(control->id);
                }
            }
            ImGui::PopID();

            const float centerX = (arrowTopLeft.x + arrowBottomRight.x) * 0.5f;
            const float centerY = (arrowTopLeft.y + arrowBottomRight.y) * 0.5f;
            const float halfWidth = Scaled(3.5f);
            const float halfHeight = Scaled(4.0f);
            const ImU32 arrowColor = Mix(ARROW, TEXT_TITLE, hoverAmount);
            if (side == 0)
                drawList->AddTriangleFilled(ImVec2(centerX + halfWidth * 0.5f, centerY - halfHeight),
                                            ImVec2(centerX + halfWidth * 0.5f, centerY + halfHeight),
                                            ImVec2(centerX - halfWidth, centerY), arrowColor);
            else
                drawList->AddTriangleFilled(ImVec2(centerX - halfWidth * 0.5f, centerY - halfHeight),
                                            ImVec2(centerX - halfWidth * 0.5f, centerY + halfHeight),
                                            ImVec2(centerX + halfWidth, centerY), arrowColor);
        }
    }

    /* -------------------------------------------------------------- editor -- */

    /**
     * Only records the request. The OpenPopup call has to happen inside
     * DrawEditor, which runs after the main window has ended, or the popup is
     * parented to the window the right-click landed in and gets clipped by it.
     */
    void OpenEditor(const Control* control)
    {
        editorControl = control;
        CancelCapture();
        openEditorRequested = true;
    }

    void DrawEditor()
    {
        if (openEditorRequested)
        {
            ImGui::OpenPopup("##bind_editor");
            openEditorRequested = false;
        }
        if (!editorControl)
            return;

        const Control& control = *editorControl;

        /*
         * Tightened deliberately. The popup is four short rows and a header,
         * and at the old 10px padding with 8px between every one of them it
         * read as a dialog with something missing rather than as a compact
         * editor.
         *
         * At 150 the popup is as narrow as its contents allow, and three things
         * had to give to get there: the header dropped its "KEYBIND" caption so
         * the control's own name has the full width, the footer's left chip
         * reads "MANAGE" rather than "MANAGE ALL", and the value row is
         * labelled "VALUE" rather than "SET TO". Narrower still and the two
         * footer labels are what clip first.
         */
        constexpr float POPUP_WIDTH         = 150.0f;
        constexpr float POPUP_PADDING       = 8.0f;
        constexpr float POPUP_HEADER_HEIGHT = 24.0f;
        constexpr float POPUP_ROW_HEIGHT    = 21.0f;
        constexpr float POPUP_GAP           = 5.0f;
        constexpr float POPUP_CAP_HEIGHT    = 30.0f;   /* the SET cap, plus its 3px seat */
        constexpr float POPUP_FOOTER_HEIGHT = 20.0f;

        /*
         * Everything except a Colour and an Action gets a value row. A slider
         * used to be excluded too, which left its bind stuck on whatever
         * FindOrCreate seeded with no control anywhere to aim it: Apply has
         * always driven slider binds correctly, so the support existed and was
         * simply unreachable. Sliders now get the typed field in ValueField,
         * everything else the stepper.
         *
         * Deliberately the same expression as the manager's own gate in
         * Panel::DrawHotkeyManager. The two are a mirror, so they are worth
         * reading side by side.
         */
        const bool hasValueRow = (control.type != ControlType::Color &&
                                  control.type != ControlType::Action);

        const float width      = Scaled(POPUP_WIDTH);
        const float innerWidth = width - Scaled(POPUP_PADDING) * 2.0f;
        /*
         * Measured from the same constants the body lays out with, so the two
         * cannot drift: a height computed from stale numbers leaves either a
         * dead strip under the footer or a footer clipped by the popup edge.
         */
        const float height = Scaled(POPUP_HEADER_HEIGHT) + Scaled(POPUP_PADDING) +
                             Scaled(POPUP_CAP_HEIGHT) + Scaled(POPUP_GAP) +
                             Scaled(POPUP_ROW_HEIGHT) +
                             (hasValueRow ? Scaled(POPUP_GAP) + Scaled(POPUP_ROW_HEIGHT) : 0.0f) +
                             Scaled(POPUP_GAP) + Scaled(POPUP_FOOTER_HEIGHT) +
                             Scaled(POPUP_PADDING);

        ImGui::SetNextWindowSize(ImVec2(width, height));
        /*
         * This push and its pop straddle the whole BeginPopup/else pair, which
         * is why the `if (!editorControl) return` above sits before it. Any
         * early return added between the two leaks a style entry every frame
         * until ImGui asserts on an unbalanced stack.
         */
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
                /*
         * NoBackground for the same reason the colour picker uses it: this body
         * is drawn at Scaled(panelRadius) and ImGui would fill the same rect at
         * style.PopupRounding, which follows cardRadius. Raising PopupRounding
         * to match is not the fix, because the combobox popups depend on it
         * staying on the card radius.
         */
        if (ImGui::BeginPopup("##bind_editor", ImGuiWindowFlags_NoBackground))
        {
            ImDrawList*  drawList = ImGui::GetWindowDrawList();
            const ImVec2 windowTopLeft = ImGui::GetWindowPos();
            const ImVec2 windowBottomRight(windowTopLeft.x + width, windowTopLeft.y + height);

            drawList->AddRectFilled(windowTopLeft, windowBottomRight, POPUP_BG, Scaled(panelRadius));
            drawList->AddRect(ImVec2(windowTopLeft.x - 1, windowTopLeft.y - 1),
                              ImVec2(windowBottomRight.x + 1, windowBottomRight.y + 1), POPUP_RING,
                              Scaled(panelRadius));
            drawList->AddRect(windowTopLeft, windowBottomRight, OUTLINE, Scaled(panelRadius));

            const ImVec2 headerBottomRight(windowBottomRight.x,
                                           windowTopLeft.y + Scaled(POPUP_HEADER_HEIGHT));
            VerticalGradient(drawList, windowTopLeft, headerBottomRight, HEADER_TOP,
                             GROUP_HEADER_BOTTOM, Scaled(panelRadius), ImDrawFlags_RoundCornersTop);
            drawList->AddLine(ImVec2(windowTopLeft.x, headerBottomRight.y),
                              ImVec2(windowBottomRight.x, headerBottomRight.y), accent);

            const Fonts& fonts = Panel::GetFonts();
            /*
             * The control's name alone. A "KEYBIND" caption beside it ate two
             * thirds of a 150px header and left the name with room for about
             * ten characters, which is the half that actually identifies what
             * is being bound.
             *
             * Elided rather than clipped: AddText with a clip rectangle cuts a
             * glyph in half mid-stroke, which reads as a rendering fault. The
             * ellipsis says the name is longer than the box on purpose.
             */
            const float labelRoom = width - Scaled(9.0f) * 2.0f;
            char        headerText[64];
            std::snprintf(headerText, sizeof(headerText), "%s", control.label);
            if (fonts.groupHeader->CalcTextSizeA(fonts.groupHeader->FontSize, FLT_MAX, 0.0f,
                                                 headerText).x > labelRoom)
            {
                for (int cut = static_cast<int>(std::strlen(headerText)); cut > 1; --cut)
                {
                    headerText[cut - 1] = '\0';
                    char probe[68];
                    std::snprintf(probe, sizeof(probe), "%s...", headerText);
                    if (fonts.groupHeader->CalcTextSizeA(fonts.groupHeader->FontSize, FLT_MAX, 0.0f,
                                                         probe).x <= labelRoom)
                    {
                        std::snprintf(headerText, sizeof(headerText), "%s", probe);
                        break;
                    }
                }
            }
            drawList->AddText(fonts.groupHeader, fonts.groupHeader->FontSize,
                              ImVec2(windowTopLeft.x + Scaled(9.0f),
                                     windowTopLeft.y + (Scaled(POPUP_HEADER_HEIGHT) - fonts.groupHeader->FontSize) * 0.5f),
                              TEXT_PICKER_TITLE, headerText);

            const float x = windowTopLeft.x + Scaled(POPUP_PADDING);
            float       y = headerBottomRight.y + Scaled(POPUP_PADDING);

            /*
             * At 238 wide the full key name always fits, so this is where the
             * truth lives that the manager's list column has to abbreviate.
             */
            /*
             * Three design pixels shorter than the block it occupies: Keycap
             * draws its seat in the band below the rect it is given, so the
             * caller has to budget for it.
             */
            Keycap("##cap", &control, ImVec2(x, y),
                   ImVec2(x + innerWidth, y + Scaled(POPUP_CAP_HEIGHT) - Scaled(3.0f)), true);
            y += Scaled(POPUP_CAP_HEIGHT) + Scaled(POPUP_GAP);

            ModeChips(&control, ImVec2(x, y), ImVec2(x + innerWidth, y + Scaled(POPUP_ROW_HEIGHT)));
            y += Scaled(POPUP_ROW_HEIGHT) + Scaled(POPUP_GAP);

            if (hasValueRow)
            {
                ValuePicker(&control, ImVec2(x, y),
                            ImVec2(x + innerWidth, y + Scaled(POPUP_ROW_HEIGHT)));
                y += Scaled(POPUP_ROW_HEIGHT) + Scaled(POPUP_GAP);
            }

            /* ---- footer ---- */
            /*
             * CLEAR is sized to its own label and MANAGE ALL takes what is
             * left, rather than both being fixed. A fixed pair only balances
             * at one popup width, and the last time the width moved the two
             * stopped adding up to the row.
             */
            const float clearWidth  = Scaled(54.0f);
            const float manageWidth = innerWidth - clearWidth - Scaled(4.0f);
            /*
             * The editor cannot open the manager itself, it does not own it, so
             * it leaves a flag for Panel to pick up on its next frame. The
             * control is stored alongside so the manager opens with this row
             * selected.
             */
            if (Chip("##manage", ImVec2(x, y),
                     ImVec2(x + manageWidth, y + Scaled(POPUP_FOOTER_HEIGHT)), "MANAGE", false))
            {
                managerTarget = &control;
                managerRequestPending = true;
                CancelCapture();
                ImGui::CloseCurrentPopup();
            }

            const ImVec2 clearTopLeft(x + manageWidth + Scaled(4.0f), y);
            const ImVec2 clearBottomRight(clearTopLeft.x + clearWidth,
                                          y + Scaled(POPUP_FOOTER_HEIGHT));
            ImGui::SetCursorScreenPos(clearTopLeft);
            ImGui::InvisibleButton("##clear", ImVec2(clearBottomRight.x - clearTopLeft.x,
                                                           clearBottomRight.y - clearTopLeft.y));
            /*
             * CLEAR is hand-rolled rather than a Chip, because its face and
             * text are the danger pair, so it needs its own ramp. Taken from
             * the button just submitted, and taken before the click test below,
             * which reads the same item and is unaffected by drawing between
             * the two.
             */
            const float hoverAmount = HoverFade(ImGui::GetItemID(), ImGui::IsItemHovered());
            FramedRect(drawList, clearTopLeft, clearBottomRight,
                       Mix(DANGER_FACE, Hex(0x2A1A1E), hoverAmount), DANGER_RING,
                       Scaled(buttonRadius));
            const ImVec2 textSize = fonts.groupHeader->CalcTextSizeA(
                fonts.groupHeader->FontSize, FLT_MAX, 0.0f, "CLEAR");
            drawList->AddText(fonts.groupHeader, fonts.groupHeader->FontSize,
                              ImVec2((clearTopLeft.x + clearBottomRight.x - textSize.x) * 0.5f,
                                     (clearTopLeft.y + clearBottomRight.y - textSize.y) * 0.5f),
                              DANGER_TEXT, "CLEAR");
            if (ImGui::IsItemClicked())
            {
                Remove(&control);
                Panel::Changed(control.id);
                CancelCapture();
                ImGui::CloseCurrentPopup();
            }

            ImGui::EndPopup();
        }
        else
        {
            /*
             * The popup went away (clicked off, or one of the footer buttons
             * closed it), so drop the subject and disarm: leaving capture on
             * would have the next surface open already listening for a key.
             */
            editorControl = nullptr;
            CancelCapture();
        }
        ImGui::PopStyleVar();
    }
}
