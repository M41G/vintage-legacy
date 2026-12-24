#pragma once

/*
 * A forward declaration. It tells the compiler that a struct named Settings
 * exists, without saying what is inside it, which is all that is needed to
 * declare a reference to one further down. C++ has no import statement: the
 * alternative here is #include "vars.h", and #include literally pastes that
 * whole file in at this point, so every file that includes defs.h would be
 * rebuilt whenever a single default in vars.h changed.
 */
struct Settings;
struct ImDrawList;
struct ImVec2;

/**
 * The menu described as data, exactly the way the design reference describes
 * it: the ControlType tag, the four nesting levels (Control, Group, Tab and
 * Category) and the three functions that hand the tables out. Drawing walks
 * these tables, and so do config load and save, the hotkey system and the
 * search box, so a control exists in one place only.
 *
 * A namespace is this codebase's package, so every name below is really
 * menu::Control, menu::Tab and so on. This header is the published interface,
 * and defs.cpp is the body that fills the tables in.
 *
 * Owns the type vocabulary and the erased-pointer contract: Control::type is
 * the only record of what Control::value points at. Owns no values (they are
 * Settings fields, in vars.h), no table contents (defs.cpp), no drawing and no
 * persistence. There is deliberately no per-ControlType union, no variant and
 * no runtime type check; the pairing is enforced only by the factories in
 * defs.cpp being the sole construction path. The option strings
 * Control::options points at (TARGET_OPTIONS, HUD_PANEL_OPTIONS and the rest)
 * are in vars.h too, not here.
 */
namespace menu
{
    /**
     * What Control::value points at, and the only thing that says so:
     *
     *     Toggle       bool
     *     SliderInt    int, bounded by Control::minValue and maxValue
     *     SliderFloat  float, bounded by the same two fields
     *     Dropdown     int index into Control::options
     *     MultiSelect  int bitmask over Control::options, where bit N means
     *                  option N is on
     *     Color        ColorValue
     *     Action       nothing at all; Control::value stays null and
     *                  Control::action holds the function to run
     *
     * MultiSelect borrows Dropdown's int slot, so it needs no new storage type
     * in Settings. It does still need its own case everywhere the tag is
     * switched on: config::WriteControl prints the option names as a bracketed
     * list, config::ApplyValue tokenises them back into a mask, and
     * hotkeys::DescribeValue formats it as "N selected".
     *
     * Action is the odd one out, and the note over Control says what that
     * costs: it is a control that DOES something rather than one that HOLDS
     * something, so it is the only tag whose value pointer is null by design.
     * Anything that switches on the tag and reaches for a value has to skip it
     * rather than cast it.
     *
     * The `class` in `enum class` scopes the names, so it is always
     * ControlType::Toggle and never a bare Toggle, and the enum will not
     * quietly turn itself into an int the way a plain C enum does.
     */
    enum class ControlType { Toggle, SliderInt, SliderFloat, Dropdown,
                             MultiSelect, Color, Action, Text };

    /**
     * One control: a ControlType tag, a borrowed pointer into Settings, and
     * whichever of the trailing fields that tag implies.
     *
     * `value` is a `void*`, which is C++ for "the address of something, and
     * the compiler has been told to forget what". `type` is the only surviving
     * record of what actually lives at that address. Java would write this as
     * an Object field plus an instanceof check before each cast; here there is
     * no instanceof and no cast check, so a wrong tag is not an exception, it
     * is a misread block of memory.
     *
     * Borrowed also means not owned. A Control stores an address, never a
     * copy, and nothing here is garbage collected, so whoever owns the
     * Settings has to keep it alive for as long as the tables are used. See
     * BuildControls.
     *
     * Build these with the factories in defs.cpp and nothing else. Nothing
     * checks that `type` agrees with what `value` points at; every consumer
     * does a bare static_cast keyed on `type`. A hand-written brace
     * initialiser that tags a float& as ControlType::SliderInt compiles
     * cleanly and then reinterprets the float's bit pattern as an int in
     * config::WriteControl, in hotkeys::ReadValue and on the drawing path: the
     * .cfg file gets an eight-digit garbage number and the slider snaps to a
     * clamp bound on the next load.
     *
     * Action is the one kind with no storage behind it. There is no Settings
     * field under an Action, so `value` stays null and `action` carries the
     * function instead. Nothing persists it: config has no value to write and
     * no key to read back, so a button leaves no trace in the .cfg and a .cfg
     * can never turn one on. Nothing can bind a key to it either, because a
     * hotkey works by reading and writing the value a control points at, and
     * there is nothing here to read or write.
     *
     * `id` must be unique across the whole tree, not just within its Group.
     * FindControl in config.cpp walks every tab and returns the first match,
     * so two controls sharing an id both get written to the file, only the
     * first ever loads back, and a hotkey addressed to the second lands on the
     * first.
     */
    struct Control
    {
        ControlType        type;

        /** Key in the .cfg file, and the address a hotkey targets. */
        const char*        id;

        const char*        label;

        /** Borrowed, points into one Settings. Read `type` before casting it. */
        void*              value;

        /** Dropdown and MultiSelect only. */
        const char* const* options = nullptr;

        /** Length of `options`, deduced by the factory, never hand-written. */
        int                optionCount = 0;

        /**
         * SliderInt and SliderFloat: the range offered on screen, and the
         * bounds config::ApplyValue clamps an out-of-range saved value into.
         */
        float              minValue = 0.0f;
        float              maxValue = 0.0f;

        /** SliderFloat only: digits shown after the decimal point. */
        int                decimals = 2;

        /**
         * Pasted straight after the number with no separator inserted, so the
         * leading space in " ms", " t" and " px" and its absence in "%", "x"
         * and the UTF-8 degree sign are both deliberate. Normalising them to
         * one convention rewrites the on-screen readout and every comment in
         * the .cfg file: either the degrees gain a space or the milliseconds
         * lose theirs.
         */
        const char*        unit = "";

        /**
         * Action only: what the button runs when it is pressed. Null for every
         * other type, exactly as `value` is null for Action.
         *
         * A field of its own rather than a second use of `value`, because a
         * function pointer put through a void* is not a round trip the
         * standard promises: the two are allowed to be different sizes, and
         * casting back is at best implementation defined. Keeping them apart
         * also keeps the contract at the top of this struct true, that the tag
         * tells you what the pointer is, with no tag meaning two things at
         * once.
         *
         * `void (*action)()` is a pointer to a function taking nothing and
         * returning nothing. Java would hand a Runnable here and JavaScript
         * would hand the function itself; C++ has no closure in a plain
         * pointer, so whatever is stored has to be a free function that
         * already knows what to work on. See ResetStyleDefaults in defs.cpp.
         */
        void             (*action)() = nullptr;

        /**
         * Text only: how many bytes the buffer at `value` holds, terminator
         * included. Zero for every other type.
         *
         * Last in the struct on purpose, and it has to stay last. Every Make*
         * factory below builds its Control with a positional aggregate
         * initialiser, so a field inserted anywhere above this one silently
         * repoints all of them at the wrong members: put it beside
         * `optionCount` and MakeSlider's minValue lands here instead, with no
         * diagnostic anywhere. MakeText assigns it by name for the same reason.
         *
         * A C array carries no length in C++, which is why this has to travel
         * beside the pointer at all. Nothing checks it against the real buffer:
         * MakeText deduces it from the array it is handed, and that is the only
         * thing keeping the two in step.
         */
        int                capacity = 0;

        /**
         * A view of state that lives elsewhere (the Skins tab shows one item's
         * skin at a time): never written to a .cfg, never read back from one.
         * After `capacity` for the same positional-initialiser reason.
         */
        bool               transient = false;

        /**
         * What the control is for, shown from an (i) mark after its label when
         * hovered. Null for none. After `capacity` like `transient`, so the
         * positional factories are untouched; set through Info() in defs.cpp.
         */
        const char*        info = nullptr;
        /** A Color drawn on the Toggle row directly above it, left of the switch, instead of on a row of its own. */
        bool               inlined = false;
        /** A Color's picker also holds these: the Colors among them as tabs, the rest as rows under the picker. */
        const Control*     extras = nullptr;
        int                extrasCount = 0;

        // the row is hidden while *hideWhenOn is true, *hideWhenOff false or *hideWhenZero 0: a setting that does nothing then (Delta,
        // with Body yaw Off or a random breaker delta). Both point at live settings, read every frame
        const bool*        hideWhenOn = nullptr;
        const bool*        hideWhenOff = nullptr;
        const int*         hideWhenZero = nullptr;
        // an Action drawn greyed out and not clickable while *disabledWhenOff is false (Teleport without sv_cheats)
        const bool*        disabledWhenOff = nullptr;
        // a SliderFloat drawn as a round dial: an angle in degrees against straight ahead, -180..180, 0 at the top, right positive
        bool               dial = false;
    };

    /**
     * A titled card of Controls: the unit the content grid lays out, and the
     * innermost brace level in a .cfg file.
     */
    struct Group
    {
        const char*    title;
        const Control* controls;
        int            controlCount;

        /** When set, the card only shows while *selector == selectorValue (one weapon type at a time). */
        int*           selector = nullptr;
        int            selectorValue = 0;

        /** A second condition of the same kind, both must hold (one condition's card, and only for one mode). */
        int*           selector2 = nullptr;
        int            selectorValue2 = 0;

        /** 0 = left, 1 = right; -1 deals the card to the next column in turn. */
        int            column = -1;
    };

    /**
     * A named page of Groups. One sidebar entry, addressed everywhere by flat
     * index into Tabs(); Panel::tabIndex is such an index.
     */
    /**
     * Which glyph the sidebar draws to the left of a tab name.
     *
     * A name, not a picture. Nothing here is an image file or a font glyph:
     * menu.cpp draws each one out of lines and circles at whatever size the
     * sidebar asks for, so they stay crisp at every DPI and the project needs
     * no icon font. Adding one means adding a case there and nothing else.
     */
    enum class TabIcon
    {
        Crosshair,   /* aim, targeting                */
        Scope,       /* assisted aim                  */
        Compass,     /* angles and orientation        */
        Globe,       /* the world                     */
        Person,      /* other players                 */
        Crate,       /* inventory and items           */
        Sliders,     /* general settings              */
        Braces,      /* scripting                     */
        List,        /* a roster                      */
        Droplet,     /* styling, colour and corners   */
        Rifle,       /* weapons: the AK-47 glyph of the weapon icon font */
        Terminal,    /* debug: a prompt                */
        Grenade,     /* grenade lineups               */
        Roster,      /* one player out of a list      */
    };

    struct Tab
    {
        const char*  name;

        /**
         * Last in the list so the field could be added without disturbing the
         * positional initialisers already in defs.cpp, and defaulted so a tab
         * that does not care still draws something rather than nothing.
         */
        const Group* groups;
        int          groupCount;
        TabIcon      icon = TabIcon::Sliders;
        /**
         * Draws a pane that stays put right of the cards while they scroll: a
         * preview of what the page's controls change. Null for a page of cards only.
         */
        void       (*pane)(ImDrawList* drawList, ImVec2 topLeft, ImVec2 bottomRight) = nullptr;

        /**
         * Draws whatever the page shows under its cards that is not a list of
         * controls (the Skins tab's weapon grid), at the cursor and across the
         * page's width, leaving the cursor under it. Null for a page of cards only.
         */
        void       (*body)() = nullptr;
    };

    /**
     * A sidebar heading over a contiguous slice of the flat tab array. The
     * slices are hardcoded offsets and counts in defs.cpp rather than anything
     * derived, so the order of that array is load-bearing: see the note over
     * categories[].
     */
    struct Category
    {
        const char* name;
        const Tab*  tabs;
        int         tabCount;
    };

    /**
     * Points every Control::value at a field of `settings`. Call once, from
     * Panel::Init, before anything walks the tables.
     *
     * The `&` makes this a reference parameter, so the caller's own Settings
     * arrives rather than a copy. That is the whole point: the addresses taken
     * here have to be addresses inside the struct the menu goes on editing.
     * Java hands objects around this way by default; C++ would have copied the
     * struct without the `&`, and every control would then point into a
     * temporary that dies when this function returns.
     *
     * Latched: later calls are ignored and the tables stay bound to the first
     * Settings they ever saw, so calling this again with a second instance is
     * a silent no-op and the new menu would edit the old struct. `settings`
     * must also outlive every use of the tables. It does today only because it
     * is Panel::settings, a member of the function-local singleton in
     * Panel::Get.
     */
    void BuildControls(Settings& settings);

    /**
     * The sidebar categories, each a contiguous slice of Tabs(). This is the
     * shape the sidebar and config::Save walk.
     *
     * A C++ array carries no length of its own, so the count comes back
     * through a reference parameter instead of arriving with the pointer the
     * way a Java array's .length would.
     *
     * @param outCount  set to the number of categories
     * @return          the first category, or nullptr until BuildControls has
     *                  run
     */
    const Category* Categories(int& outCount);

    /**
     * The flat tab array. This is the shape lookups walk (config's FindControl
     * and ForEachControl, and the search box), and what Panel::tabIndex
     * indexes. A tab reachable here but not through any Category is counted in
     * the .cfg header and then never written to the body.
     *
     * @param outCount  set to the number of tabs
     * @return          the first tab, or nullptr until BuildControls has run
     */
    const Tab* Tabs(int& outCount);
}
