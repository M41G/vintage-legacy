#pragma once
#include "vars.h"
#include "fonts.h"

/*
 * The panel shell, from the outside: one ImGui window a frame, a sidebar of
 * tabs, a grid of group cards, a footer and three modals.
 *
 * This file is the published interface; menu.cpp holds the bodies. C++ has no
 * import statement. Writing #include "menu.h" makes the preprocessor paste
 * this entire file into the including .cpp before the compiler sees a single
 * line of it, which is why a header declares as little as it can and leaves
 * the work in the .cpp.
 *
 * Owns the Panel singleton and every scrap of state the panel carries between
 * frames: the live tab, script and player selections plus the three pending fields
 * that clicks write into, the search field's state machine and its tween, the
 * search-jump highlight, which modal is up, the active config name and the
 * autosave countdown behind it, the config manager's selection, scroll and NEW
 * field, the hotkey manager's selection, and the panel's own placement.
 *
 * Owns no drawing: every control row is a call into controls/controls.h, every
 * surface a theme:: primitive from style.h, and every keycap and capture a
 * hotkeys:: call. Owns no settings: Control, ControlType, Group, Tab and
 * Category are defs.h types and the tables themselves live in defs.cpp, so
 * nothing here declares a control. Owns no persistence: config::Save and
 * config::Load handle the .cfg file.
 *
 * There is no Show() or Hide(), no per-tab class, and no public accessor for
 * the current tab or the modal state.
 */

namespace menu
{
    /**
     * A forward declaration, not a definition.
     *
     * It promises the compiler that a type named Control exists somewhere,
     * which is all that is needed to declare pointers and references to it.
     * Including defs.h here would work too, and would force every file that
     * includes menu.h to rebuild whenever defs.h is touched.
     */
    struct Control;
    struct Tab;

    /**
     * The script directory shown on the Scripts tab, reached through three
     * free functions so config.cpp can persist which scripts are loaded
     * without owning the array.
     *
     * ScriptName doubles as the key the .cfg scripts block is matched back on,
     * and ScriptLoaded hands out the only writable handle into the fixture.
     * Both return a safe empty string or null pointer on a bad index.
     */
    int         ScriptCount();
    const char* ScriptName(int index);
    bool*       ScriptLoaded(int index);

    /**
     * Replaces the two words drawn in the title bar. Call it before or after
     * Init, it takes effect on the next frame either way.
     *
     * Both pointers are BORROWED, not copied. That is a C++ habit with no Java
     * or JavaScript equivalent: this stores the address you hand it rather than
     * the characters, so the text has to stay alive for as long as the menu
     * draws. A literal like "MYMENU" lives for the whole program and is always
     * safe. A buffer on the stack, or a std::string that goes out of scope, is
     * not: the menu would keep reading memory that has been reused.
     *
     * @param name    the large left-hand word, drawn in the title face
     * @param version the small accent-coloured text beside it. Pass nullptr for
     *                either argument to leave that one as it is.
     */
    void SetBranding(const char* name, const char* version);

    /** True once the footer's unload button has been clicked; the host unloads itself on it. */
    bool UnloadRequested();
    // set by Unload: pending skin and per-map saves write on their next frame instead of after their delay
    extern bool flushing;

    /**
     * The player name shown in the watermark and the footer profile. Copied,
     * so any buffer will do; the host calls it whenever the name may change.
     */
    void SetUser(const char* name);
    void SetPing(int milliseconds); // the watermark's ping, -1 when not connected
    // who is watching us this frame; `shown` is the Spectator list option
    void SetSpectators(const char* const* names, int count, bool shown);

    /** The blurred copy of the game frame drawn behind the panel; null draws none. */
    void SetBackdrop(ImTextureID texture);
    // the HUD pills' copy: 1/4 size, a quarter of the menu's blur (about 5 px against its 20); null when none
    void SetHudBackdrop(ImTextureID texture);
    // whether anything will draw the copy this frame (blur on, and the menu open or indicator pills up): the host
    // skips the capture otherwise
    bool WantsBackdrop(bool menuOpen);
    ImTextureID HudBackdrop();

    /** A custom logo in place of the VL mark, with its pixel size; null restores the mark. */
    void SetLogo(ImTextureID texture, int width, int height);

    /**
     * The menu itself: one window, a sidebar of tabs, and a grid of group
     * cards.
     *
     * Renderer-agnostic on purpose. It draws through ImGui only, so the same
     * class serves the standalone D3D11 host in renderer.cpp and a hooked
     * game's own device without changing.
     *
     * Typical use, once per frame between NewFrame() and Render():
     *
     *     menu::Panel::Get().Draw();
     */
    class Panel
    {
    public:
        /**
         * The single instance, built the first time this is called and alive
         * until the program ends.
         *
         * Static here means the function belongs to the class rather than to
         * any one Panel, so it is called as menu::Panel::Get() with no object
         * in hand, exactly like a static method in Java. The & means a
         * reference comes back: callers work on that one instance, never on a
         * copy of it.
         */
        static Panel& Get();

        /**
         * Fonts loaded by Init. Static because the controls and the file-local
         * modal helpers need the monospace and caps faces without holding a
         * Panel of their own.
         */
        static const Fonts& GetFonts();

        /** Reports a setting changed from outside the card loop (the Players preview's ESP editor), as a row does. */
        static void Changed(const char* controlId) { OnChanged(controlId); }

        /**
         * Loads fonts, applies the palette, builds the control tables and reads
         * the saved config. Call once, after the ImGui context exists.
         *
         * That order is fixed: config::Load walks the defs tables to find where
         * each saved value goes, so loading before BuildControls drops every
         * value on the floor without reporting a parse error.
         *
         * @param dpiScale 1.0 at 96 DPI, 1.5 at 150%, and so on.
         */
        void Init(float dpiScale);

        /** Reloads fonts and re-applies the style at a new scale. Call between frames. */
        void Rescale(float dpiScale);

        /**
         * Draws one frame.
         *
         * While hidden it still watches for the toggle key and still flushes a
         * pending config save, which is a full file write: that flush is how
         * closing the menu ever reaches disk, since ToggleVisibility only
         * raises the flag and the frame that acts on it is already hidden.
         *
         * While open it also counts the autosave down, so a session that never
         * gets hidden still reaches disk a few seconds after the last change
         * rather than only when the menu is closed.
         */
        void Draw();

        /**
         * Shows or hides the menu. Hiding drops the drag and the search text
         * and marks the config dirty; the write itself happens at the top of
         * the next Draw.
         */
        void ToggleVisibility();

        /**
         * True while the menu is on screen. A game hook uses this to decide
         * whether to swallow mouse and keyboard input.
         *
         * The const after the argument list is a promise that calling this
         * changes nothing about the Panel, which is what allows it to be called
         * through a read-only handle to one. Java has no equivalent marking.
         */
        bool IsOpen() const { return isOpen; }

        /**
         * Every setting the controls edit.
         *
         * The & makes this a REFERENCE return: what comes back is the panel's
         * own Settings struct, not a copy of it, so writing through it edits
         * the live values the menu draws from. Java hands back the object
         * itself and gets the same effect; C++ has to say so, because dropping
         * the & would quietly copy all hundred and ten fields and every write would land
         * in the copy and be discarded.
         *
         *     if (menu::Panel::Get().GetSettings().pepperEnabled) { ... }
         */
        Settings& GetSettings() { return settings; }

    private:
        /**
         * Header gradient, search field, hotkey button and drag surface.
         *
         * Runs before DrawSuggestions in the same frame, because it is what
         * writes searchFieldTopLeft and searchFieldBottomRight, and the
         * suggestion list hangs off them.
         */
        void DrawTitleBar(float width);

        /**
         * The three dialogs. All three are submitted after the panel's End(),
         * recompute the panel rect from position rather than reading it back
         * from ImGui, and share the file-local BeginModal, ModalHeader and
         * EndModal chrome in menu.cpp.
         */
        void DrawConfigManager();
        void DrawHotkeyManager();
        void DrawProfile();

        /**
         * One control at two sizes: a square button while collapsed, an
         * InputText while expanded. Which one is submitted switches on
         * searchExpanded, never on the searchOpenAmount tween.
         */
        void DrawSearch(ImVec2 fieldTopLeft, ImVec2 fieldBottomRight);
        void DrawHotkeysButton(ImVec2 topLeft, ImVec2 bottomRight);

        /**
         * The suggestion popup, a top-level window of its own so the content
         * child's draw list cannot paint over it.
         */
        void DrawSuggestions();

        void DrawSidebar(float height);
        void DrawContent();
        /** A page picker dropdown drawn as tabs across the top of the page, with a dot on options using their own settings. */
        void DrawPageTabs(const Tab& tab, const Control& picker, float reservedRight = 0.0f);
        void DrawFooter(float width);

        /**
         * The two fixture panes. Both leave the ImGui cursor where the column
         * grid that follows them expects it: DrawScriptDirectory parks it below
         * its card, DrawPlayerList rewinds and emits a Dummy so the following
         * SameLine has something to sit beside.
         */
        void DrawScriptDirectory();
        void DrawPlayerList();

        /**
         * The only writer of the config file: reached from the dirty flush in
         * Draw and from the config manager's SAVE button.
         *
         * Returns false when config::Save refused the write, and leaves
         * configDirty and the countdown standing on that path so the next
         * expiry retries. Callers that go on to DESTROY the live settings have
         * to look at it: config::Load overwrites every setting, so loading
         * after a failed flush throws away the very edit the flush existed to
         * protect, with no file anywhere holding it.
         */
        bool SaveActiveConfig();

        /**
         * Placeholder callback. Every control routes here when its value
         * changes; replace the body to drive real behaviour.
         *
         * @param controlId the changed control's id from the defs tables, or a
         *                  short phrase for the buttons that have no control
         */
        static void OnChanged(const char* controlId);

        Settings settings{};
        Fonts    fonts{};

        /**
         * Which sidebar entry is showing, as a flat index into Tabs().
         *
         * Read all frame, and written by the promotion block at the top of Draw
         * and nowhere else, bar DrawContent's range clamp on tabIndex, which
         * cannot stick because the promotion overwrites it again next frame.
         */
        int  tabIndex = 0;
        int  scriptIndex = 0;
        int  playerIndex = 0;

        /**
         * Selections land here when clicked and are promoted to the three
         * fields above at the top of the next frame.
         *
         * Writing the live field mid-frame would leave rows already drawn
         * showing the old selection and rows after it showing the new one, so
         * two would light at once.
         */
        int  pendingTabIndex = 0;
        int  pendingScriptIndex = 0;
        int  pendingPlayerIndex = 0;

        bool isOpen = true;

        /**
         * Which dialog is up, one of the MODAL_ constants in menu.cpp. The
         * values are named there rather than re-enumerated here, because this
         * list has already grown once.
         */
        int  activeModal = 0;

        /**
         * How far the config list is scrolled, in device pixels from the top of
         * the first row.
         *
         * The list is drawn at absolute screen positions, so this offset is
         * subtracted by hand at each row rather than left to an ImGui child: a
         * child scrolls by moving its cursor, which rows placed with
         * SetCursorScreenPos never read, so the wheel would grow the child's
         * content and move nothing.
         */
        float configScroll = 0.0f;
        float hotkeyScroll = 0.0f;

        /**
         * The manager's NEW state: whether the name field has taken over the
         * search field, what is being typed into it, and how many more
         * frames to keep asking for keyboard focus.
         *
         * The focus counter exists because SetKeyboardFocusHere grants focus on
         * the FOLLOWING frame. Ask once, on the frame the field appears, and
         * whatever is typed before the grant lands is dropped.
         *
         * 64 is config::MAX_CONFIG_NAME, spelled as a number for the same reason
         * configName below is: menu.h does not include config.h, so that every
         * file including this one does not have to.
         */
        bool configNewOpen = false;
        char configNewName[64] = "";
        int  configNewFocusFrames = 0;

        /**
         * Why the last config action did not happen, drawn above the manager's
         * buttons, or empty when there is nothing to say.
         *
         * A refusal has to be visible somewhere: a delete that is declined and a
         * name that is already taken are both indistinguishable from a dead
         * button otherwise.
         */
        char configStatus[96] = "";

        /**
         * The config popup's search text, the config whose row is opened to
         * show its drawer, and whether that drawer's DELETE has had the first
         * of its two clicks.
         *
         * The opened row is kept by NAME and not by index: config::List is
         * newest-first, so any save reorders the rows under a fixed index and
         * the drawer, with its DELETE, would move to a config nobody opened.
         */
        char configFilter[64] = "";
        char configMenuName[64] = "";
        bool configDeleteArmed = false;

        /**
         * Raised by ToggleVisibility and by OnChanged, and cleared by the write.
         * The flush at the top of Draw is gated on the panel being hidden, so
         * this alone does not trigger a write: while the panel is open the
         * countdown below is what decides when.
         */
        bool configDirty = false;

        /**
         * One hide, one write. Raised beside configDirty in ToggleVisibility
         * and cleared by the flush at the top of Draw before the write is
         * attempted.
         *
         * The flush cannot be gated on configDirty alone, in either direction.
         * Gate it on `configDirty && !isOpen` and the condition is LEVEL
         * triggered: a refused write leaves configDirty set, so the next frame
         * sees the same condition and writes the whole file again, every frame,
         * for as long as the panel stays hidden. Clear configDirty after the
         * call to stop that and the refusal is thrown away instead, along with
         * the countdown that was going to retry it, so a file locked for one
         * moment by an antivirus or a sync client silently costs the session.
         * This flag is EDGE triggered and owned by the hide, so the flush fires
         * once and leaves the retry machinery alone.
         */
        bool hideFlushPending = false;
        char configName[64] = "default";

        /**
         * Seconds left before the config is written by itself, or zero when no
         * write is pending.
         *
         * OnChanged RE-ARMS this by assignment rather than adding to it, which
         * is what makes a slider drag one write and not sixty a second: the
         * countdown restarts on every frame of the drag and expires once, after
         * it settles.
         */
        float autosaveSeconds = 0.0f;

        /**
         * The search box in the title bar.
         *
         * wantSearchFocus is the standing request for keyboard focus and
         * searchHasFocus is whether ImGui has granted it; the request is only
         * dropped once the grant reports true, because SetKeyboardFocusHere
         * lands a frame late and anything typed in between would be dropped.
         */
        char        searchText[64] = "";
        bool        wantSearchFocus = false;
        bool        searchHasFocus = false;

        /**
         * Whether the field is logically open.
         *
         * Kept separate from the animation below on purpose: the widget
         * submitted has to switch the instant it is asked for, not part-way
         * through a tween, or the frame that takes keyboard focus is one where
         * the field has no width yet.
         */
        bool        searchExpanded = false;

        /**
         * The selected hotkey, held as a pointer to its CONTROL rather than an
         * index. hotkeys::Remove swaps the tail into the hole, so an index
         * silently repoints at a different hotkey and no clamp can catch it.
         *
         * Nothing here is garbage collected, so this is an address and not an
         * object: it stays valid only because it points into the static defs
         * tables, which outlive the panel. A pointer to something shorter-lived
         * would be left dangling the moment that thing went out of scope.
         */
        const Control* selectedHotkeyControl = nullptr;

        /**
         * Frames the search field stays open regardless of focus, covering the
         * gap between asking ImGui for keyboard focus and it arriving a frame
         * later.
         *
         * Must never be set below 2: the collapse test needs a focused or
         * non-empty field, and on the frame after the open there is neither, so
         * a shorter grace folds the field before focus lands and Ctrl+F looks
         * like it does nothing at all.
         */
        int         searchGraceFrames = 0;

        /** 0 collapsed to a button, 1 fully expanded. Presentation only. */
        float       searchOpenAmount = 0.0f;

        /**
         * This frame's field rectangle, written by DrawTitleBar and read by
         * DrawSuggestions after the panel's End(). Cached rather than
         * recomputed, so the popup cannot hang off a rect from another frame
         * and slide about during the open animation.
         */
        ImVec2      searchFieldTopLeft{};
        ImVec2      searchFieldBottomRight{};

        /**
         * The control a suggestion jumped to. Its row is outlined for
         * highlightSecondsLeft, fading out, so the eye can find it among its
         * neighbours without the outline becoming furniture.
         */
        const Control* highlightedControl = nullptr;
        float       highlightSecondsLeft = 0.0f;
        /** Frames left in which the page scrolls to the highlighted row (a few: a new page's heights settle late). */
        int         scrollToHighlightFrames = 0;

        /**
         * Panel placement, resolved once per frame before anything is drawn so
         * every element agrees on where the panel is.
         *
         * position is also what the modals floor to rebuild the panel rect,
         * rather than reading GetWindowPos back. dragging is only recorded by
         * DrawTitleBar and consumed at the top of the next frame: applying the
         * delta mid-frame would leave half the panel at the old origin.
         */
        ImVec2 position{};
        ImVec2 viewportSize{};
        bool   dragging = false;
    };
}
