#pragma once

/*
 * Every value the menu edits, as one flat struct, plus the compiled-in
 * defaults, the ColorValue type and the combo option tables.
 *
 * Owns the values, their defaults, and the option strings that
 * Control::options points at. Owns no behaviour: it does not resolve a
 * ColorValue into a drawable colour (ResolveColor does that), does not know
 * which ControlType edits which field, and carries no range information. Each
 * slider's minValue and maxValue bounds live in the factory call in defs.cpp,
 * not next to the default here, so a default edited out of range is saved
 * verbatim and only snaps into range on the next load, where
 * config::ApplyValue clamps it.
 *
 * Field names are the design reference's own control ids, and defs.cpp reuses
 * them verbatim as Control::id, so this struct and a .cfg file can be diffed
 * line for line.
 */

/**
 * A colour that is not necessarily one colour.
 *
 * `mode` decides how many of the three stops matter:
 *
 *     Solid     primary only
 *     Gradient  primary to secondary
 *     3 layer   primary to secondary to tertiary
 *     Pulse     oscillates between primary and secondary at `speed` cycles
 *               per second
 *
 * Anything that just wants "the colour right now" calls ResolveColor.
 *
 * The `= ...` after each field is its default, applied to every ColorValue
 * that does not say otherwise, which is why there is no constructor here. The
 * struct stays a plain aggregate, so brace initialisation fills the fields in
 * declaration order.
 */
struct ColorValue
{
    /**
     * Settings brace-initialises this first stop only, as `{ { r, g, b, a } }`,
     * and lets the rest take their in-class defaults. Adding a member above
     * this one silently repoints every single one of those initialisers at the
     * new field: all four configured colours go white and the new field takes
     * the RGBA that was meant for primary.
     *
     * `float primary[4]` is four floats stored inside the struct itself, not a
     * reference to an array object held elsewhere, so copying a ColorValue
     * copies the twelve numbers with it.
     */
    float primary[4]   = { 1.0f, 1.0f, 1.0f, 1.0f };
    float secondary[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    float tertiary[4]  = { 0.0f, 0.0f, 0.0f, 1.0f };

    /** Index into COLOR_MODE_NAMES. */
    int   mode         = 0;

    /** Pulse cycles per second. */
    float speed        = 1.0f;
};

/**
 * ColorValue::mode indexes this. The .cfg file stores the NAME rather than the
 * index, so renaming an entry makes every saved colour using that mode load
 * back with whatever mode it happened to hold. config.cpp also hardcodes the
 * length in two places (WriteColor clamps to 3, Load's search runs to 4), so a
 * fifth mode is clamped away on save and unrecognised on load.
 *
 * `inline` on a variable in a header means every .cpp that includes this file
 * shares one table rather than each carrying a private copy of it. It is not
 * what allows a const array to live in a header: a const at namespace scope is
 * file-private by default in C++, so this would link either way. `inline` is
 * what makes all those copies collapse into a single object at one address.
 */
inline const char* const COLOR_MODE_NAMES[] = { "Solid", "Gradient", "3 layer", "Pulse" };

/**
 * How many stops each mode actually uses. Parallel to COLOR_MODE_NAMES in
 * order and in length. config::WriteColor emits exactly this many, so inert
 * stops never reach the file; an entry larger than 3 reads past the end of its
 * three-pointer stops[] array.
 *
 * `constexpr` means the values are fixed at compile time, the way Java's
 * `static final` is.
 */
inline constexpr int COLOR_MODE_STOP_COUNTS[] = { 1, 2, 3, 2 };

/**
 * Every value the menu edits. One instance, reached through
 * Panel::GetSettings(), and the one BuildControls is handed. Field names
 * follow the ids in the design reference so the two can be diffed.
 *
 * GetSettings hands back a `Settings&`, a reference: writing to what comes
 * back writes straight into the menu's own struct. In Java terms it returns
 * the object itself and never a defensive copy, and a control's void* is an
 * address inside this one instance.
 */
struct Settings
{
    /* ---- Pepper / SKILLET ---- */
    bool  pepperEnabled        = true;
    int   pepperTarget    = 0;
    int   pepperFieldOfView       = 180;
    int   pepperMinimumBite       = 41;
    bool  pepperAutoSear      = true;
    bool  pepperAutoZoom     = false;
    /* ---- Pepper / ACCURACY ---- */
    int   pepperRipeness        = 62;
    bool  pepperPreferSafePoint      = true;
    int   pepperForceTorso      = 24;
    int   pepperSlicePoints     = 1;
    /* ---- Pepper / EXPLOITS ---- */
    bool  exploitDoubleDip        = true;
    bool  exploitHideCrumbs        = true;
    int   exploitShiftAmount     = 14;
    int   exploitChargeMode      = 0;

    /* ---- Olive / OLIVE ASSIST ---- */
    bool  oliveEnabled        = true;
    int   oliveTriggerKey       = 1;
    float oliveSmoothing    = 4.2f;
    float oliveFieldOfView       = 3.5f;
    int   oliveRecoilHorizontal      = 70;
    int   oliveRecoilVertical      = 85;
    /* ---- Olive / TRIGGERBOT ---- */
    bool  triggerEnabled        = false;
    int   triggerReactionDelay     = 120;
    int   triggerRipeness        = 70;
    int   triggerSlices        = 1;
    /* ---- Olive / MOVEMENT ---- */
    bool  movementPopcorn      = true;
    int   movementPopcornChance     = 88;
    bool  movementAutoDrift    = true;
    bool  movementQuickBrake      = false;
    bool  movementSlideWalk     = true;

    /* ---- Basil / BASIL ---- */
    bool  basilEnabled        = true;
    int   basilYawBase       = 0;
    int   basilJitterRange       = 28;
    bool  basilFakePitch     = true;
    int   basilRoll      = 0;
    /* ---- Basil / DESYNC ---- */
    int   desyncMode      = 2;
    int   desyncLeftLimit      = 58;
    int   desyncRightLimit     = 58;
    bool  desyncAvoidOverlap   = true;
    /* ---- Basil / FAKE LAG ---- */
    bool  fakeLagEnabled        = true;
    int   fakeLagMode      = 1;
    int   fakeLagLimit     = 12;
    int   fakeLagVariance       = 35;

    /* ---- Players / PLAYERS ---- */
    bool  playerEspEnabled        = true;
    int   playerCrate       = 2;
    ColorValue playerCrateColor  { { 0.28f, 0.55f, 1.00f, 1.00f } };
    bool  playerHealthBar        = true;
    bool  playerNameTag      = true;
    bool  playerWeapon       = false;
    /* ---- Players / EFFECTS ---- */
    int   playerChams     = 1;
    ColorValue playerChamsColor{ { 0.78f, 0.33f, 0.98f, 0.90f } };
    int   playerGlowIntensity      = 46;
    int   playerSharpen     = 18;

    /* ---- World / WORLD ---- */
    int   worldRemovals       = 2;
    int   worldNightMode     = 35;
    ColorValue worldSkyColor   { { 0.30f, 0.48f, 0.60f, 1.00f } };
    bool  worldDisableFog       = true;
    /* ---- World / SCREEN ---- */
    bool  screenHitMarker       = true;
    bool  screenBiteIndicator       = true;
    bool  screenSpectatorList      = false;
    bool  screenWatermark = true;
    bool  screenKeybinds  = true;

    /**
     * The only ControlType::MultiSelect field. A bitmask, not an index: bit N
     * means option N of HUD_PANEL_OPTIONS is on. The 0b prefix writes the mask
     * in binary so the individual bits are visible, but it reads RIGHT to left
     * against the option list: the rightmost digit is bit 0. So 0b01011 is
     * Keybinds, Spectators and Fps, not the first three.
     *
     * The bit-to-name mapping exists nowhere but the pairing of this field with
     * HUD_PANEL_OPTIONS in the MakeMultiSelect call in defs.cpp.
     */
    int   screenPanels    = 0b01011;

    /* ---- Inventory / LOADOUT ---- */
    bool  inventoryEnabled        = true;
    int   inventoryKnife     = 1;
    int   inventoryGloves     = 3;
    int   inventoryDisplayedRank      = 4;
    /* ---- Inventory / ITEM EDITOR ---- */
    int   inventoryWeapon       = 0;
    int   inventoryFinish      = 1;
    float inventoryWear      = 0.07f;
    int   inventoryPatternSeed      = 387;
    bool  inventoryStatTrak        = true;
    /* ---- Inventory / MODEL ---- */
    bool  inventoryCustomAgent     = false;
    int   inventoryAgent    = 1;
    int   inventoryMusicKit     = 1;

    /* ---- Main / GENERAL ---- */
    int   menuKey       = 0;
    bool  thirdPerson     = false;
    int   gameFieldOfView       = 98;
    int   viewModelFieldOfView        = 68;
    bool  animatedClanTag      = true;
    /* ---- Main / CHAT & LOBBY ---- */
    bool  autoAcceptMatch    = true;
    bool  revealRanks      = true;
    bool  stripChatColors     = false;
    /* ---- Main / MENU ---- */
    ColorValue accentColor  { { 0.298f, 0.553f, 1.00f, 1.00f } };

    /**
     * What the panel calls itself: the title-bar word and the watermark's
     * first segment.
     *
     * A fixed char array rather than a std::string, like every other value
     * here, so a Settings is still a plain block of memory that Control::value
     * can point into and config.cpp can read and write without allocating.
     * The 32 is the whole budget including the terminator; the input field
     * stops accepting characters at 31.
     */
    char  menuName[32]        = "Vintage";

    int   backgroundBlur      = 22;
    int   interfaceScale     = 100;
    bool  animationsEnabled      = true;

    /* ---- Scripts / SCRIPT ENGINE ---- */
    bool  scriptsEnabled       = true;
    bool  scriptsAutoReload   = true;
    int   scriptsUpdateInterval     = 16;
    int   scriptsConsoleOutput      = 1;

    /*
     * ---- Playerlist ----
     *
     * The reference stores these per player. One shared set is enough to drive
     * the layout; widen to arrays when the values need to mean anything.
     */
    bool  playerListOverrideAngles   = false;
    int   playerListYaw      = 0;
    int   playerListPitch    = 0;
    int   playerListPriority     = 2;
    int   playerListNickname     = 0;
    bool  playerListWhitelist    = false;
    bool  playerListSkipRender = false;
    bool  playerListMuteMicrophone  = false;
    bool  playerListMuteMessages = false;
    bool  playerListForceTorso   = false;
    int   playerListRipenessOverride   = 60;
    ColorValue playerListEspColor  { { 1.00f, 0.55f, 0.13f, 1.00f } };

    /*
     * ---- Style ----
     *
     * The menu describing its own appearance. These are ordinary settings in
     * every respect that matters here: they sit in this struct, defs.cpp binds
     * controls to them by id, and config writes and reads them from the .cfg
     * exactly like everything above. Nothing about them is special-cased.
     *
     * What is special is the defaults. Every value below is the look the menu
     * ships with, transcribed from the constants in style.h (PANEL_RADIUS,
     * CARD_RADIUS, BUTTON_RADIUS, shadowSpread, shadowStrength) and from the
     * literals the sidebar draws its pill and icons with. A fresh config, and
     * equally a config written before this block existed, therefore draws the
     * panel exactly as it draws today. Change one of these numbers and the
     * shipped look changes with it, silently and everywhere, for every user who
     * never opened the Style tab.
     *
     * The percentages are percentages because a slider's slot is an int:
     * styleShadowStrength 60 means 0.6 of the nominal shadow weight, and
     * Panel::Draw does the divide by 100 when it republishes into
     * theme::shadowStrength. The pixel fields are design pixels, so they go
     * through theme::Scaled() at the point of use like every other size in
     * style.h, not before they are stored here.
     *
     * styleShadowColor's alpha is NOT ignored. DropShadow folds it into the
     * peak that the whole stack's falloff is built from, so the picker's alpha
     * slider fades the entire cast rather than one layer of it. The trap is the
     * bottom of that slider: alpha 0 removes the shadow outright, nothing on
     * the Style tab says so, and the user then goes looking for the strength
     * slider, which is still sitting at 90, to explain a shadow the colour
     * picker turned off. See the note on theme::shadowColor.
     */
    ColorValue styleShadowColor  { { 0.0f, 0.0f, 0.0f, 1.00f } };
    int   styleShadowStrength    = 70;   /* percent of the shipped weight */
    int   styleShadowSize        = 96;   /* design pixels of spread       */

    /**
     * How solid the well behind the selected sidebar tab is, in percent.
     *
     * The well is DARKER than the sidebar rather than lighter, and in the same
     * colour the reference sinks a track or a text field into, so the active
     * tab reads as pressed into the column rather than raised off it.
     *
     * 30 and not 100 because it has to stay that fill and not become a separate
     * shape laid on top of the sidebar. At 30 the sidebar's own gradient still
     * carries through the well, which is what stops a column of tabs reading as
     * a column of buttons, while the darker fill still separates the selected
     * row from its neighbours. Anything near opaque puts the buttons back.
     */
    int   styleTabPillOpacity    = 30;   /* percent                       */
    int   styleTabPillRadius     = 8;    /* design pixels                 */

    /**
     * How solid an UNSELECTED tab's icon is, in percent.
     *
     * The icons are off-white rather than the dim grey the unselected LABELS
     * use, because a glyph carries far less ink than a word: at the label's own
     * colour a 13px shape reads as a smudge rather than as a picture of
     * anything. 80 holds them back far enough that the selected tab still reads
     * as clearly ahead, without dimming the column into illegibility.
     *
     * Unselected only. The selected icon is the accent at full opacity whatever
     * this says, so turning it down never costs the selection its marker.
     */
    int   styleIconOpacity       = 70;   /* percent                       */
    int   stylePanelRadius       = 12;    /* design pixels                 */
    int   styleCardRadius        = 8;    /* design pixels                 */
    int   styleButtonRadius      = 8;    /* design pixels                 */

    bool  styleBlur              = true; /* blurred game frame behind the panel */
    int   menuLogo               = 0;    /* 0 the VL mark, then vintage_logos\ files A-Z */
};

/*
 * Dropdown option tables, in the reference's own wording. These strings are
 * not just labels: the .cfg writer prints them in its comments, and the reader
 * accepts them as values, so a Dropdown or MultiSelect can be hand-edited in
 * the menu's own words. Renaming one therefore breaks every hotkey that
 * targeted it, and those load back as index 0.
 *
 * Each table is an array of `const char* const`: a pointer that cannot be
 * repointed, aimed at characters that cannot be rewritten. The double const is
 * the reason a table can be handed to Control::options and still be
 * unmistakably read-only.
 */
inline const char* const TARGET_OPTIONS[]        = { "Nearest", "Lowest HP", "Highest threat", "Crosshair" };
inline const char* const SLICE_POINT_OPTIONS[] = { "Crust only", "Crust + filling", "Whole pie" };
inline const char* const CHARGE_MODE_OPTIONS[]  = { "Adaptive", "Static", "Aggressive" };
inline const char* const TRIGGER_KEY_OPTIONS[]  = { "Mouse 4", "Mouse 5", "Left Alt", "Always on" };
inline const char* const SLICE_OPTIONS[]      = { "Crust only", "Crust + core", "Whole pie" };
inline const char* const YAW_BASE_OPTIONS[]     = { "At diners", "Local view", "Freestanding" };
inline const char* const ROLL_OPTIONS[]        = { "Off", "Static", "Jitter" };
inline const char* const DESYNC_OPTIONS[]      = { "Off", "Static", "Opposite", "Jitter" };
inline const char* const LAG_MODE_OPTIONS[]     = { "Static", "Dynamic", "Break lag comp" };
inline const char* const CRATE_OPTIONS[]       = { "Off", "Full", "Corners", "3D" };
inline const char* const CHAMS_OPTIONS[]       = { "Off", "Flat", "Glow", "Metallic", "Glass" };

/*
 * The MultiSelect table, and so also the token vocabulary the .cfg reader
 * matches against. It writes the selection as `[Keybinds, Damage]` and reads
 * it back with strtok_s on ',', so no entry here may contain a comma: "Crust,
 * filling" would come back as two tokens, neither matching, and that bit would
 * drop out of the mask on every load.
 */
inline const char* const HUD_PANEL_OPTIONS[]      = { "Keybinds", "Spectators", "Damage", "Fps", "Ping" };
inline const char* const REMOVAL_OPTIONS[]    = { "None", "Smoke", "Smoke + flash", "Everything" };
inline const char* const KNIFE_OPTIONS[]      = { "Default", "Talon", "Skeleton", "Ursus", "Nomad" };
inline const char* const GLOVE_OPTIONS[]      = { "Default", "Sport", "Driver", "Specialist", "Hydra" };
inline const char* const RANK_OPTIONS[]       = { "Hidden", "Silver I", "Nova III", "Eagle", "Global Elite" };
inline const char* const WEAPON_OPTIONS[]     = { "AK-47", "M4A1-S", "AWP", "Desert Eagle", "USP-S" };
inline const char* const FINISH_OPTIONS[]    = { "Vanilla", "Fire Serpent", "Bloodsport", "Asiimov", "Neon Rider" };
inline const char* const AGENT_OPTIONS[]      = { "Default", "Cmdr. Mae", "Sir Bloody", "Two Times", "The Doctor" };
inline const char* const MUSIC_KIT_OPTIONS[]   = { "Default", "Neo-Noir", "Desert Fire", "Hades" };

/*
 * Parallel to MENU_TOGGLE_KEYS in menu.cpp: same order, same length, because
 * menuKey indexes both. Reorder one and the menu opens on a key the combo does
 * not name; make this list the longer of the two and the index guard in
 * Panel::Draw silently snaps the selection back to Insert.
 */
inline const char* const MENU_KEY_OPTIONS[]    = { "Insert", "Delete", "F1", "Home" };
inline const char* const CONSOLE_OUTPUT_OPTIONS[]  = { "Off", "Errors only", "Verbose" };
inline const char* const PRIORITY_OPTIONS[]    = { "Ignore", "Low", "Normal", "High", "Serve first" };
inline const char* const NICKNAME_OPTIONS[]    = { "Default", "Custom", "Hide", "Rename to bot" };
