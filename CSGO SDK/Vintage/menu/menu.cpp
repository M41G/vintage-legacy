#include "menu.h"
#include "style.h"
#include "config.h"
#include "defs.h"
#include "controls/controls.h"
#include <initializer_list>
#include <cctype>
#include "hotkeys.h"
#include "hud.h"
#include "indicators.h"
#include "imgui_internal.h"
#include "../default_config.hpp"

#include <windows.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <mutex>
#include <atomic>

/*
 * The panel shell, and the largest file in the tree.
 *
 * Owns the frame step order in Panel::Draw and every rule that hangs off it:
 * the config flush that has to sit above the hidden early return, the promotion
 * of the pending selections, hotkeys::Apply, the once-per-frame accent and
 * placement, and the overlay windows submitted after the panel's End(). Also
 * owns the demo fixtures, the flat tab constants, the search matcher, the
 * hand-drawn magnifier and keyboard glyphs, DropShadow, and the shared modal
 * chrome BeginModal, ModalHeader, EndModal and DetailRow.
 *
 * Owns no widget: every control row in DrawContent is one call into
 * controls/controls.h, every keycap and capture is hotkeys::, every gradient
 * and carve is theme::. The control tables are defs.cpp, so nothing here
 * declares a setting, and OnChanged is a printf stub rather than a dispatch
 * table.
 */

namespace menu
{
    /*
     * Pulls every name from menu::theme into scope unqualified, which is why
     * Scaled, Hex, accent and the colour constants below appear bare rather
     * than as theme::Scaled and so on. It is the nearest thing C++ has to a
     * static import in Java, and it applies to the rest of this namespace
     * block only.
     */
    using namespace menu::theme;

    /*
     * The small word beside the title. A borrowed pointer, not a copy, so
     * whatever is passed to SetBranding has to outlive the menu: a string
     * literal always does, a std::string that goes out of scope does not.
     * Defaulted so a caller that never sets it still gets a titled panel.
     *
     * The NAME no longer lives here. It is Settings::menuName, a buffer rather
     * than a pointer, because the Style tab now edits it and the .cfg file
     * persists it: a control has to point at storage the user can type into,
     * and a `const char*` to a literal is not that. SetBranding copies into
     * that buffer instead, which is the one behaviour change in this API.
     */
    const char* brandVersion = "build 0.1.0";
    char        brandUser[64] = "user";
    std::atomic<int> brandPing{ -1 }; // set from the game's paint, read where the HUD draws

    void SetPing(int milliseconds) { brandPing = milliseconds; }

    // the anti-aim arrows: set from the game's paint, read where the HUD draws
    std::atomic<float> arrowReal{ 0.0f }, arrowFake{ 0.0f };
    std::atomic<bool>  arrowsShown{ false };

    void SetArrows(float realFromView, float fakeFromView, bool shown)
    {
        arrowReal = realFromView;
        arrowFake = fakeFromView;
        arrowsShown = shown;
    }
    ImTextureID backdrop = nullptr;
    ImTextureID logo = nullptr;
    ImVec2      logoSize;

    void SetBackdrop(ImTextureID texture) { backdrop = texture; }
    void SetLogo(ImTextureID texture, int width, int height)
    {
        logo = texture;
        logoSize = ImVec2(static_cast<float>(width), static_cast<float>(height));
    }
    bool        unloadRequested = false;
    bool        flushing = false;
    int         unloadFrames = 0; // Unload waits this many frames so the skin and per-map saves see `flushing`

    bool UnloadRequested()
    {
        return unloadRequested;
    }

    std::vector<std::string> spectators;
    bool                     spectatorsShown = false;

    // set from the game's paint, read on the frame the menu draws, which can be another thread
    std::mutex                handoff;
    std::vector<IndicatorRow> indicators;

    void SetIndicators(const IndicatorRow* rows, int count)
    {
        std::lock_guard<std::mutex> lock(handoff);
        indicators.assign(rows, rows + count);
    }

    NetInfoValues netInfo;

    void SetNetInfo(const NetInfoValues& values)
    {
        std::lock_guard<std::mutex> lock(handoff);
        netInfo = values;
    }

    std::vector<NadeTag> nadeTags;
    ImVec2               nadeTagScreen;

    void SetNadeTags(const NadeTag* tags, int count, float screenWidth, float screenHeight)
    {
        std::lock_guard<std::mutex> lock(handoff);
        nadeTags.assign(tags, tags + count);
        nadeTagScreen = ImVec2(screenWidth, screenHeight);
    }

    void SetSpectators(const char* const* names, int count, bool shown)
    {
        std::lock_guard<std::mutex> lock(handoff);
        spectatorsShown = shown;
        spectators.assign(names, names + count);
    }

    void SetUser(const char* name)
    {
        std::lock_guard<std::mutex> lock(handoff); // written from the game's thread, read where the menu draws
        if (name && *name)
            std::snprintf(brandUser, sizeof(brandUser), "%s", name);
    }

    void SetBranding(const char* name, const char* version)
    {
        /*
         * Copied, not borrowed, unlike `version` beside it. Ordering matters
         * for exactly one caller: Panel::Init loads the active config, and a
         * config carrying a menuName overwrites whatever was set before it. Set
         * the branding AFTER Init and it wins; set it before and the saved name
         * does. The old pointer-swap had no such interaction because nothing
         * else could write it.
         */
        if (name)
        {
            Settings& settings = Panel::Get().GetSettings();
            std::snprintf(settings.menuName, sizeof(settings.menuName), "%s", name);
        }
        if (version) brandVersion = version;
    }

    /*
     * An anonymous namespace. Everything declared inside it is private to this
     * one .cpp file and invisible to the rest of the program, the way a
     * top-level value in a JavaScript module is private until it is exported.
     * Two files can both define a helper called Ease this way without either
     * knowing about the other.
     */
    namespace
    {
        /*
         * Fixtures standing in for real data, so the panes that show them stay
         * honest about their layout without inventing content per frame.
         *
         * demoScripts is the exception to that: its `loaded` flags are live
         * state. The LOAD/UNLOAD button flips them and config.cpp reads and
         * writes them through ScriptLoaded, keyed by filename, so the array
         * cannot become constexpr like its neighbours without breaking both.
         * Adding a row also grows the directory card in DrawScriptDirectory,
         * which pushes the group column below it down, and widens the set of
         * names the .cfg scripts block matches against.
         */
        struct ScriptFile { const char* name; const char* meta; bool loaded; };
        ScriptFile demoScripts[] = {
            { "peek_assist.lua",   "6.2 kb - 12 aug",  true  },
            { "legit_helper.lua",  "11.8 kb - 09 aug", true  },
            { "skin_animator.lua", "3.4 kb - 02 aug",  false },
            { "trashtalk.lua",     "1.9 kb - 28 jul",  false },
            { "indicators_v2.lua", "8.1 kb - 26 jul",  false },
            { "auto_buy.lua",      "2.7 kb - 19 jul",  true  },
            { "hit_logger.lua",    "4.5 kb - 11 jul",  false },
        };

        struct Player { const char* name; const char* team; int ping; };
        constexpr Player DEMO_PLAYERS[] = {
            { "sk8rboi",    "CT", 24 }, { "lowkey.",   "CT", 41 },
            { "GABEN",      "CT", 18 }, { "m1ru",      "T",  63 },
            { "not_a_bot",  "T",  37 }, { "quietstorm","T",  29 },
            { "ohnepixel",  "T",  55 }, { "admin",     "CT", 12 },
        };

        struct Stat { const char* label; const char* value; };
        constexpr Stat DEMO_STATS[] = {
            { "SESSIONS", "412" }, { "HOURS", "689" },
            { "CONFIGS", "5" },    { "INVITES", "2" },
        };

        /**
         * The two tabs that get a fixture pane instead of a plain group grid
         * are recognised by their icon, not by position: TabIcon::Braces is
         * the script directory and TabIcon::List the player list. A host is
         * then free to declare as many tabs as it likes, in any order, and
         * only the tab that asks for a pane by its icon gets one.
         */
        bool IsScriptsTab(const Tab& tab)    { return tab.icon == TabIcon::Braces; }
        bool IsPlayerListTab(const Tab& tab) { return tab.icon == TabIcon::List; }

        /**
         * The values activeModal takes. Named here rather than spelled as
         * numbers at the twelve sites that read it.
         */
        constexpr int MODAL_NONE    = 0;
        constexpr int MODAL_CONFIGS = 1;
        constexpr int MODAL_PROFILE = 2;
        constexpr int MODAL_HOTKEYS   = 3;

        /** Holds the name of the config that was last loaded, in the game folder beside the other vintage_ files. */
        constexpr char ACTIVE_CONFIG_FILE[] = "vintage_active.txt";

        /** How long a search result stays outlined after you jump to it. */
        constexpr float HIGHLIGHT_SECONDS = 2.0f;

        /**
         * How long the panel waits after the last change before it writes the
         * config by itself.
         *
         * Long enough that a drag, a click-through of a dropdown or a run down
         * a row of toggles settles into one write, short enough that a crash
         * costs a few seconds of fiddling rather than the whole session. It is
         * a re-armed countdown and never a sum: see Panel::OnChanged.
         */
        constexpr float AUTOSAVE_DELAY_SECONDS = 3.0f;

        /**
         * Most suggestions shown at once. Beyond this the list stops being a
         * shortlist and starts being a second menu.
         */
        constexpr int MAX_SEARCH_RESULTS = 8;

        /**
         * The resting end of every hover fill in this file: HOVER_BG with its
         * alpha taken out, so a row at rest paints nothing at all.
         *
         * Deliberately the same RGB as HOVER_BG rather than a plain transparent
         * black, for the reason RULE_FADE in style.h gives: Mix interpolates
         * straight, not premultiplied, channels, so fading up from a
         * transparent black drags the middle of the ramp toward black and a row
         * reads as a dirty smear before it reads as lit.
         */
        inline ImU32 HoverBgFade() { return HOVER_BG & 0x00FFFFFFu; }

        /**
         * The sidebar tab icon: its box in design pixels, and the gap between
         * it and the name.
         *
         * Square, and drawn inside that box on a 0 to 1 grid, so every glyph
         * lines up with every other one however different their shapes are.
         */
        constexpr float TAB_ICON_SIZE = 18.0f;

        // the configs button's gear: one closed toothed outline and a hub, stroked like the sidebar's tab icons
        void DrawCogGlyph(ImDrawList* drawList, ImVec2 centre, float size, ImU32 color)
        {
            const float stroke    = size * 0.09f;
            const float thickness = stroke < 1.0f ? 1.0f : stroke;
            const float outer = size * 0.47f, inner = size * 0.34f;
            constexpr int TEETH = 8;
            constexpr float STEP = 6.2831853f / TEETH, HALF_TOOTH = STEP * 0.22f, HALF_ROOT = STEP * 0.30f;
            for (int tooth = 0; tooth < TEETH; ++tooth)
            {
                const float mid = STEP * tooth;
                const float angles[] = { mid - HALF_ROOT, mid - HALF_TOOTH, mid + HALF_TOOTH, mid + HALF_ROOT };
                const float radii[]  = { inner, outer, outer, inner };
                for (int corner = 0; corner < 4; ++corner)
                    drawList->PathLineTo(ImVec2(centre.x + std::cos(angles[corner]) * radii[corner],
                                                centre.y + std::sin(angles[corner]) * radii[corner]));
            }
            drawList->PathStroke(color, ImDrawFlags_Closed, thickness);
            drawList->AddCircle(centre, size * 0.15f, color, 0, thickness);
        }

        /**
         * The exit glyph: a bracket open on the right with an arrow leaving
         * through it.
         *
         * A power symbol was the first attempt and said the wrong thing. This
         * button unloads the menu from its host, it does not switch anything
         * off, and the difference matters when the host is a game somebody is
         * still playing.
         */
        void DrawExitGlyph(ImDrawList* drawList, ImVec2 centre, float size, ImU32 color)
        {
            const float stroke    = size * 0.11f;
            const float thickness = stroke < 1.0f ? 1.0f : stroke;

            /* Three sides of a box, the fourth left open for the arrow. */
            const float left  = centre.x - size * 0.46f;
            const float mid   = centre.x - size * 0.02f;
            const float top   = centre.y - size * 0.40f;
            const float base  = centre.y + size * 0.40f;
            drawList->AddLine(ImVec2(mid, top), ImVec2(left, top), color, thickness);
            drawList->AddLine(ImVec2(left, top), ImVec2(left, base), color, thickness);
            drawList->AddLine(ImVec2(left, base), ImVec2(mid, base), color, thickness);

            /* The arrow, leaving to the right. */
            const float tip = centre.x + size * 0.46f;
            drawList->AddLine(ImVec2(centre.x - size * 0.06f, centre.y), ImVec2(tip, centre.y),
                              color, thickness);
            drawList->AddLine(ImVec2(tip - size * 0.20f, centre.y - size * 0.18f),
                              ImVec2(tip, centre.y), color, thickness);
            drawList->AddLine(ImVec2(tip - size * 0.20f, centre.y + size * 0.18f),
                              ImVec2(tip, centre.y), color, thickness);
        }

        /**
         * Draws one tab glyph inside a square box, from lines and circles.
         *
         * No icon font and no image: at 13 design pixels a font would need
         * hinting to survive, and an image would need a second copy for every
         * DPI the menu can run at. Everything below is described on a 0 to 1
         * grid and multiplied up, so the same code is correct at 100% and at
         * 200% scaling.
         *
         * @param drawList  the list to paint into
         * @param icon      which glyph, from the table in defs.h
         * @param topLeft   the box origin, in screen pixels
         * @param size      the box width and height, already scaled
         * @param color     fully resolved, alpha included
         */
        void DrawTabIcon(ImDrawList* drawList, TabIcon icon, ImVec2 topLeft, float size,
                         ImU32 color)
        {
            /* Everything below is written as a fraction of the box. */
            const auto point = [&](float fx, float fy) {
                return ImVec2(topLeft.x + size * fx, topLeft.y + size * fy);
            };
                        const float stroke = size * 0.09f;
            const float thickness = stroke < 1.0f ? 1.0f : stroke;
            const ImVec2 centre = point(0.5f, 0.5f);

            switch (icon)
            {
            case TabIcon::Crosshair:
                drawList->AddCircle(centre, size * 0.32f, color, 0, thickness);
                drawList->AddLine(point(0.5f, 0.02f), point(0.5f, 0.20f), color, thickness);
                drawList->AddLine(point(0.5f, 0.80f), point(0.5f, 0.98f), color, thickness);
                drawList->AddLine(point(0.02f, 0.5f), point(0.20f, 0.5f), color, thickness);
                drawList->AddLine(point(0.80f, 0.5f), point(0.98f, 0.5f), color, thickness);
                break;

            case TabIcon::Scope:
                drawList->AddCircle(centre, size * 0.40f, color, 0, thickness);
                drawList->AddCircleFilled(centre, size * 0.11f, color);
                break;

            case TabIcon::Compass:
                drawList->AddCircle(centre, size * 0.42f, color, 0, thickness);
                drawList->AddLine(point(0.30f, 0.70f), point(0.70f, 0.30f), color, thickness);
                drawList->AddTriangleFilled(point(0.72f, 0.28f), point(0.55f, 0.30f),
                                            point(0.70f, 0.45f), color);
                break;

            case TabIcon::Globe:
                drawList->AddCircle(centre, size * 0.42f, color, 0, thickness);
                drawList->AddLine(point(0.10f, 0.5f), point(0.90f, 0.5f), color, thickness);
                /*
                 * The meridian, as two beziers bulging opposite ways. There is
                 * no ellipse in ImDrawList, and a second circle here would read
                 * as another globe rather than as a line wrapping round this
                 * one.
                 */
                drawList->PathLineTo(point(0.5f, 0.08f));
                drawList->PathBezierCubicCurveTo(point(0.26f, 0.28f), point(0.26f, 0.72f),
                                                 point(0.5f, 0.92f), 12);
                drawList->PathStroke(color, 0, thickness);
                drawList->PathLineTo(point(0.5f, 0.08f));
                drawList->PathBezierCubicCurveTo(point(0.74f, 0.28f), point(0.74f, 0.72f),
                                                 point(0.5f, 0.92f), 12);
                drawList->PathStroke(color, 0, thickness);
                break;

            case TabIcon::Person:
                drawList->AddCircle(point(0.5f, 0.26f), size * 0.20f, color, 0, thickness);
                /* Shoulders: a curve rather than a box, so it reads as a body. */
                drawList->PathLineTo(point(0.12f, 0.94f));
                drawList->PathBezierCubicCurveTo(point(0.16f, 0.58f), point(0.84f, 0.58f),
                                                 point(0.88f, 0.94f), 14);
                drawList->PathStroke(color, 0, thickness);
                break;

            case TabIcon::Crate:
                drawList->AddRect(point(0.08f, 0.16f), point(0.92f, 0.90f), color, size * 0.10f,
                                  0, thickness);
                drawList->AddLine(point(0.08f, 0.40f), point(0.92f, 0.40f), color, thickness);
                drawList->AddLine(point(0.42f, 0.40f), point(0.42f, 0.90f), color, thickness);
                break;

            case TabIcon::Terminal:
                // a prompt: a chevron and a cursor bar
                drawList->AddLine(point(0.12f, 0.28f), point(0.42f, 0.52f), color, thickness);
                drawList->AddLine(point(0.42f, 0.52f), point(0.12f, 0.76f), color, thickness);
                drawList->AddLine(point(0.52f, 0.78f), point(0.90f, 0.78f), color, thickness);
                break;

            case TabIcon::Grenade:
                // a round body, its fuse cap, the lever down its side and the pin's ring
                drawList->AddCircle(point(0.44f, 0.62f), size * 0.30f, color, 0, thickness);
                drawList->AddRect(point(0.34f, 0.20f), point(0.54f, 0.32f), color, 0.0f, 0, thickness);
                drawList->AddLine(point(0.54f, 0.22f), point(0.84f, 0.50f), color, thickness);
                drawList->AddCircle(point(0.76f, 0.14f), size * 0.10f, color, 0, thickness);
                break;

            case TabIcon::Roster:
                // a person, smaller than Person's, with the list's lines at their side
                drawList->AddCircle(point(0.32f, 0.30f), size * 0.16f, color, 0, thickness);
                drawList->PathLineTo(point(0.02f, 0.88f));
                drawList->PathBezierCubicCurveTo(point(0.06f, 0.56f), point(0.58f, 0.56f),
                                                 point(0.62f, 0.88f), 14);
                drawList->PathStroke(color, 0, thickness);
                drawList->AddLine(point(0.64f, 0.18f), point(0.98f, 0.18f), color, thickness);
                drawList->AddLine(point(0.64f, 0.42f), point(0.98f, 0.42f), color, thickness);
                drawList->AddLine(point(0.76f, 0.66f), point(0.98f, 0.66f), color, thickness);
                break;

            case TabIcon::Sliders:
                drawList->AddLine(point(0.06f, 0.32f), point(0.94f, 0.32f), color, thickness);
                drawList->AddCircleFilled(point(0.68f, 0.32f), size * 0.15f, color);
                drawList->AddLine(point(0.06f, 0.70f), point(0.94f, 0.70f), color, thickness);
                drawList->AddCircleFilled(point(0.34f, 0.70f), size * 0.15f, color);
                break;

            case TabIcon::Braces:
                /*
                 * Evenly spaced, because at 13 pixels a slash sitting too close
                 * to the left chevron merges with it into one unreadable blob.
                 */
                drawList->AddLine(point(0.30f, 0.26f), point(0.13f, 0.50f), color, thickness);
                drawList->AddLine(point(0.13f, 0.50f), point(0.30f, 0.74f), color, thickness);
                drawList->AddLine(point(0.59f, 0.14f), point(0.41f, 0.86f), color, thickness);
                drawList->AddLine(point(0.70f, 0.26f), point(0.87f, 0.50f), color, thickness);
                drawList->AddLine(point(0.87f, 0.50f), point(0.70f, 0.74f), color, thickness);
                break;

            case TabIcon::Droplet:
                /*
                 * One closed outline and nothing inside it, which is what
                 * keeps it legible at 13 pixels: a brush would need a handle,
                 * a ferrule and a head within four pixels of each other, and
                 * they merge into the same blob the Scripts glyph had to be
                 * respaced to avoid. The two curves start and end on the same
                 * two points, the apex and the base, so the seams land where
                 * the shape is already pointed.
                 */
                drawList->PathLineTo(point(0.5f, 0.06f));
                drawList->PathBezierCubicCurveTo(point(0.90f, 0.46f), point(0.86f, 0.92f),
                                                 point(0.5f, 0.94f), 14);
                drawList->PathStroke(color, 0, thickness);
                drawList->PathLineTo(point(0.5f, 0.06f));
                drawList->PathBezierCubicCurveTo(point(0.10f, 0.46f), point(0.14f, 0.92f),
                                                 point(0.5f, 0.94f), 14);
                drawList->PathStroke(color, 0, thickness);
                break;

            case TabIcon::List:
                for (int row = 0; row < 3; ++row)
                {
                    const float rowY = 0.22f + 0.28f * static_cast<float>(row);
                    drawList->AddCircleFilled(point(0.12f, rowY), size * 0.09f, color);
                    drawList->AddLine(point(0.34f, rowY), point(0.94f, rowY), color, thickness);
                }
                break;

            case TabIcon::Rifle:
            {
                /* A font glyph, not a drawing: wider than it is tall, so centred on the box. */
                ImFont*      font  = Panel::GetFonts().weaponIcons;
                // fit the glyph's width to the box, as wide as the other icons are tall
                const float  pixels = size * 1.45f * font->FontSize / font->CalcTextSizeA(font->FontSize, FLT_MAX, 0.0f, "W").x;
                const ImVec2 glyph = font->CalcTextSizeA(pixels, FLT_MAX, 0.0f, "W");
                drawList->AddText(font, pixels,
                                  ImVec2(std::floor(centre.x - glyph.x * 0.5f), std::floor(centre.y - glyph.y * 0.5f)),
                                  color, "W");
                break;
            }
            }
        }

        /**
         * One search hit: the control, the tab it lives on, and the trail of
         * names shown beneath it so an unfamiliar result is still placeable.
         *
         * Every member is a borrowed pointer into the static defs tables. The
         * struct copies cheaply because of that, and it stores no text of its
         * own.
         */
        struct Match
        {
            const Control* control;
            int         tabIndex;
            const char* categoryName;
            const char* tabName;
            const char* groupTitle;
            const Group* group;
            int         score;
        };

        /**
         * Lower-cases `text` into `out` and folds "colour" to "color", so the
         * matcher treats the two spellings as one word whichever the labels
         * and the user happen to use. ASCII only, which is all the labels are.
         */
        void NormaliseForSearch(const char* text, char* out, size_t size)
        {
            size_t length = 0;
            for (; text && *text && length + 1 < size; ++text)
            {
                const char lower = static_cast<char>(std::tolower(static_cast<unsigned char>(*text)));
                out[length++] = (lower == '-' || lower == '_') ? ' ' : lower;
            }
            out[length] = '\0';

            for (char* found = std::strstr(out, "colour"); found; found = std::strstr(found, "colour"))
                std::memmove(found + 4, found + 5, std::strlen(found + 5) + 1);
        }

        bool IsWordStart(const char* text, const char* at)
        {
            return at == text || !std::isalnum(static_cast<unsigned char>(at[-1]));
        }

        /**
         * How well one control answers the query; 0 means not at all.
         *
         * Every word of the query has to appear in the control's label, its
         * group title or its tab name, in any order. The score then rewards
         * where each word landed in the LABEL: at its start, at the start of a
         * word, anywhere, and only a single point for a word found solely in
         * the group or tab. With a few hundred controls that ordering is what
         * keeps the shortlist to controls that are about the query, instead of
         * every row of a card whose title happened to match.
         */
        /* The same text with its spaces taken out, so "hitchance" finds "Hit chance". */
        void Compact(const char* text, char* out, size_t size)
        {
            size_t length = 0;
            for (; *text && length + 1 < size; ++text)
                if (*text != ' ')
                    out[length++] = *text;
            out[length] = '\0';
        }

        /* Short names HvH players type for settings whose labels spell them out. */
        const char* ExpandAlias(const char* word)
        {
            static const char* const ALIASES[][2] = {
                // "tick shift" (its old name) still finds double tap
                { "dt", "double tap" }, { "doubletap", "double tap" }, { "tick", "double" }, { "shift", "tap" },
                { "hs", "hide shots" }, { "aa", "anti aim" },
                { "bhop", "auto jump" }, { "dmg", "damage" }, { "hc", "hit chance" }, { "fl", "fake lag" },
                { "slowwalk", "fake walk" },
            };
            for (const auto& alias : ALIASES)
                if (std::strcmp(word, alias[0]) == 0)
                    return alias[1];
            return word;
        }

        // Can a click on a search result show `control`, whose card is hidden now? Yes when the card's selector switches
        // between cards (the click sets it), or when it is a colour picker's row (the click lands on its swatch)
        bool CanBeOpened(const Tab& tab, const Group& card, const Control& control)
        {
            for (int g = 0; g < tab.groupCount; ++g)
            {
                if (tab.groups[g].selector == card.selector && tab.groups[g].selectorValue != card.selectorValue)
                    return true;
                for (int c = 0; c < tab.groups[g].controlCount; ++c)
                {
                    const Control& owner = tab.groups[g].controls[c];
                    if (owner.extras && &control >= owner.extras && &control < owner.extras + owner.extrasCount)
                        return true;
                }
            }
            return false;
        }

        int SearchScore(const char* query, const Control& control, const char* groupTitle,
                        const char* tabName)
        {
            char normalisedQuery[64], expandedQuery[160] = "";
            NormaliseForSearch(query, normalisedQuery, sizeof(normalisedQuery));
            char* context = nullptr;
            for (char* word = strtok_s(normalisedQuery, " ", &context); word;
                 word = strtok_s(nullptr, " ", &context))
            {
                // past the buffer strcat_s ends the process (15+ "dt"s did): search on the words that fit
                const char* expanded = ExpandAlias(word);
                if (std::strlen(expandedQuery) + std::strlen(expanded) + 2 > sizeof(expandedQuery))
                    break;
                strcat_s(expandedQuery, expanded);
                strcat_s(expandedQuery, " ");
            }

            char normalisedLabel[96], compactLabel[96], normalisedGroup[64], normalisedTab[64];
            NormaliseForSearch(control.label, normalisedLabel, sizeof(normalisedLabel));
            Compact(normalisedLabel, compactLabel, sizeof(compactLabel));
            NormaliseForSearch(groupTitle, normalisedGroup, sizeof(normalisedGroup));
            NormaliseForSearch(tabName, normalisedTab, sizeof(normalisedTab));

            const auto inOptions = [&](const char* word) {
                char option[96];
                for (int index = 0; control.options && index < control.optionCount; ++index)
                {
                    NormaliseForSearch(control.options[index], option, sizeof(option));
                    if (std::strstr(option, word))
                        return true;
                }
                return false;
            };

            int score = 0;
            int words = 0;
            context = nullptr;
            for (char* word = strtok_s(expandedQuery, " ", &context); word;
                 word = strtok_s(nullptr, " ", &context), ++words)
            {
                const char* hit = std::strstr(normalisedLabel, word);
                if (hit == normalisedLabel)
                    score += 4;
                else if (hit && IsWordStart(normalisedLabel, hit))
                    score += 3;
                else if (hit || std::strstr(compactLabel, word))
                    score += 2;
                else if (std::strstr(normalisedGroup, word) || std::strstr(normalisedTab, word) || inOptions(word))
                    score += 1;
                else
                    return 0;
            }
            return words > 0 ? score : 0;
        }

        /**
         * Magnifier centred on its own bounding box rather than on the lens.
         *
         * The handle runs down and right from the circle, so a glyph centred on
         * the circle reads as sitting low and right inside its box. The box
         * spans [center - radius, center + 1.6 * radius], so its middle is
         * center + 0.3 * radius; offsetting the circle by that much puts the
         * whole mark in the middle.
         */
        void Magnifier(ImDrawList* drawList, ImVec2 center, float radius, ImU32 color,
                       float thickness)
        {
            const ImVec2 lensCenter(center.x - radius * 0.3f, center.y - radius * 0.3f);
            drawList->AddCircle(lensCenter, radius, color, 16, thickness);
            drawList->AddLine(
                ImVec2(lensCenter.x + radius * 0.7f, lensCenter.y + radius * 0.7f),
                ImVec2(lensCenter.x + radius * 1.6f, lensCenter.y + radius * 1.6f),
                color, thickness);
        }

        /** Smoothstep. Linear motion reads as mechanical; this eases both ends. */
        float Ease(float fraction)
        {
            fraction = fraction < 0.0f ? 0.0f : (fraction > 1.0f ? 1.0f : fraction);
            return fraction * fraction * (3.0f - 2.0f * fraction);
        }

        /**
         * The reference stacks two shadows:
         *
         *   0 26px 60px -18px #000        a large, soft, downward cast
         *   0 0 0 4px rgba(0,0,0,.55)     a tight opaque halo
         *
         * Only the soft cast is drawn here. On the reference's own dark backdrop
         * the halo vanishes into the shadow, but over the light grey host it
         * reads as a hard border rather than a shadow, so the cast carries the
         * depth alone and the 1px outline reads against it.
         *
         * A real gaussian would need a blur pass. Stacked translucent rects
         * approximate one, provided two things hold:
         *
         *   - enough layers that each step is around a pixel, otherwise the
         *     steps read as concentric bands rather than a blur;
         *   - each layer's corner radius grows with its inset, so the arcs stay
         *     concentric. With a fixed radius the outer layers are relatively
         *     squarer than the inner ones and the banding shows up at the
         *     corners long before it shows along the straight edges.
         *
         * Drawn on the BACKGROUND list, not the panel's own. A window's draw
         * list is clipped to that window's rectangle, so a shadow drawn there is
         * discarded in its entirety: every pixel of it lies outside.
         */
        void DropShadow(ImVec2 topLeft, ImVec2 bottomRight)
        {
            ImDrawList* drawList = ImGui::GetBackgroundDrawList();

            /*
             * The count is fixed while the size is not, so the "each step is
             * around a pixel" condition above only holds near the shipped 48.
             * Wound well past that, each layer is several pixels thick and the
             * concentric banding this is written to avoid comes back.
             */
            constexpr int SHADOW_LAYERS = 72;
            const float   spread  = Scaled(shadowSpread);
            const float   radius  = Scaled(panelRadius);

            /*
             * All the ink in the stack, as one number: the alpha units every
             * layer contributes added together, at full strength over an opaque
             * colour. Tuned by eye, and the only figure here worth tuning.
             *
             * The peak below is derived from it rather than written down, which
             * is what makes the accumulated darkness hold as the layer count
             * changes: more layers, thinner each. The sum of (1-t)^2 over N
             * layers is about N/3, so a peak of 3 * total / N leaves the total
             * where it was. Write the peak as a literal instead and doubling
             * SHADOW_LAYERS to smooth a wide shadow doubles the darkness of the
             * pool with it.
             */
            constexpr float SHADOW_TOTAL_ALPHA = 172.8f;
            constexpr float SHADOW_PEAK_ALPHA  =
                3.0f * SHADOW_TOTAL_ALPHA / SHADOW_LAYERS;

            /*
             * The colour's own alpha multiplies the strength instead of being
             * carried onto each layer. The stack builds its falloff out of the
             * peak, so an alpha applied per layer would be composited in twice
             * and the pool would go darker as the picker was made more
             * transparent. Folded into the peak, dragging the picker's alpha
             * slider fades the shadow out, which is the only thing a user
             * expects it to do.
             */
            const float colorAlpha =
                static_cast<float>((shadowColor >> 24) & 0xFFu) / 255.0f;
            const float peakAlpha = SHADOW_PEAK_ALPHA * shadowStrength * colorAlpha;

            /*
             * A size of zero means no shadow at all. Left to the loop, every
             * layer would collapse onto the panel rect and stack into one hard
             * dark rectangle hugging the edge, which reads as a black border
             * rather than as an absent shadow. The rim below is not part of the
             * cast, so it is deliberately outside this guard.
             *
             * No vertical offset. The reference's shadow is "0 26px 60px", cast
             * downward as if lit from above, but that is what makes the bottom
             * read heavier than the top. Centred instead, so the panel sits in
             * an even pool rather than appearing to hang.
             */
            if (spread > 0.0f)
            {
                /*
                 * Error diffusion down the stack. Alpha is a byte and the alpha
                 * a layer wants is usually a fraction of one, so what a layer
                 * cannot spend is carried into the next one rather than thrown
                 * away: add the exact value to the accumulator, spend the whole
                 * part, keep the remainder.
                 *
                 * Rounding each layer on its own is what this replaces, and it
                 * kills the Shadow strength slider at the low end. The peak is
                 * about 7 at full strength, so at 7% and under no layer's exact
                 * alpha ever reaches 0.5, every one of them rounds to zero, and
                 * the shadow is not faint but gone: seven dead steps at the
                 * bottom of the slider and coarse jumps above them. Carried, the
                 * same ink lands on a sparse subset of layers instead of on
                 * none, so a low strength casts a thin but real shadow.
                 */
                float carry = 0.0f;

                for (int layer = SHADOW_LAYERS; layer >= 1; --layer)
                {
                    const float fraction = static_cast<float>(layer) / SHADOW_LAYERS;
                    const float outset   = spread * fraction;
                    const float fade     = (1.0f - fraction) * (1.0f - fraction);

                    carry += peakAlpha * fade;

                    const auto alpha = static_cast<unsigned>(carry);
                    carry -= static_cast<float>(alpha);

                    /*
                     * Skipped only AFTER the carry has taken its share: this
                     * layer's ink is not lost, it is owed to a later one.
                     */
                    if (alpha == 0)
                        continue;

                    drawList->AddRectFilled(
                        ImVec2(topLeft.x - outset, topLeft.y - outset),
                        ImVec2(bottomRight.x + outset, bottomRight.y + outset),
                        (shadowColor & 0x00FFFFFFu) | (alpha << 24), radius + outset);
                }
            }


            /*
             * The innermost ring, and the whole point of the edge: the accent at
             * 16% over #2f2f38, not flat grey. This is what gives the panel a
             * faintly coloured rim instead of a lifeless one. It lies outside
             * the window rect, so it belongs on this list too.
             *
             * Thickness is deliberately NOT scaled by DPI: this wants to be a
             * one-pixel hairline at any scale, and Scaled(1.0f) would fatten it
             * to two on a 150% display.
             *
             * The tint runs past the reference's .16 as well. That value is
             * computed against the reference's own dark backdrop; over the light
             * grey host it reads almost black, so the rim needs more accent in
             * it to come across as coloured at all.
             */
            drawList->AddRect(ImVec2(topLeft.x - 1.0f, topLeft.y - 1.0f),
                              ImVec2(bottomRight.x + 1.0f, bottomRight.y + 1.0f),
                              Tinted(PANEL_RING, 0.42f), Scaled(panelRadius), 0, 1.0f);
        }
    }

    int ScriptCount() { return IM_ARRAYSIZE(demoScripts); }

    const char* ScriptName(int index)
    {
        return (index >= 0 && index < IM_ARRAYSIZE(demoScripts)) ? demoScripts[index].name : "";
    }

    bool* ScriptLoaded(int index)
    {
        return (index >= 0 && index < IM_ARRAYSIZE(demoScripts)) ? &demoScripts[index].loaded : nullptr;
    }

    Panel& Panel::Get()
    {
        /*
         * static inside a function means one instance shared by every call, not
         * a fresh local: it is built the first time control reaches this line
         * and lives until the program ends. The closest Java equivalent is a
         * private static field, lazily initialised.
         */
        static Panel instance;
        return instance;
    }

    const Fonts& Panel::GetFonts()
    {
        return Get().fonts;
    }

    void Panel::Init(float dpiScale)
    {
        fonts = LoadFonts(dpiScale);
        Apply(dpiScale);
        /*
         * BuildControls before config::Load, always: Load walks the defs tables
         * to find the address each saved value belongs at. Against empty tables
         * it finds nothing, drops every value and reports no parse error, so the
         * menu comes up on compiled-in defaults looking perfectly healthy.
         */
        BuildControls(settings);

        // the config that was active last time, when it still loads; else the default. Every inject used to come up
        // on default.cfg, whatever had been loaded before (Bold name off again, and the like)
        char lastActive[sizeof(configName)] = "";
        if (FILE* file = std::fopen(ACTIVE_CONFIG_FILE, "r"))
        {
            if (std::fgets(lastActive, sizeof(lastActive), file))
                lastActive[std::strcspn(lastActive, "\r\n")] = '\0';
            std::fclose(file);
        }
        // a first launch: no default.cfg yet, so write the one Vintage ships (configs/default.cfg) and start on it
        config::Install("default", DEFAULT_CONFIG_PARTS, sizeof(DEFAULT_CONFIG_PARTS) / sizeof(DEFAULT_CONFIG_PARTS[0]));
        if (lastActive[0] && config::Load(lastActive) == config::LoadResult::Ok)
            std::snprintf(configName, sizeof(configName), "%s", lastActive);
        else
            config::Load(configName);
    }

    void Panel::Rescale(float dpiScale)
    {
        fonts = LoadFonts(dpiScale);
        Apply(dpiScale);
    }

    void Panel::ToggleVisibility()
    {
        isOpen = !isOpen;
        if (isOpen)
            return;

        /*
         * A drag or a half-typed search must not survive being hidden, or the
         * panel jumps the moment it comes back. Clearing the text is also what
         * lets the collapse test in Draw fire at all, since that test wants an
         * empty field.
         *
         * searchExpanded, searchOpenAmount and searchHasFocus are deliberately
         * left alone: reopening then shows the field mid-collapse for a frame or
         * two, which is cheaper than special-casing the tween here.
         */
        dragging = false;
        searchText[0] = '\0';

        /*
         * Only the flag. The write happens at the top of the next Draw, which is
         * a frame where the panel is already hidden, which is why that flush
         * sits above the !isOpen early return.
         *
         * Only when something is actually pending. OnChanged already raises the
         * flag for every real change, so an unconditional raise here writes the
         * whole file every time the menu is hidden, even when nothing was
         * touched.
         */
        if (autosaveSeconds > 0.0f)
        {
            configDirty      = true;
            hideFlushPending = true;
        }

        /*
         * A name field left open behind a hidden panel never gets another frame
         * to close itself, so it would still be open on reopen with its focus
         * grace already spent, looking stuck, and would hold the autosave paused
         * the whole time.
         */
        configNewOpen = false;
    }

    void Panel::OnChanged(const char* controlId)
    {
        /*
         * A stub, and the one sink every control and every button routes
         * through, so real behaviour can be hung here without touching a draw
         * site. Whatever replaces this has to be cheap: it fires on every frame
         * a slider is being dragged, inside the frame.
         */
        /*
         * Edge triggered, not per frame. The arming below runs on every frame of
         * a drag, but the report only fires when the countdown was at rest, so a
         * two second drag prints once instead of a hundred and twenty times. A
         * console on Windows flushes per line, so an unconditional print here is
         * a real per-frame cost inside the frame, which is exactly what the
         * paragraph above warns against.
         */
        if (Get().autosaveSeconds <= 0.0f)
            std::printf("[menu] %s changed\n", controlId);

        /*
         * Arming the autosave, and the reason this is an assignment and not a
         * +=. This runs on EVERY frame of a drag, so accumulating would push
         * the deadline three seconds further away sixty times a second and the
         * write would never arrive; a plain assignment RE-ARMS instead, so the
         * countdown restarts on each frame of the drag and expires once, three
         * seconds after the mouse settles. One write per gesture, not one per
         * frame.
         *
         * static means this function has no `this`, so the singleton is fetched
         * by hand. Get() hands back the one Panel, and a static member function
         * is still inside the class, so the private fields below are reachable.
         */
        Panel& panel = Get();
        panel.autosaveSeconds = AUTOSAVE_DELAY_SECONDS;
        panel.configDirty     = true;
    }

    bool Panel::SaveActiveConfig()
    {
        const bool saved = config::Save(configName);
        OnChanged("config saved");

        /*
         * Only a write that actually landed counts as clean. config::Save
         * returns false when the name is refused, the temporary file will not
         * open, or the move into place fails, and clearing the flags on that
         * path would throw the session away with nothing on screen to say so.
         * Leaving them set means the OnChanged above has already re-armed the
         * countdown, so the next expiry retries.
         *
         * After the OnChanged call, never before it: OnChanged raises the flag
         * again, and a save is precisely the thing it was asking for. Clear them
         * the other way round and every write schedules the next one forever.
         *
         * The result is handed back rather than swallowed, for the one caller
         * that is about to destroy what this was protecting: see the flush in
         * the config manager's LOAD.
         */
        if (!saved)
            return false;

        configDirty     = false;
        autosaveSeconds = 0.0f;
        return true;
    }

    /*
     * One frame, in a fixed order. Roughly: flush the config, read the toggle
     * key, promote last frame's clicks, apply hotkeys, settle the accent and the
     * panel position, emit the window and its regions, then the overlays. Nearly
     * every step below is where it is for a reason spelled out beside it.
     */
    void Panel::Draw()
    {
        /*
         * Above the !isOpen return on purpose. ToggleVisibility only raises the
         * flag, so the frame that does the writing is one where the panel is
         * already hidden. Move this down and hiding the menu never saves: the
         * write waits for the next time the panel is opened, and an unload or a
         * crash in between loses the session silently.
         *
         * The !isOpen half is what keeps this the write-on-HIDE flush now that
         * OnChanged also raises configDirty. Without it every control change
         * would be written by the very next frame, which is a full file write
         * per frame for the whole length of a slider drag, and the countdown
         * below would never get to expire at all.
         *
         * EDGE triggered on hideFlushPending, and never on configDirty, which
         * is a level: the flag is cleared here rather than by the write, so one
         * hide buys exactly one attempt. Test configDirty instead and a refused
         * write leaves it standing, the same condition holds next frame, and
         * the panel writes the whole file every frame for as long as it stays
         * hidden. Clearing configDirty after the call to stop that storm is the
         * other half of the same trap: it discards the refusal and the re-armed
         * countdown with it, so a transient lock on the file loses the session
         * with nothing on screen saying so. Neither flag is touched here on
         * failure, so the countdown below still retries.
         */
        // Unload: save what is still pending (the config's 3 s autosave, skins, per-map look) before the hooks go
        if (unloadFrames > 0 && --unloadFrames == 0)
        {
            if (configDirty)
                SaveActiveConfig();
            unloadRequested = true;
        }

        if (hideFlushPending && !isOpen)
        {
            hideFlushPending = false;
            SaveActiveConfig();
        }

        /*
         * The autosave, so a session reaches disk while the menu is still open
         * rather than only when it is hidden.
         *
         * Held while the config manager has its NEW name field open: that field
         * is mid-edit state, and a write landing between two keystrokes races a
         * half-typed name. The countdown is paused rather than cancelled, so the
         * change is still written once the field closes.
         */
        if (autosaveSeconds > 0.0f && !configNewOpen && !ImGui::IsAnyItemActive())
        {
            autosaveSeconds -= ImGui::GetIO().DeltaTime;
            if (autosaveSeconds <= 0.0f)
            {
                autosaveSeconds = 0.0f;
                if (configDirty)
                    SaveActiveConfig();
            }
        }

        /*
         * The "Panel key" combo on the Main tab is the single source of truth
         * for the toggle; MENU_TOGGLE_KEYS is positionally parallel to
         * MENU_KEY_OPTIONS in vars.h, which is what that combo indexes. Extend
         * one list without the other and the menu binds to a key the combo does
         * not name: the range guard below stops the bad read, not the mismatch.
         */
        static constexpr ImGuiKey MENU_TOGGLE_KEYS[] = { ImGuiKey_Insert, ImGuiKey_Delete,
                                                    ImGuiKey_F1, ImGuiKey_Home };
        const int keyIndex = (settings.menuKey >= 0 && settings.menuKey < IM_ARRAYSIZE(MENU_TOGGLE_KEYS))
                                  ? settings.menuKey : 0;
        /*
         * Gated on keyboard capture. Two of the four choices are Delete and
         * Home, both ordinary text-editing keys, and the two-argument
         * IsKeyPressed asks with ImGuiKeyOwner_Any, which skips the guard that
         * would otherwise keep an active InputText's keys to itself. Ungated,
         * pressing Delete to fix a typo in the search box or in the config
         * manager's NEW field hides the whole menu instead.
         */
        if (!ImGui::GetIO().WantTextInput &&
            ImGui::IsKeyPressed(MENU_TOGGLE_KEYS[keyIndex], false))
            ToggleVisibility();

        /*
         * Above the early return, like the toggle key: in a game the panel is
         * shut nearly all the time, and that is exactly when binds have to
         * work. Still ahead of every control, so a key pressed this frame is
         * already reflected in what the user sees rather than a frame late, and
         * a Hold hotkey wins against a drag on the same control. Also ahead of
         * the keybind HUD below, so the strip shows this frame's state.
         */
        hotkeys::Apply();

        /*
         * Above the early return, because a watermark that disappeared with the
         * menu would not be a watermark: the whole point of it is the frames
         * where the panel is shut.
         *
         * That position is also why the accent is resolved here and handed over
         * rather than left to theme::accent. SetAccent does not run until below
         * this line, so on a hidden frame the global still holds the colour
         * from whenever the menu was last open, and a Pulse accent would sit
         * frozen for exactly as long as the watermark is the only thing drawn.
         *
         * The user name is the same demo string the footer's profile shows. A
         * host embedding this passes its own; nothing here reads it from
         * anywhere, which is what keeps this file free of an account system.
         */
        const ImU32 hudAccent = ResolveColor(settings.accentColor);

        /*
         * The two strips stack: Watermark hands back its own bottom edge and
         * the keybind list starts a gap below it, so neither has to know the
         * other's height and turning the watermark off simply moves the list up.
         */
        float hudBottom = Scaled(10.0f) - Scaled(6.0f);
        if (settings.screenWatermark)
            hudBottom = hud::Watermark(fonts, hudAccent, settings.menuName, brandPing, logo, logoSize);

        if (settings.screenKeybinds)
            hud::Keybinds(fonts, hudAccent, hudBottom + Scaled(6.0f), isOpen);

        std::vector<std::string>  shownSpectators;
        std::vector<IndicatorRow> shownIndicators;
        bool                      showSpectators;
        NetInfoValues             shownNetInfo;
        std::vector<NadeTag>      shownNadeTags;
        ImVec2                    nadeTagScale(1.0f, 1.0f);
        {
            std::lock_guard<std::mutex> lock(handoff);
            shownNadeTags = nadeTags;
            // the game's screen onto the overlay's: the same size in practice, scaled in case the back buffer isn't
            if (nadeTagScreen.x > 0.0f && nadeTagScreen.y > 0.0f)
                nadeTagScale = ImVec2(ImGui::GetIO().DisplaySize.x / nadeTagScreen.x, ImGui::GetIO().DisplaySize.y / nadeTagScreen.y);
            shownSpectators = spectators;
            shownIndicators = indicators;
            showSpectators  = spectatorsShown;
            shownNetInfo    = netInfo;
        }
        if (showSpectators)
        {
            const char* names[16] = {};
            const int count = static_cast<int>(shownSpectators.size() < 16 ? shownSpectators.size() : 16);
            for (int i = 0; i < count; ++i)
                names[i] = shownSpectators[i].c_str();
            hud::Spectators(fonts, hudAccent, hudBottom + Scaled(160.0f), names, count, isOpen);
        }

        hud::NadeTags(fonts, hudAccent, shownNadeTags.data(), static_cast<int>(shownNadeTags.size()), nadeTagScale);
        hud::Indicators(fonts, shownIndicators.data(), static_cast<int>(shownIndicators.size()));
        hud::EventLog(fonts, hudAccent);
        hud::Arrows(hudAccent, arrowReal, arrowFake, arrowsShown);
        if (shownNetInfo.shown)
            hud::NetInfoBar(fonts, shownNetInfo);

        if (!isOpen)
            return;

        /*
         * Clicks recorded last frame take effect here, before anything is drawn,
         * so the sidebar, the content and any list all flip together. No click
         * site anywhere writes these three; each writes its pending twin and
         * waits for this line. Write a live field from a click handler and the
         * rows already submitted this frame keep the old selection while the
         * rows after it take the new one, so two light at once.
         */
        tabIndex = pendingTabIndex;
        scriptIndex = pendingScriptIndex;
        playerIndex = pendingPlayerIndex;

        /*
         * Settled once, here, so the global theme::accent every draw site reads
         * is the same colour for the whole frame. Called mid-frame instead, the
         * surfaces already emitted keep the old accent and the panel wears two
         * at once. The price of the fixed position is that editing the accent
         * control takes visible effect on the following frame.
         */
        SetAccent(ResolveColor(settings.accentColor));
        SetTheme(ResolveColor(settings.accentColor), settings.styleBlur ? 0.98f : 1.0f);

        /*
         * The Style tab's values are published here, in the same place and for
         * exactly the same reason as the accent above: a radius that changed
         * halfway through a frame rounds the header to one value and the footer
         * to another, and the panel visibly comes apart while a slider is being
         * dragged.
         *
         * The percentages become plain fractions on the way through, so no draw
         * site downstream has to remember which of these is a percent and which
         * is a design pixel.
         *
         * ALL NINE of them, sidebar included. A draw site that reaches into
         * `settings` for its own value is reading a number that may already have
         * moved, and it is the one number on screen that will disagree with the
         * rest of the frame.
         */
        theme::panelRadius     = static_cast<float>(settings.stylePanelRadius);
        theme::cardRadius      = static_cast<float>(settings.styleCardRadius);
        theme::buttonRadius    = static_cast<float>(settings.styleButtonRadius);
        theme::shadowSpread    = static_cast<float>(settings.styleShadowSize);
        theme::shadowStrength  = settings.styleShadowStrength / 100.0f;
        theme::shadowColor     = ResolveColor(settings.styleShadowColor);
        theme::tabPillOpacity  = settings.styleTabPillOpacity / 100.0f;
        theme::tabPillRadius   = static_cast<float>(settings.styleTabPillRadius);
        theme::iconOpacity     = settings.styleIconOpacity / 100.0f;

        /*
         * ImGui keeps its own rounding, set once in theme::Apply from the same
         * radii and then multiplied by ScaleAllSizes. It will not follow a live
         * change, so without this the panel background keeps its old corners
         * while our painted caps take the new ones, and the darker window fill
         * shows past them as a wedge in each corner.
         *
         * These are the only radii in the project that are pre-multiplied
         * rather than passed through Scaled() at the point of use, so the
         * multiply has to happen here, and it has to land on the same number
         * Apply would have produced: ScaleAllSizes wraps every field in
         * ImTrunc, hence the truncation. Assign Scaled() alone and at 125% a
         * 6px panel radius is 7.5 here against the 7 Apply left, which is the
         * same wedge back again, just a sliver of it.
         */
        ImGuiStyle& imguiStyle    = ImGui::GetStyle();
        imguiStyle.WindowRounding = std::trunc(Scaled(theme::panelRadius));
        imguiStyle.ChildRounding  = std::trunc(Scaled(theme::cardRadius));
        imguiStyle.FrameRounding  = imguiStyle.ChildRounding;
        imguiStyle.PopupRounding  = imguiStyle.ChildRounding;

        /*
         * Paired with the PopFont after the modals, at the very bottom. The
         * !isOpen return above is deliberately on the other side of this push:
         * any return added between the two leaves the font stack unbalanced,
         * which asserts inside ImGui::Render and takes the frame with it.
         */
        ImGui::PushFont(fonts.body);

        const ImGuiIO& io = ImGui::GetIO();
        if (highlightSecondsLeft > 0.0f)
            highlightSecondsLeft -= io.DeltaTime;
        /*
         * Gated on keyboard capture, exactly like the panel toggle key above,
         * and for the same reason: the two-argument IsKeyPressed asks with
         * ImGuiKeyOwner_Any, which walks past the guard an active InputText
         * would otherwise get. Ungated, Ctrl+F pressed while typing in the
         * config manager's NEW field yanks focus out to the search box sitting
         * behind the modal, so the keystrokes after it land somewhere the user
         * cannot even see.
         */
        if (!io.WantTextInput && io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_F, false))
        {
            searchExpanded = true;
            wantSearchFocus = true;
            searchGraceFrames = 4;
        }

        /*
         * Folds back once it has lost focus and holds no text.
         *
         * The grace window is load-bearing. SetKeyboardFocusHere only takes
         * effect on the FOLLOWING frame, so between the request and the arrival
         * there is a frame where the field is neither pending nor focused, and
         * without this it would collapse the instant it opened.
         *
         * The counter is worth two frames at minimum, and the two ways of
         * opening the field do not get the same number: Ctrl+F is handled just
         * above, so its 4 is decremented in the same frame and buys 3, while the
         * collapsed-button click inside DrawSearch happens after this line and
         * keeps all 4.
         */
        if (searchGraceFrames > 0)
            --searchGraceFrames;
        if (searchExpanded && searchGraceFrames == 0 && !wantSearchFocus && !searchHasFocus &&
            searchText[0] == '\0')
            searchExpanded = false;

        searchOpenAmount += (searchExpanded ? 1.0f : -1.0f) * io.DeltaTime * 7.0f;
        searchOpenAmount = searchOpenAmount < 0.0f ? 0.0f : (searchOpenAmount > 1.0f ? 1.0f : searchOpenAmount);
        const float panelWidth  = Scaled(layout.windowWidth);
        const float panelHeight = Scaled(layout.windowHeight);

        /*
         * Placement is resolved here, before a single rect is emitted. Moving
         * the window part-way through a frame would leave everything drawn up to
         * that point at the old origin and everything after it at the new one,
         * which is what makes a panel visibly tear apart under the cursor.
         */
        if (viewportSize.x != io.DisplaySize.x || viewportSize.y != io.DisplaySize.y)
        {
            viewportSize = io.DisplaySize;
            position = ImVec2((io.DisplaySize.x - panelWidth) * 0.5f,
                              (io.DisplaySize.y - panelHeight) * 0.5f);
        }
        if (dragging)
        {
            position.x += io.MouseDelta.x;
            position.y += io.MouseDelta.y;

            /*
             * Clamped the instant it is accumulated, because the only surface
             * that can move the panel is the title bar. Let the accumulation
             * run free and a fast upward drag puts the header above the top of
             * the client area, where there is nothing left to grab: the panel
             * is stranded off screen for good, and the only way back is
             * deleting the .cfg the position was saved into. The same happens
             * sideways, since a panel dragged past an edge leaves only its body
             * showing and the body does not drag.
             *
             * A header's worth of bar is what is kept reachable, not a whole
             * panel: the y floor is 0 so the bar can never go above the top,
             * and the x range runs from header - panelWidth (bar just inside
             * the right edge) to DisplaySize.x - header (bar just inside the
             * left edge).
             */
            const float header = Scaled(layout.headerHeight);
            const float maxY   = io.DisplaySize.y - header;
            /*
         * Derived from the DRAG SURFACE, not the panel. The drag button spans
         * only as far as the search field, so clamping to the panel's right
         * edge would leave a sliver on screen containing the search box and the
         * hotkey button, neither of which moves the panel: visible and still
         * stranded.
         */
        const float dragWidth = panelWidth - Scaled(60.0f);
        const float minX   = header - dragWidth;
            const float maxX   = io.DisplaySize.x - header;
            position.x = position.x < minX ? minX : (position.x > maxX ? maxX : position.x);
            position.y = position.y < 0.0f ? 0.0f : (position.y > maxY ? maxY : position.y);
        }

        /*
         * Whole pixels keep the 1px borders and the text raster crisp. The three
         * modals floor the same position to rebuild this rect rather than reading
         * GetWindowPos back; drop either floor and the dim rectangle lands half
         * a pixel off the panel, leaving a bright seam down one edge.
         */
        ImGui::SetNextWindowSize(ImVec2(panelWidth, panelHeight), ImGuiCond_Always);
        ImGui::SetNextWindowPos(ImVec2(std::floor(position.x), std::floor(position.y)), ImGuiCond_Always);

        ImGui::Begin("VINTAGE", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar |
                     ImGuiWindowFlags_NoMove);

        ImDrawList*  drawList = ImGui::GetWindowDrawList();
        const ImVec2 panelTopLeft = ImGui::GetWindowPos();
        const ImVec2 panelBottomRight = ImVec2(panelTopLeft.x + panelWidth,
                                               panelTopLeft.y + panelHeight);

        /*
         * First of the frame, so the panel's own surfaces cover the innermost
         * layers. It lands on the background list, not on drawList.
         */
        DropShadow(panelTopLeft, panelBottomRight);

        // the game frame behind the panel, blurred by the host; the translucent surfaces below tint it
        if (backdrop && settings.styleBlur)
        {
            // the host's copy is 1/16 size; 3x3 taps a texel and a half apart, each blended at 1/(n+1),
            // average out the blockiness bilinear stretching leaves
            const ImVec2 screen = ImGui::GetIO().DisplaySize;
            const ImVec2 uvMin(panelTopLeft.x / screen.x, panelTopLeft.y / screen.y);
            const ImVec2 uvMax(panelBottomRight.x / screen.x, panelBottomRight.y / screen.y);
            const ImVec2 texel(24.0f / screen.x, 24.0f / screen.y);
            int tap = 0;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx, ++tap)
                {
                    const ImVec2 shift(dx * texel.x, dy * texel.y);
                    drawList->AddImageRounded(backdrop, panelTopLeft, panelBottomRight,
                                              ImVec2(uvMin.x + shift.x, uvMin.y + shift.y),
                                              ImVec2(uvMax.x + shift.x, uvMax.y + shift.y),
                                              IM_COL32(255, 255, 255, 255 / (tap + 1)), Scaled(panelRadius));
                }
        }

        DrawTitleBar(panelWidth);

        const float bodyHeight = panelHeight - Scaled(layout.headerHeight) - Scaled(layout.footerHeight);
        drawList->AddRectFilled(
            ImVec2(panelTopLeft.x + Scaled(layout.sidebarWidth),
                   panelTopLeft.y + Scaled(layout.headerHeight)),
            ImVec2(panelBottomRight.x, panelTopLeft.y + Scaled(layout.headerHeight) + bodyHeight),
            CONTENT_BG);

        DrawSidebar(bodyHeight);

        ImGui::SetCursorPos(ImVec2(Scaled(layout.sidebarWidth) + Scaled(layout.padding), Scaled(layout.headerHeight) + Scaled(layout.padding)));
        ImGui::BeginChild("##content",
                          ImVec2(panelWidth - Scaled(layout.sidebarWidth) - Scaled(layout.padding) * 2.0f, bodyHeight - Scaled(layout.padding) * 2.0f));
        DrawContent();
        ImGui::EndChild();

        DrawFooter(panelWidth);

        /*
         * The reference's z-index 60 overlay, emitting no items of its own.
         * It reaches less far than the reference's does: this is the PANEL
         * window's draw list, and ImGui appends each child window's list after
         * its parent's, so the sheen lies over the header, sidebar, backing fill
         * and footer but under everything drawn inside ##content. Widening the
         * content child to touch the panel edge would make the gap obvious.
         */
        Sheen(drawList, panelTopLeft, panelBottomRight, Scaled(panelRadius));

        /*
         * Stroked last, after the header, sidebar, content fill and footer
         * rects. Stroke it before them and they cover it exactly, so the border
         * never appears at all.
         */
        drawList->AddRect(panelTopLeft, panelBottomRight, OUTLINE, Scaled(panelRadius));

        ImGui::End();

        /*
         * Submitted after the panel's End(), so all of these become later
         * top-level windows. Inside the panel they would lose twice over: the
         * content child's draw list paints over them whatever the call order,
         * and the panel's own items win the hit test.
         */
        DrawSuggestions();
        hotkeys::DrawEditor();

        /*
         * Unconditional, once a frame, and after DrawEditor has had its chance
         * to raise the request: the take clears the flag, so guarding it behind
         * an activeModal test eats the MANAGE ALL click and the button looks
         * dead. ManagerRequestControl has to be read in this same frame, since
         * the take does not clear it and later it names whichever control used
         * MANAGE ALL last, which after a Remove may hold no hotkey at all.
         */
        if (hotkeys::TakeManagerRequest())
        {
            activeModal = MODAL_HOTKEYS;
            selectedHotkeyControl = hotkeys::ManagerRequestControl();
        }
        if (activeModal == MODAL_CONFIGS)      DrawConfigManager();
        else if (activeModal == MODAL_PROFILE) DrawProfile();
        else if (activeModal == MODAL_HOTKEYS)   DrawHotkeyManager();
        ImGui::PopFont();
    }

    void Panel::DrawTitleBar(float width)
    {
        ImDrawList*  drawList = ImGui::GetWindowDrawList();
        const ImVec2 barTopLeft  = ImGui::GetWindowPos();
        const float  barHeight = Scaled(layout.headerHeight);
        const ImVec2 barBottomRight = ImVec2(barTopLeft.x + width, barTopLeft.y + barHeight);

        /*
         * linear-gradient(180deg, tintHead, transparent) over
         * linear-gradient(180deg, #1f1f26, #121216), then the inset highlights.
         */
        VerticalGradient(drawList, barTopLeft, barBottomRight, HEADER_TOP, HEADER_BOTTOM,
                         Scaled(panelRadius), ImDrawFlags_RoundCornersTop);
        drawList->AddLine(ImVec2(barTopLeft.x, barBottomRight.y - 1),
                          ImVec2(barBottomRight.x, barBottomRight.y - 1), RULE);


        const float fieldHeight    = Scaled(34.0f);
        const float collapsedWidth = fieldHeight;
        const float expandedWidth  = Scaled(190.0f);
        const float fieldWidth     = collapsedWidth +
                                     (expandedWidth - collapsedWidth) * Ease(searchOpenAmount);

        /*
         * The hotkey button sits hard right; the search field grows leftward
         * from beside it, so the icon never moves as the field opens and closes.
         */
        const ImVec2 keysTopLeft(barBottomRight.x - Scaled(13.0f) - fieldHeight,
                                 barTopLeft.y + (barHeight - fieldHeight) * 0.5f);
        const ImVec2 keysBottomRight(keysTopLeft.x + fieldHeight, keysTopLeft.y + fieldHeight);

        /*
         * Cached for DrawSuggestions, which runs after the panel's End() and
         * hangs its list off this rect. DrawTitleBar has to run first in the
         * same frame, or the popup trails a frame behind the field and slides
         * for the whole open and close animation.
         */
        searchFieldTopLeft = ImVec2(keysTopLeft.x - Scaled(8.0f) - fieldWidth, keysTopLeft.y);
        searchFieldBottomRight = ImVec2(searchFieldTopLeft.x + fieldWidth,
                                        searchFieldTopLeft.y + fieldHeight);
        DrawSearch(searchFieldTopLeft, searchFieldBottomRight);
        DrawHotkeysButton(keysTopLeft, keysBottomRight);

        /*
         * Drag surface covers the rest of the bar. The grab is only recorded
         * here; the move is applied at the top of the next frame, before any
         * geometry is read.
         */
        ImGui::SetCursorPos(ImVec2(0.0f, 0.0f));
        ImGui::InvisibleButton("##drag", ImVec2(searchFieldTopLeft.x - barTopLeft.x, barHeight));
        dragging = ImGui::IsItemActive();

        // the VL mark: V in white, L in the accent, as in assets/vintage-mark.svg (150 x 70 units)
        const float markScale = Scaled(44.0f) / 150.0f;
        const ImVec2 markOrigin(barTopLeft.x + Scaled(20.0f),
                                std::floor(barTopLeft.y + (barHeight - 70.0f * markScale) * 0.5f));
        float markWidth = 150.0f * markScale;
        if (logo && logoSize.x > 0.0f && logoSize.y > 0.0f)
        {
            // a custom logo is fitted into an 88 x 36 design-pixel box, keeping its shape
            const float fit = std::fmin(Scaled(88.0f) / logoSize.x, Scaled(36.0f) / logoSize.y);
            const ImVec2 size(std::floor(logoSize.x * fit), std::floor(logoSize.y * fit));
            const ImVec2 logoTopLeft(markOrigin.x, std::floor(barTopLeft.y + (barHeight - size.y) * 0.5f));
            drawList->AddImage(logo, logoTopLeft, ImVec2(logoTopLeft.x + size.x, logoTopLeft.y + size.y));
            markWidth = size.x;
        }
        else
            hud::Mark(drawList, markOrigin, markScale, accent);

        const float dividerX = std::floor(markOrigin.x + markWidth + Scaled(16.0f));
        drawList->AddLine(ImVec2(dividerX, barTopLeft.y + barHeight * 0.3f),
                          ImVec2(dividerX, barTopLeft.y + barHeight * 0.7f), OUTLINE);

        // the page you are on, then the sidebar group it sits in, muted
        const char* pageName  = "";
        const char* groupName = "";
        {
            int categoryCount = 0;
            const Category* categories = Categories(categoryCount);
            for (int c = 0, flat = 0; c < categoryCount; ++c)
                for (int t = 0; t < categories[c].tabCount; ++t, ++flat)
                    if (flat == tabIndex)
                    {
                        pageName  = categories[c].tabs[t].name;
                        groupName = categories[c].name;
                    }
        }
        ImFont* titleFont = fonts.title;
        const float titleX = dividerX + Scaled(17.0f);
        const float titleY = std::floor(barTopLeft.y + (barHeight - titleFont->FontSize) * 0.5f);
        drawList->AddText(titleFont, titleFont->FontSize, ImVec2(titleX, titleY), TEXT_TITLE, pageName);
        const float titleWidth =
            titleFont->CalcTextSizeA(titleFont->FontSize, FLT_MAX, 0.0f, pageName).x;

        ImFont* groupFont = fonts.tabLabel;
        drawList->AddText(groupFont, groupFont->FontSize,
                          ImVec2(titleX + titleWidth + Scaled(10.0f),
                                 titleY + titleFont->FontSize - groupFont->FontSize - Scaled(0.5f)),
                          TEXT_META, groupName);
    }

    void Panel::DrawHotkeysButton(ImVec2 topLeft, ImVec2 bottomRight)
    {
        ImDrawList* drawList = ImGui::GetWindowDrawList();

        ImGui::SetCursorScreenPos(topLeft);
        ImGui::InvisibleButton("##binds", ImVec2(bottomRight.x - topLeft.x,
                                                 bottomRight.y - topLeft.y));
        if (ImGui::IsItemClicked())
            activeModal = (activeModal == MODAL_HOTKEYS) ? MODAL_NONE : MODAL_HOTKEYS;
        const float hoverAmount = HoverFade(ImGui::GetItemID(), ImGui::IsItemHovered());

        const bool managerOpen = (activeModal == MODAL_HOTKEYS);
        FramedRect(drawList, topLeft, bottomRight,
                   managerOpen ? BUTTON_FACE_HOVER : Mix(BUTTON_FACE, BUTTON_FACE_HOVER, hoverAmount),
                   BUTTON_RING, Scaled(buttonRadius));

        /*
         * A keyboard: an outer shell, two rows of keys, and a wider bar for the
         * space key. Drawn rather than pulled from an icon font, like the
         * magnifier beside it. No badge: the glyph simply brightens once
         * anything is bound.
         *
         * Only the pointer's own brightening is eased. The open state lands on
         * TEXT_GROUP outright, because it answers "is the dialog up" and not
         * "where is the pointer": ramping it too would make the button look a
         * tenth of a second late to a click it already handled.
         */
        const ImU32 restingTint = hotkeys::Count() > 0 ? TEXT_LABEL : TEXT_DIM;
        const ImU32 glyphTint   = managerOpen
                                      ? TEXT_GROUP
                                      : Mix(restingTint, TEXT_GROUP, hoverAmount);

        const float side = bottomRight.x - topLeft.x;
        const ImVec2 shellTopLeft(topLeft.x + side * 0.24f, topLeft.y + side * 0.31f);
        const ImVec2 shellBottomRight(bottomRight.x - side * 0.24f, bottomRight.y - side * 0.31f);
        drawList->AddRect(shellTopLeft, shellBottomRight, glyphTint, Scaled(1.0f), 0, Scaled(1.0f));

        const float keyWidth = (shellBottomRight.x - shellTopLeft.x - Scaled(2.0f) * 5.0f) / 4.0f;
        const float keyHeight = Scaled(1.6f);
        for (int row = 0; row < 2; ++row)
            for (int col = 0; col < 4; ++col)
            {
                const float keyX = shellTopLeft.x + Scaled(2.0f) + col * (keyWidth + Scaled(2.0f));
                const float keyY = shellTopLeft.y + Scaled(2.5f) + row * (keyHeight + Scaled(2.0f));
                drawList->AddRectFilled(ImVec2(keyX, keyY),
                                        ImVec2(keyX + keyWidth, keyY + keyHeight), glyphTint);
            }
        drawList->AddRectFilled(
            ImVec2(shellTopLeft.x + Scaled(4.0f), shellBottomRight.y - Scaled(4.0f)),
            ImVec2(shellBottomRight.x - Scaled(4.0f), shellBottomRight.y - Scaled(4.0f) + keyHeight),
            glyphTint);

    }

    void Panel::DrawSearch(ImVec2 fieldTopLeft, ImVec2 fieldBottomRight)
    {
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        const float height   = fieldBottomRight.y - fieldTopLeft.y;

        /*
         * Which widget gets submitted switches on the logical flag, never on
         * searchOpenAmount. Driven off the tween, the frame that takes keyboard
         * focus would be one where the field is still a few pixels wide, and the
         * first keystrokes would go into an InputText with no room for them.
         */
        const bool  expanded = searchExpanded;

        FramedRect(drawList, fieldTopLeft, fieldBottomRight, expanded ? SUNKEN_BG : BUTTON_FACE, BUTTON_RING,
                   Scaled(buttonRadius));

        /*
         * Magnifier, drawn rather than pulled from an icon font. Dead centre of
         * the box while collapsed, sliding to the left inset as it expands.
         */
        const float centredX = (fieldTopLeft.x + fieldBottomRight.x) * 0.5f;
        const float dockedX  = fieldTopLeft.x + Scaled(16.0f);
        const ImVec2 lens(centredX + (dockedX - centredX) * Ease(searchOpenAmount),
                          (fieldTopLeft.y + fieldBottomRight.y) * 0.5f);
        Magnifier(drawList, lens, Scaled(5.5f), expanded ? TEXT_DIM : TEXT_GROUP, Scaled(1.7f));

        /* Collapsed, the whole thing is one button that opens the field. */
        if (!expanded)
        {
            ImGui::SetCursorScreenPos(fieldTopLeft);
            ImGui::InvisibleButton("##search_open",
                                   ImVec2(fieldBottomRight.x - fieldTopLeft.x, height));
            if (ImGui::IsItemClicked())
            {
                searchExpanded = true;
                wantSearchFocus = true;
                searchGraceFrames = 4;
            }
            return;
        }

        /*
         * Zero frame padding means InputText draws its text exactly at the
         * cursor, so the live text lands on the same baseline as the "search"
         * placeholder instead of a few pixels off it.
         */
        const float textX = fieldTopLeft.x + Scaled(30.0f);
        const float textY = fieldTopLeft.y + (height - ImGui::GetFontSize()) * 0.5f;

        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, 0.0f));
        ImGui::PushStyleColor(ImGuiCol_FrameBg, 0);
        ImGui::PushStyleColor(ImGuiCol_Text, TEXT_STRONG);

        /*
         * Clamped, because while the field is still growing this is negative,
         * and ImGui reads a negative next-item width as "the content region's
         * right edge, minus this much" rather than as "no width". The field
         * would stretch away to the panel edge for the first frames of the open
         * instead of growing out of the button.
         */
        const float textWidth = fieldBottomRight.x - textX - Scaled(6.0f);
        ImGui::SetCursorScreenPos(ImVec2(textX, textY));
        ImGui::SetNextItemWidth(textWidth > 1.0f ? textWidth : 1.0f);
        /*
         * Keep asking until focus actually lands. Clearing the request on the
         * frame it is made drops any keystroke typed before ImGui grants it,
         * which is the frame after.
         */
        if (wantSearchFocus)
            ImGui::SetKeyboardFocusHere();
        ImGui::InputText("##search", searchText, sizeof(searchText));
        /*
         * Reassigned every frame this branch runs, not just when it turns true:
         * a stale true would keep the field logically open forever, since the
         * collapse test in Draw requires !searchHasFocus.
         */
        searchHasFocus = ImGui::IsItemActive();
        if (searchHasFocus)
            wantSearchFocus = false;

        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar();

        if (searchText[0] == '\0' && !searchHasFocus)
            drawList->AddText(ImVec2(textX, textY), TEXT_DIM, "search");
    }

    /*
     * A window of its own, opened after the panel's End().
     *
     * Drawing this on the panel's draw list cannot work at any call order: ImGui
     * appends each child window's draw list after its parent's, so the content
     * child would paint over the list regardless. A separate top-level window is
     * both drawn last and hit-tested first.
     */
    void Panel::DrawSuggestions()
    {
        if (searchText[0] == '\0')
            return;

        ImFont* monoFont = fonts.monospace;

        /*
         * Fixed storage on the stack, so searching costs no allocation. There is
         * no garbage collector and no heap involved: this array ceases to exist
         * at the closing brace of this function, so nothing may keep a pointer
         * into it past the end of the frame. What it holds is safe to copy
         * around because every field is an address into the static defs tables.
         */
        Match matches[MAX_SEARCH_RESULTS];
        int   matchCount = 0;

        /*
         * Category, tab, group, control: the whole table, every time, keeping
         * the best-scoring MAX_SEARCH_RESULTS. Walking all of it rather than
         * stopping at the first few hits is what lets a strong label match in
         * the last tab beat a weak one in the first. Ties keep table order,
         * because a newcomer only displaces a strictly lower score. flatTabIndex
         * counts tabs across category boundaries so a hit carries the index
         * pendingTabIndex wants, exactly as DrawSidebar counts them.
         */
        int categoryCount = 0;
        const Category* categories = Categories(categoryCount);
        int flatTabIndex = 0;
        for (int categoryIndex = 0; categoryIndex < categoryCount; ++categoryIndex)
            for (int tabSlot = 0; tabSlot < categories[categoryIndex].tabCount;
                 ++tabSlot, ++flatTabIndex)
            {
                const Tab& tab = categories[categoryIndex].tabs[tabSlot];
                for (int groupIndex = 0; groupIndex < tab.groupCount; ++groupIndex)
                    for (int controlIndex = 0; controlIndex < tab.groups[groupIndex].controlCount;
                         ++controlIndex)
                    {
                        const Control& control = tab.groups[groupIndex].controls[controlIndex];
                        // a hidden row isn't drawn, so a match on it opened its tab and highlighted nothing
                        if ((control.hideWhenOn && *control.hideWhenOn) || (control.hideWhenOff && !*control.hideWhenOff)
                    || (control.hideWhenZero && *control.hideWhenZero == 0))
                            continue;
                        // nor is one on a hidden card, unless the click can bring it up (CanBeOpened)
                        const Group& card = tab.groups[groupIndex];
                        if (card.selector && *card.selector != card.selectorValue && !CanBeOpened(tab, card, control))
                            continue;
                        const int score = SearchScore(searchText, control,
                                                      tab.groups[groupIndex].title, tab.name);
                        if (score == 0)
                            continue;

                        /* Insertion into a short list kept sorted best-first. */
                        int slot = matchCount;
                        while (slot > 0 && matches[slot - 1].score < score)
                            --slot;
                        if (slot >= MAX_SEARCH_RESULTS)
                            continue;

                        if (matchCount < MAX_SEARCH_RESULTS)
                            ++matchCount;
                        for (int move = matchCount - 1; move > slot; --move)
                            matches[move] = matches[move - 1];
                        matches[slot] = { &control, flatTabIndex, categories[categoryIndex].name,
                                          tab.name, tab.groups[groupIndex].title,
                                          &tab.groups[groupIndex], score };
                    }
            }

        if (matchCount == 0)
            return;

        /* Suggestion list, hanging below the field like a browser's. */
        const float  rowHeight = ImGui::GetFontSize() + monoFont->FontSize + Scaled(11.0f);
        const ImVec2 listTopLeft(searchFieldTopLeft.x, searchFieldBottomRight.y + Scaled(4.0f));
        const ImVec2 listBottomRight(searchFieldBottomRight.x,
                                     listTopLeft.y + rowHeight * matchCount);

        ImGui::SetNextWindowPos(listTopLeft);
        ImGui::SetNextWindowSize(ImVec2(listBottomRight.x - listTopLeft.x,
                                        listBottomRight.y - listTopLeft.y));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        const bool visible = ImGui::Begin("##suggestions", nullptr,
                                          ImGuiWindowFlags_NoDecoration |
                                          ImGuiWindowFlags_NoMove |
                                          ImGuiWindowFlags_NoBackground |
                                          ImGuiWindowFlags_NoSavedSettings |
                                          ImGuiWindowFlags_NoFocusOnAppearing |
                                          ImGuiWindowFlags_NoNav);
        if (!visible)
        {
            ImGui::End();
            ImGui::PopStyleVar();
            return;
        }

        /*
         * Clicking the panel raises it, and a raised panel would cover this list
         * on every later search. Raise the list each frame instead, without
         * taking focus, so the search field keeps the keyboard.
         */
        ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());

        ImDrawList* drawList = ImGui::GetWindowDrawList();
        FramedRect(drawList, listTopLeft, listBottomRight, POPUP_BG, POPUP_RING);

        for (int rowIndex = 0; rowIndex < matchCount; ++rowIndex)
        {
            const ImVec2 rowTopLeft(listTopLeft.x + 1.0f, listTopLeft.y + rowHeight * rowIndex);
            const ImVec2 rowBottomRight(listBottomRight.x - 1.0f, rowTopLeft.y + rowHeight);

            ImGui::SetCursorScreenPos(rowTopLeft);
            ImGui::PushID(rowIndex);
            ImGui::InvisibleButton("##hit", ImVec2(rowBottomRight.x - rowTopLeft.x, rowHeight));
            const float hoverAmount = HoverFade(ImGui::GetItemID(), ImGui::IsItemHovered());
            if (ImGui::IsItemClicked())
            {
                pendingTabIndex = matches[rowIndex].tabIndex;
                const Group*   group  = matches[rowIndex].group;
                const Control* target = matches[rowIndex].control;

                // a control that lives in a colour's picker has no row of its own, and its group is never drawn (its
                // selector must stay unset, or the group shows up as a card). Go to the row of the colour instead: the
                // toggle the swatch sits on, or the colour's own row.
                int tabTotal = 0;
                const Tab& hitTab = Tabs(tabTotal)[matches[rowIndex].tabIndex];
                for (int g = 0; g < hitTab.groupCount; ++g)
                    for (int c = 0; c < hitTab.groups[g].controlCount; ++c)
                    {
                        const Control& owner = hitTab.groups[g].controls[c];
                        if (owner.extras && target >= owner.extras && target < owner.extras + owner.extrasCount)
                        {
                            group  = &hitTab.groups[g];
                            target = owner.inlined && c > 0 ? &owner - 1 : &owner;
                        }
                    }

                // only a selector that switches between cards (a view tab: groups on it with other values) is set.
                // One no other card uses is a hidden group's (never drawn) or a real setting: writing it showed every
                // hidden card for good
                bool switchesCards = false;
                for (int g = 0; g < hitTab.groupCount && group->selector; ++g)
                    switchesCards |= hitTab.groups[g].selector == group->selector && hitTab.groups[g].selectorValue != group->selectorValue;
                if (switchesCards)
                    *group->selector = group->selectorValue;
                // not selector2: it is a real setting (the jitter card's Yaw), only read to show or hide the card;
                // writing it turned a condition's yaw to Jitter just by clicking a search result
                highlightedControl = target;
                highlightSecondsLeft = HIGHLIGHT_SECONDS;
                scrollToHighlightFrames = 3;
                searchText[0] = '\0';
                OnChanged(matches[rowIndex].control->id);
            }
            ImGui::PopID();

            drawList->AddRectFilled(rowTopLeft, rowBottomRight,
                                    Mix(HoverBgFade(), HOVER_BG, hoverAmount));
            drawList->AddRectFilled(rowTopLeft,
                                    ImVec2(rowTopLeft.x + Scaled(2.0f), rowBottomRight.y),
                                    Mix(TEXT_FAINT, accent, hoverAmount));

            drawList->AddText(ImVec2(rowTopLeft.x + Scaled(10.0f), rowTopLeft.y + Scaled(5.0f)),
                              TEXT_ON, matches[rowIndex].control->label);

            /* The path, so a hit in an unfamiliar tab is still findable. */
            char path[96];
            std::snprintf(path, sizeof(path), "%s / %s / %s", matches[rowIndex].categoryName,
                          matches[rowIndex].tabName, matches[rowIndex].groupTitle);
            drawList->AddText(monoFont, monoFont->FontSize,
                              ImVec2(rowTopLeft.x + Scaled(10.0f),
                                     rowTopLeft.y + Scaled(5.0f) + ImGui::GetFontSize()),
                              TEXT_DIM, path);
        }

        ImGui::End();
        ImGui::PopStyleVar();
    }

    namespace
    {
        /**
         * Opens a window covering the whole panel, dims it, and centres a dialog
         * of the given size on it.
         *
         * One window rather than two so the dim, the dialog and its controls
         * share a draw list and their order is simply the order they are written
         * in.
         *
         * The WindowPadding push here is released by EndModal, so every exit
         * path out of a modal has to reach one or the other: the false path
         * below, EndModal at the bottom of each dialog, and the no-selection
         * early return in DrawHotkeyManager. Miss one and every window submitted
         * afterwards inherits the wrong padding, until the stack assert fires at
         * end of frame and names somewhere else entirely.
         *
         * The two trailing & parameters are how C++ returns more than one value:
         * they are not copies, they name the caller's own ImVec2 variables, so
         * assigning to them here writes straight into the caller. A caller that
         * declares them and passes them in gets them filled by the time this
         * returns true.
         *
         * @param dialogSize      the dialog's size in device pixels
         * @param outTopLeft      set to the dialog's top-left corner
         * @param outBottomRight  set to the dialog's bottom-right corner
         * @return                false when ImGui declined to open the window,
         *                        in which case nothing has been drawn and the
         *                        caller must return immediately
         */
        bool BeginModal(const char* id, ImVec2 panelTopLeft, ImVec2 panelBottomRight,
                        ImVec2 dialogSize, ImVec2& outTopLeft, ImVec2& outBottomRight,
                        const ImVec2* anchorBottomLeft = nullptr)
        {
            ImGui::SetNextWindowPos(panelTopLeft);
            ImGui::SetNextWindowSize(ImVec2(panelBottomRight.x - panelTopLeft.x,
                                            panelBottomRight.y - panelTopLeft.y));
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
            /*
             * NoBackground matters: NoDecoration does not imply it, so without
             * it the window paints an opaque fill under the dim and the panel
             * behind vanishes instead of showing through.
             */
            if (!ImGui::Begin(id, nullptr,
                              ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                              ImGuiWindowFlags_NoBackground |
                              ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav))
            {
                ImGui::End();
                ImGui::PopStyleVar();
                return false;
            }

            ImDrawList* drawList = ImGui::GetWindowDrawList();

            /*
             * Every rounding in this function is the LIVE panel radius, not a
             * literal, because the caps drawn over these rects are: ModalHeader
             * rounds its gradient with Scaled(panelRadius) and the hotkey
             * manager's footer does the same. A body left on a fixed 3 while the
             * Style tab winds the panel out to 16 has the cap arc cutting about
             * twelve pixels inside the body's own corner, so each modal wears
             * four wedges of body colour at the top and the outline strokes
             * straight across the cap instead of following it.
             *
             * The dim is on the same number for the same reason: it is the panel
             * rect, so it has to end where the panel ends or it lays square
             * corners over the panel's rounded ones.
             */
            // a popup hung from a button dims the panel less than a dialog that takes it over
            drawList->AddRectFilled(panelTopLeft, panelBottomRight, Hex(0x040406, anchorBottomLeft ? 110 : 200),
                                    Scaled(panelRadius));

            outTopLeft = ImVec2((panelTopLeft.x + panelBottomRight.x - dialogSize.x) * 0.5f,
                                (panelTopLeft.y + panelBottomRight.y - dialogSize.y) * 0.5f);
            if (anchorBottomLeft)
                outTopLeft = ImVec2(std::floor(anchorBottomLeft->x), std::floor(anchorBottomLeft->y - dialogSize.y));
            outBottomRight = ImVec2(outTopLeft.x + dialogSize.x, outTopLeft.y + dialogSize.y);

            /*
             * The dialog body colour, and the same value lives in two other
             * places that have to paint back over it: DrawProfile carves the
             * avatar's corners with a literal 0x101013, and DrawHotkeyManager
             * hands the hero keycap theme::MODAL_BODY_BG as the colour it paints
             * outside its own rounded corners. Change it here alone and both
             * show the old colour as a visible notch.
             */
            drawList->AddRectFilled(outTopLeft, outBottomRight, Hex(0x101013),
                                    Scaled(panelRadius));
            drawList->AddRect(ImVec2(outTopLeft.x - 1, outTopLeft.y - 1),
                              ImVec2(outBottomRight.x + 1, outBottomRight.y + 1),
                              POPUP_RING, Scaled(panelRadius));
            drawList->AddRect(outTopLeft, outBottomRight, OUTLINE, Scaled(panelRadius));
            return true;
        }

        /**
         * Dialog title bar with a hand-drawn X.
         *
         * @return true on the click and nothing more: what closing means is the
         *         caller's business, and the hotkey manager reads it as "cancel
         *         the capture" while one is armed.
         */
        bool ModalHeader(ImVec2 topLeft, ImVec2 bottomRight, const char* caption)
        {
            ImDrawList*  drawList = ImGui::GetWindowDrawList();
            const float  headerHeight = Scaled(32.0f);
            const ImVec2 headerBottomRight(bottomRight.x, topLeft.y + headerHeight);

            /*
             * The modals ramp #1f1f26 to #141418 and carry no tint layer, unlike
             * the panel title bar. Rounded-capped rather than carved: outside
             * the arc is the translucent dim over unknown content, not a flat
             * colour.
             */
            VerticalGradient(drawList, topLeft, headerBottomRight, HEADER_TOP,
                             GROUP_HEADER_BOTTOM, Scaled(panelRadius),
                             ImDrawFlags_RoundCornersTop);
            drawList->AddLine(ImVec2(topLeft.x, headerBottomRight.y - 1),
                              ImVec2(bottomRight.x, headerBottomRight.y - 1), accent);

            ImFont* capsFont = Panel::GetFonts().groupHeader;
            drawList->AddText(capsFont, capsFont->FontSize,
                              ImVec2(topLeft.x + Scaled(10.0f),
                                     topLeft.y + (headerHeight - capsFont->FontSize) * 0.5f),
                              TEXT_DIALOG_TITLE, caption);

            const float  chipSize = Scaled(14.0f);
            const ImVec2 glyphTopLeft(bottomRight.x - Scaled(10.0f) - chipSize,
                                      topLeft.y + (headerHeight - chipSize) * 0.5f);
            const ImVec2 glyphBottomRight(glyphTopLeft.x + chipSize, glyphTopLeft.y + chipSize);
            ImGui::SetCursorScreenPos(glyphTopLeft);
            ImGui::InvisibleButton("##close", ImVec2(chipSize, chipSize));
            const bool clicked = ImGui::IsItemClicked();
            /* The reference gives the X no hover state. */
            const ImU32 glyphTint = TEXT_CLOSE;
            drawList->AddLine(ImVec2(glyphTopLeft.x + Scaled(3.0f), glyphTopLeft.y + Scaled(3.0f)),
                              ImVec2(glyphBottomRight.x - Scaled(3.0f),
                                     glyphBottomRight.y - Scaled(3.0f)),
                              glyphTint, Scaled(1.4f));
            drawList->AddLine(ImVec2(glyphBottomRight.x - Scaled(3.0f),
                                     glyphTopLeft.y + Scaled(3.0f)),
                              ImVec2(glyphTopLeft.x + Scaled(3.0f),
                                     glyphBottomRight.y - Scaled(3.0f)),
                              glyphTint, Scaled(1.4f));
            return clicked;
        }

        /** End, plus the PopStyleVar that pairs with BeginModal's padding push. */
        void EndModal()
        {
            ImGui::End();
            ImGui::PopStyleVar();
        }

        /**
         * A label on the left and a monospace value on the right, the pairing
         * the reference uses for every key/value row in all three modals.
         *
         * The value's y drops the smaller mono face by the difference in font
         * size so the two baselines meet; without that correction every value in
         * every dialog sits a few pixels above its own label.
         *
         * @param topLeft where the label starts, in absolute screen pixels
         *                already through Scaled()
         * @param width   the row's width, also absolute screen pixels, since the
         *                value is right-aligned against it
         */
        void DetailRow(ImDrawList* drawList, ImVec2 topLeft, float width, const char* key,
                       const char* value)
        {
            ImFont* monoFont = Panel::GetFonts().monospace;
            drawList->AddText(topLeft, TEXT_KEY, key);
            const float valueWidth =
                monoFont->CalcTextSizeA(monoFont->FontSize, FLT_MAX, 0.0f, value).x;
            drawList->AddText(monoFont, monoFont->FontSize,
                              ImVec2(topLeft.x + width - valueWidth,
                                     topLeft.y + ImGui::GetFontSize() - monoFont->FontSize),
                              TEXT_VALUE, value);
        }

        /**
         * Most configs the manager will show. Beyond this config::List drops
         * the oldest, so the newest MAX_LISTED_CONFIGS are always the ones on
         * screen and the list can never be written past.
         */
        constexpr int MAX_LISTED_CONFIGS = 64;

        /**
         * What is on disk, as of the last refresh, and never as of this frame.
         *
         * config::List opens the config directory and stats every file in it,
         * which is a filesystem round trip happening inside the frame the GPU
         * is waiting on. So it runs when the dialog opens and after anything
         * that changes what is on disk, and the rows in between are drawn from
         * this copy.
         *
         * File-local rather than Panel members because nothing outside the
         * config manager reads them, and keeping config::Entry out of menu.h
         * keeps config.h out of every file that includes menu.h.
         */
        config::Entry configList[MAX_LISTED_CONFIGS];
        int           configListCount = 0;


        /** Re-reads the config directory, newest first. */
        void RefreshConfigList()
        {
            configListCount = config::List(configList, MAX_LISTED_CONFIGS);
        }

        /**
         * Whether `text` holds `part`, ignoring case. An empty `part` is in
         * everything, which is what makes an empty search show every config.
         */
        bool ContainsNoCase(const char* text, const char* part)
        {
            const size_t length = std::strlen(part);
            for (; *text; ++text)
                if (_strnicmp(text, part, length) == 0)
                    return true;
            return length == 0;
        }

        /** Clamps to [low, high]. std::clamp would want <algorithm> for this. */
        float Clamp(float value, float low, float high)
        {
            return value < low ? low : (value > high ? high : value);
        }
    }

    void Panel::DrawConfigManager()
    {
        /*
         * The panel rect is rebuilt from position with the same floor
         * SetNextWindowPos applies, not read back with GetWindowPos: the popup
         * is a separate window, and half a pixel of disagreement leaves the dim
         * short of one panel edge as a bright seam.
         */
        const ImVec2 panelTopLeft(std::floor(position.x), std::floor(position.y));
        const ImVec2 panelBottomRight(panelTopLeft.x + Scaled(layout.windowWidth),
                                      panelTopLeft.y + Scaled(layout.windowHeight));

        constexpr int MAX_VISIBLE_ROWS = 6;
        const float pad = Scaled(8.0f), headerHeight = Scaled(34.0f), fieldHeight = Scaled(28.0f);
        const float rowHeight = Scaled(32.0f), rowGap = Scaled(2.0f), drawerHeight = Scaled(28.0f);
        const float iconSize = Scaled(22.0f), unit = Scaled(1.0f);
        ImFont*     monoFont = fonts.monospace;
        const float statusHeight = configStatus[0] != '\0' ? monoFont->FontSize + Scaled(8.0f) : 0.0f;

        /*
         * Which rows the search leaves and how tall they stand, worked out
         * before the window opens: the popup hangs by its bottom edge above
         * the Configs button and grows upward, so its size comes first.
         *
         * The list is not re-read anywhere below this point. Every action is
         * recorded and run after the rows are drawn, because a refresh in the
         * middle would leave `shown` indexing a list that has changed under it.
         */
        int   shown[MAX_LISTED_CONFIGS];
        int   shownCount    = 0;
        float contentHeight = 0.0f;
        for (int index = 0; index < configListCount; ++index)
        {
            if (!configNewOpen && !ContainsNoCase(configList[index].name, configFilter))
                continue;
            shown[shownCount++] = index;
            contentHeight += rowHeight + (_stricmp(configList[index].name, configMenuName) == 0 ? drawerHeight : 0.0f);
        }
        const float  tallest    = rowHeight * MAX_VISIBLE_ROWS + drawerHeight;
        const float  listHeight = Clamp(contentHeight, rowHeight, tallest);
        const ImVec2 size(Scaled(280.0f), headerHeight + fieldHeight + pad + listHeight + statusHeight + pad);
        const ImVec2 anchor(panelTopLeft.x + Scaled(16.0f),
                            panelBottomRight.y - Scaled(layout.footerHeight) - Scaled(6.0f));

        ImVec2 dialogTopLeft, dialogBottomRight;
        if (!BeginModal("##configs", panelTopLeft, panelBottomRight, size, dialogTopLeft, dialogBottomRight, &anchor))
            return;

        ImDrawList* drawList = ImGui::GetWindowDrawList();
        bool        refresh  = false;

        /*
         * The NEW field is dropped with the popup, and not merely hidden with
         * it. Draw pauses the autosave while it is open, so a field left
         * logically open behind a closed popup would hold every later change
         * off disk with nothing on screen to explain it.
         */
        const auto close = [this]() {
            activeModal   = MODAL_NONE;
            configNewOpen = false;
        };

        // a square hit area with a chip that fades in under the pointer; the caller draws the glyph over it
        const auto iconButton = [&](const char* id, ImVec2 centre, float& hover) {
            const ImVec2 topLeft(centre.x - iconSize * 0.5f, centre.y - iconSize * 0.5f);
            ImGui::SetCursorScreenPos(topLeft);
            ImGui::InvisibleButton(id, ImVec2(iconSize, iconSize));
            hover = HoverFade(ImGui::GetItemID(), ImGui::IsItemHovered());
            if (hover > 0.0f)
                drawList->AddRectFilled(topLeft, ImVec2(topLeft.x + iconSize, topLeft.y + iconSize),
                                        Mix(SELECTED_BG & 0x00FFFFFFu, SELECTED_BG, hover), Scaled(5.0f));
            return ImGui::IsItemClicked();
        };
        const auto at = [unit](ImVec2 centre, float x, float y) { return ImVec2(centre.x + x * unit, centre.y + y * unit); };

        /* Header: the title, then refresh and new on the right. */
        ImFont* capsFont = fonts.groupHeader;
        drawList->AddText(capsFont, capsFont->FontSize,
                          ImVec2(dialogTopLeft.x + Scaled(12.0f),
                                 std::floor(dialogTopLeft.y + (headerHeight - capsFont->FontSize) * 0.5f)),
                          TEXT_DIALOG_TITLE, "CONFIGS");

        float        hover = 0.0f;
        const ImVec2 plusCentre(dialogBottomRight.x - pad - iconSize * 0.5f, dialogTopLeft.y + headerHeight * 0.5f);
        if (iconButton("##new", plusCentre, hover))
        {
            configNewOpen        = true;
            configNewName[0]     = '\0';
            configStatus[0]      = '\0';
            configNewFocusFrames = 2;
        }
        ImU32 tint = Mix(TEXT_META, TEXT_TITLE, hover);
        drawList->AddLine(at(plusCentre, -4.5f, 0.0f), at(plusCentre, 4.5f, 0.0f), tint, unit * 1.4f);
        drawList->AddLine(at(plusCentre, 0.0f, -4.5f), at(plusCentre, 0.0f, 4.5f), tint, unit * 1.4f);

        const ImVec2 refreshCentre(plusCentre.x - iconSize - Scaled(2.0f), plusCentre.y);
        if (iconButton("##refresh", refreshCentre, hover))
        {
            refresh         = true;
            configStatus[0] = '\0';
        }
        {
            // most of a circle, with an arrowhead where it stops
            constexpr float ARC_START = 0.9f, ARC_END = 5.9f; // radians
            const float     radius = unit * 4.5f;
            tint = Mix(TEXT_META, TEXT_TITLE, hover);
            drawList->PathArcTo(refreshCentre, radius, ARC_START, ARC_END, 20);
            drawList->PathStroke(tint, 0, unit * 1.4f);
            const ImVec2 radial(std::cos(ARC_END), std::sin(ARC_END)), along(-radial.y, radial.x);
            const ImVec2 end(refreshCentre.x + radial.x * radius, refreshCentre.y + radial.y * radius);
            drawList->AddTriangleFilled(ImVec2(end.x + along.x * unit * 3.5f, end.y + along.y * unit * 3.5f),
                                        ImVec2(end.x + radial.x * unit * 2.6f, end.y + radial.y * unit * 2.6f),
                                        ImVec2(end.x - radial.x * unit * 2.6f, end.y - radial.y * unit * 2.6f), tint);
        }

        /*
         * One field under the header. It searches the list, and NEW borrows it
         * for the name: the name is typed where the search was, so the list
         * under it shows every config while a name is being chosen.
         */
        const ImVec2 fieldTopLeft(dialogTopLeft.x + pad, dialogTopLeft.y + headerHeight);
        const ImVec2 fieldBottomRight(dialogBottomRight.x - pad, fieldTopLeft.y + fieldHeight);
        FramedRect(drawList, fieldTopLeft, fieldBottomRight, SUNKEN_BG,
                   configNewOpen ? Mix(INPUT_RING, accent, 0.6f) : INPUT_RING);
        const ImVec2 fieldGlyph(fieldTopLeft.x + Scaled(14.0f), fieldTopLeft.y + fieldHeight * 0.5f);
        if (configNewOpen)
        {
            drawList->AddLine(at(fieldGlyph, -4.0f, 0.0f), at(fieldGlyph, 4.0f, 0.0f), accent, unit * 1.4f);
            drawList->AddLine(at(fieldGlyph, 0.0f, -4.0f), at(fieldGlyph, 0.0f, 4.0f), accent, unit * 1.4f);
        }
        else
            Magnifier(drawList, at(fieldGlyph, 1.0f, 1.0f), Scaled(4.0f), TEXT_META, Scaled(1.4f));

        ImGui::SetCursorScreenPos(ImVec2(fieldTopLeft.x + Scaled(26.0f),
                                         std::floor(fieldTopLeft.y + (fieldHeight - ImGui::GetFontSize()) * 0.5f)));
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, 0.0f));
        ImGui::PushStyleColor(ImGuiCol_FrameBg, 0);
        ImGui::PushStyleColor(ImGuiCol_Text, TEXT_STRONG);
        ImGui::SetNextItemWidth(fieldBottomRight.x - fieldTopLeft.x - Scaled(34.0f));
        if (configNewOpen)
        {
            /*
             * SetKeyboardFocusHere grants focus on the FOLLOWING frame, so the
             * request is repeated for a couple of frames rather than issued
             * once. Issued once, on the frame the field appears, the first
             * characters typed land nowhere. The same counter re-arms after a
             * rejected name below, since EnterReturnsTrue has deactivated the
             * field by then and the user is about to fix the name.
             */
            if (configNewFocusFrames > 0)
            {
                ImGui::SetKeyboardFocusHere();
                --configNewFocusFrames;
            }
            if (ImGui::InputTextWithHint("##newconfig", "Name, then Enter", configNewName, sizeof(configNewName),
                                         ImGuiInputTextFlags_EnterReturnsTrue))
            {
                /*
                 * Every refusal says which one it was. A create that silently
                 * does nothing reads as a broken button, and the two reasons a
                 * name is refused are things only the user can fix.
                 */
                if (configNewName[0] == '\0')
                    std::snprintf(configStatus, sizeof(configStatus), "name cannot be empty");
                else if (config::Exists(configNewName))
                    std::snprintf(configStatus, sizeof(configStatus), "\"%s\" already exists", configNewName);
                else if (!config::Save(configNewName))
                    std::snprintf(configStatus, sizeof(configStatus), "\"%s\" was refused as a name", configNewName);
                else
                {
                    refresh         = true;
                    configNewOpen   = false;
                    configStatus[0] = '\0';
                }
                if (configNewOpen)
                    configNewFocusFrames = 2;
            }
        }
        else
            ImGui::InputTextWithHint("##filter", "Search", configFilter, sizeof(configFilter));
        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar();

        /*
         * The scroll, resolved before a row is emitted.
         *
         * Hand-rolled rather than an ImGui child's own scrolling, because the
         * rows below are placed at absolute screen positions: a child scrolls by
         * moving its cursor, so rows put down with SetCursorScreenPos ignore the
         * offset entirely while the wheel still grows the child's ContentSize.
         * The hotkey manager's list uses the same hand-rolled offset.
         */
        const ImVec2 listTopLeft(dialogTopLeft.x + pad, fieldBottomRight.y + pad);
        const ImVec2 listBottomRight(dialogBottomRight.x - pad, listTopLeft.y + listHeight);
        const float  maxScroll = contentHeight > listHeight ? contentHeight - listHeight : 0.0f;
        if (ImGui::IsMouseHoveringRect(listTopLeft, listBottomRight))
            configScroll -= ImGui::GetIO().MouseWheel * rowHeight;
        configScroll = Clamp(configScroll, 0.0f, maxScroll);

        /*
         * What was clicked, and on which config, by NAME: the name is copied
         * out because it points into configList, which the refresh after the
         * action overwrites in place.
         */
        enum class Act { None, Primary, Menu, SaveHere, Delete };
        Act  act = Act::None;
        char actName[config::MAX_CONFIG_NAME] = "";
        const auto record = [&](Act what, const char* name) {
            act = what;
            std::snprintf(actName, sizeof(actName), "%s", name);
        };

        /*
         * Clips the drawing AND the hit testing. ImGui::PushClipRect narrows the
         * window's own clip rectangle, not merely the draw list's, so a row
         * scrolled past the top or bottom edge is culled by ItemAdd and cannot
         * be clicked through the popup.
         */
        ImGui::PushClipRect(listTopLeft, listBottomRight, true);
        ImFont* nameFont = fonts.body;
        float   rowY     = listTopLeft.y - configScroll;
        for (int slot = 0; slot < shownCount; ++slot)
        {
            const config::Entry& entry = configList[shown[slot]];
            const bool active = _stricmp(entry.name, configName) == 0; // the config the panel holds
            const bool opened = _stricmp(entry.name, configMenuName) == 0;

            const ImVec2 rowTopLeft(listTopLeft.x, rowY);
            const ImVec2 rowBottomRight(listBottomRight.x, rowY + rowHeight + (opened ? drawerHeight : 0.0f));
            rowY = rowBottomRight.y;
            if (rowBottomRight.y < listTopLeft.y || rowTopLeft.y > listBottomRight.y)
                continue;

            const ImVec2 faceBottomRight(rowBottomRight.x, rowBottomRight.y - rowGap);
            const float  lineMidY = rowTopLeft.y + (rowHeight - rowGap) * 0.5f;
            const ImVec2 moreCentre(rowBottomRight.x - Scaled(15.0f), lineMidY);
            const ImVec2 primaryCentre(moreCentre.x - Scaled(28.0f), lineMidY);

            /*
             * A click on the row only opens its drawer: loading replaces every
             * setting, so it takes a click on the load icon itself (save, on the
             * config in use). The row stops short of the two icon buttons, so
             * none of the three needs to win a click from another.
             */
            ImGui::PushID(shown[slot]);
            ImGui::SetCursorScreenPos(rowTopLeft);
            ImGui::InvisibleButton("##row", ImVec2(primaryCentre.x - iconSize * 0.5f - Scaled(2.0f) - rowTopLeft.x, rowHeight - rowGap));
            const float rowHover = HoverFade(ImGui::GetItemID(), ImGui::IsItemHovered());
            if (ImGui::IsItemClicked())
                record(Act::Menu, entry.name);

            if (active)
            {
                drawList->AddRectFilled(rowTopLeft, faceBottomRight, SELECTED_BG, Scaled(6.0f));
                drawList->AddRect(rowTopLeft, faceBottomRight, (accent & 0x00FFFFFFu) | 0x8C000000u, Scaled(6.0f));
            }
            else
                drawList->AddRectFilled(rowTopLeft, faceBottomRight,
                                        Mix(HoverBgFade(), HOVER_BG, opened ? 1.0f : rowHover), Scaled(6.0f));

            drawList->PushClipRect(rowTopLeft, ImVec2(primaryCentre.x - Scaled(12.0f), faceBottomRight.y), true);
            drawList->AddText(nameFont, nameFont->FontSize,
                              ImVec2(rowTopLeft.x + Scaled(10.0f), std::floor(lineMidY - nameFont->FontSize * 0.5f)),
                              active ? TEXT_TITLE : Mix(TEXT_LABEL, TEXT_TITLE, rowHover), entry.name);
            drawList->PopClipRect();

            if (iconButton("##primary", primaryCentre, hover))
                record(Act::Primary, entry.name);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip(active ? "Save" : "Load");
            tint = active ? accent : Mix(TEXT_META, TEXT_TITLE, hover);
            if (active)
            {
                // a floppy disk: body, shutter, label
                drawList->AddRect(at(primaryCentre, -5.0f, -5.0f), at(primaryCentre, 5.0f, 5.0f), tint, unit * 1.5f, 0, unit * 1.3f);
                drawList->AddRectFilled(at(primaryCentre, -2.5f, -5.0f), at(primaryCentre, 2.5f, -1.5f), tint);
                drawList->AddRect(at(primaryCentre, -3.0f, 1.5f), at(primaryCentre, 3.0f, 5.0f), tint, 0.0f, 0, unit * 1.3f);
            }
            else
            {
                // an arrow down into a tray
                drawList->AddLine(at(primaryCentre, 0.0f, -5.0f), at(primaryCentre, 0.0f, 2.0f), tint, unit * 1.4f);
                drawList->AddLine(at(primaryCentre, -3.5f, -1.5f), at(primaryCentre, 0.0f, 2.0f), tint, unit * 1.4f);
                drawList->AddLine(at(primaryCentre, 3.5f, -1.5f), at(primaryCentre, 0.0f, 2.0f), tint, unit * 1.4f);
                drawList->AddLine(at(primaryCentre, -5.0f, 5.0f), at(primaryCentre, 5.0f, 5.0f), tint, unit * 1.4f);
            }

            if (iconButton("##more", moreCentre, hover))
                record(Act::Menu, entry.name);
            tint = opened ? TEXT_TITLE : Mix(TEXT_META, TEXT_TITLE, hover);
            for (float x = -4.0f; x <= 4.0f; x += 4.0f)
                drawList->AddCircleFilled(at(moreCentre, x, 0.0f), unit * 1.3f, tint, 8);

            if (opened)
            {
                /* The drawer: when it was last written, and what else can be done with it. */
                const float drawerMidY = rowTopLeft.y + rowHeight - rowGap + drawerHeight * 0.5f - Scaled(2.0f);
                drawList->AddText(monoFont, monoFont->FontSize,
                                  ImVec2(rowTopLeft.x + Scaled(10.0f), std::floor(drawerMidY - monoFont->FontSize * 0.5f)),
                                  TEXT_META, entry.modified);

                const float chipHeight = Scaled(22.0f), deleteWidth = Scaled(66.0f), saveWidth = Scaled(56.0f);
                const float chipRight  = rowBottomRight.x - Scaled(6.0f);
                if (active)
                {
                    // nothing to offer: its save is the row itself, and the config in use is never deleted
                    const char* note      = "in use";
                    const float noteWidth = monoFont->CalcTextSizeA(monoFont->FontSize, FLT_MAX, 0.0f, note).x;
                    drawList->AddText(monoFont, monoFont->FontSize,
                                      ImVec2(chipRight - noteWidth, std::floor(drawerMidY - monoFont->FontSize * 0.5f)),
                                      accent, note);
                }
                else
                {
                    ImGui::SetCursorScreenPos(ImVec2(chipRight - deleteWidth, drawerMidY - chipHeight * 0.5f));
                    // "default" is the one config that always exists: no delete button on it
                    if (_stricmp(entry.name, "default") != 0
                        && DangerButton(configDeleteArmed ? "SURE?" : "DELETE", ImVec2(deleteWidth, chipHeight)))
                        record(Act::Delete, entry.name);
                    ImGui::SetCursorScreenPos(ImVec2(chipRight - deleteWidth - Scaled(4.0f) - saveWidth,
                                                     drawerMidY - chipHeight * 0.5f));
                    if (Button("SAVE", ImVec2(saveWidth, chipHeight)))
                        record(Act::SaveHere, entry.name);
                }
            }
            ImGui::PopID();
        }
        ImGui::PopClipRect();

        /* An empty directory is a normal state on a first run, not an error. */
        if (shownCount == 0)
            drawList->AddText(ImVec2(listTopLeft.x + Scaled(10.0f),
                                     std::floor(listTopLeft.y + (rowHeight - ImGui::GetFontSize()) * 0.5f)),
                              TEXT_DIM, configListCount == 0 ? "No configs yet" : "No match");

        /* Whatever the last action refused to do, under the list. */
        if (statusHeight > 0.0f)
            drawList->AddText(monoFont, monoFont->FontSize,
                              ImVec2(listTopLeft.x + Scaled(2.0f), listBottomRight.y + Scaled(5.0f)),
                              DANGER_TEXT, configStatus);

        if (act != Act::None)
        {
            const bool wasArmed = configDeleteArmed;
            configDeleteArmed   = act == Act::Delete && !wasArmed; // the first click arms it, anything else disarms
            const bool active   = _stricmp(actName, configName) == 0;

            if (act == Act::Menu)
            {
                if (_stricmp(configMenuName, actName) == 0)
                    configMenuName[0] = '\0';
                else
                    std::snprintf(configMenuName, sizeof(configMenuName), "%s", actName);
            }
            else if (act == Act::Primary && active)
            {
                if (SaveActiveConfig())
                {
                    refresh         = true; // the row's date
                    configStatus[0] = '\0';
                    char message[96];
                    std::snprintf(message, sizeof(message), "Config \"%s\" saved", configName);
                    hud::Toast(message);
                }
                else
                    std::snprintf(configStatus, sizeof(configStatus), "save failed");
            }
            else if (act == Act::Primary)
            {
                /*
                 * Flush first, against the OLD name, which is still the right
                 * one at this point. An edit made inside the three second
                 * countdown is still only in memory, and config::Load is about
                 * to overwrite every live setting: without this the edit is
                 * destroyed and never reaches any file.
                 *
                 * And the load is REFUSED when that flush is refused, because
                 * the flush only matters if it landed. Reported through
                 * configStatus like the two load failures below, so a load that
                 * does nothing is never mistaken for a dead row.
                 */
                const bool flushed = !configDirty || SaveActiveConfig();
                if (!flushed)
                {
                    std::snprintf(configStatus, sizeof(configStatus), "unsaved changes could not be written");
                }
                else
                {
                    /*
                     * The active name moves only on an Ok. On a NotFound or an
                     * Unreadable nothing was read and nothing was changed, so
                     * pointing configName at that config would leave the panel
                     * claiming to hold settings it never got, and the next
                     * autosave would write the settings still on screen over a
                     * file the user did not choose.
                     */
                    const config::LoadResult result = config::Load(actName);
                    if (result == config::LoadResult::Ok)
                    {
                        std::snprintf(configName, sizeof(configName), "%s", actName);
                        configStatus[0] = '\0';
                        if (FILE* file = std::fopen(ACTIVE_CONFIG_FILE, "w")) // remembered for the next inject (Init)
                        {
                            std::fprintf(file, "%s\n", configName);
                            std::fclose(file);
                        }

                        /*
                         * Deliberately NOT routed through OnChanged. A load is
                         * the one event that makes memory match the file, so it
                         * is the opposite of a change: arming the countdown here
                         * would write the live settings back over the config
                         * three seconds later, with the user having touched
                         * nothing.
                         */
                        configDirty     = false;
                        autosaveSeconds = 0.0f;
                        std::printf("[menu] config loaded\n");
                        char message[96];
                        std::snprintf(message, sizeof(message), "Config \"%s\" loaded", configName);
                        hud::Toast(message);
                    }
                    else
                    {
                        std::snprintf(configStatus, sizeof(configStatus), "%s",
                                      result == config::LoadResult::NotFound ? "no longer on disk" : "could not be read");
                        refresh = true;
                    }
                }
            }
            else if (act == Act::SaveHere)
            {
                /* Writes the LIVE settings into that name: "copy what is on screen into this config". */
                if (config::Save(actName))
                {
                    refresh         = true;
                    configStatus[0] = '\0';
                }
                else
                    std::snprintf(configStatus, sizeof(configStatus), "save failed");
            }
            else if (act == Act::Delete && wasArmed && _stricmp(actName, "default") == 0)
                std::snprintf(configStatus, sizeof(configStatus), "\"default\" can't be deleted");
            else if (act == Act::Delete && wasArmed)
            {
                /*
                 * The active config is refused, out loud. config::Remove would
                 * do it happily, and what it would leave behind is a panel
                 * holding settings with no file under them: the next autosave
                 * would recreate the config the user just asked to be rid of.
                 */
                if (active)
                    std::snprintf(configStatus, sizeof(configStatus), "\"%s\" is the active config", actName);
                else if (!config::Remove(actName))
                    std::snprintf(configStatus, sizeof(configStatus), "delete failed");
                else
                {
                    refresh           = true;
                    configStatus[0]   = '\0';
                    configMenuName[0] = '\0';
                }
            }
        }

        if (refresh)
            RefreshConfigList();

        /* Escape backs out of NEW first, leaving the list alone, and closes the popup otherwise. */
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false))
        {
            if (configNewOpen)
            {
                configNewOpen   = false;
                configStatus[0] = '\0';
            }
            else
                close();
        }

        /*
         * Clicking outside the popup dismisses it. Tested against the popup
         * rect rather than by hover, because the dim is not an item and has
         * nothing to hover.
         */
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::IsAnyItemHovered())
        {
            const ImVec2 mouse = ImGui::GetIO().MousePos;
            if (mouse.x < dialogTopLeft.x || mouse.x > dialogBottomRight.x ||
                mouse.y < dialogTopLeft.y || mouse.y > dialogBottomRight.y)
                close();
        }

        EndModal();
    }

    void Panel::DrawHotkeyManager()
    {
        /* Floored from position for the same reason as in DrawConfigManager. */
        const ImVec2 panelTopLeft(std::floor(position.x), std::floor(position.y));
        const ImVec2 panelBottomRight(panelTopLeft.x + Scaled(layout.windowWidth),
                                      panelTopLeft.y + Scaled(layout.windowHeight));

        ImVec2 dialogTopLeft, dialogBottomRight;
        if (!BeginModal("##binds", panelTopLeft, panelBottomRight,
                        ImVec2(Scaled(520.0f), Scaled(322.0f)), dialogTopLeft, dialogBottomRight))
            return;

        ImDrawList* drawList = ImGui::GetWindowDrawList();

        /*
         * While a capture is armed the X and the outside-click swallow into
         * cancelling it, never into closing the dialog: the Escape that backs
         * out of a capture must not take the window with it.
         */
        const bool capturing = hotkeys::IsCapturing();
        if (ModalHeader(dialogTopLeft, dialogBottomRight, "KEYBINDS"))
        {
            if (capturing) hotkeys::CancelCapture();
            else           activeModal = MODAL_NONE;
        }

        const float    headerHeight = Scaled(32.0f);
        const float    listWidth    = Scaled(200.0f);
        const float    footerHeight = Scaled(26.0f);
        const ImVec2   listTopLeft(dialogTopLeft.x, dialogTopLeft.y + headerHeight);
        const ImVec2   listBottomRight(dialogTopLeft.x + listWidth,
                                       dialogBottomRight.y - footerHeight);
        /*
         * ConflictMask rescans the whole table from scratch, so it is taken once
         * here and indexed with 1u << i for the row loop and again for the
         * footer tally. Called per row it would run an O(n^2) scan on top of the
         * one hotkeys::Keycap already makes for each cap. The mask being 32 bits
         * is also what pins the "%d of 32 bound" wording below to hotkeys'
         * HOTKEY_CAPACITY: raise that past 32 and the shift overflows while the
         * footer starts lying.
         */
        const unsigned conflicts   = hotkeys::ConflictMask();
        const int      hotkeyCount = hotkeys::Count();

        drawList->AddRectFilled(listTopLeft, ImVec2(listBottomRight.x, dialogBottomRight.y),
                                LIST_WELL_BG, Scaled(panelRadius),
                                ImDrawFlags_RoundCornersBottomLeft);
        drawList->AddLine(ImVec2(listBottomRight.x, listTopLeft.y),
                          ImVec2(listBottomRight.x, dialogBottomRight.y), OUTLINE);
        drawList->AddLine(ImVec2(listBottomRight.x - 1, listTopLeft.y),
                          ImVec2(listBottomRight.x - 1, dialogBottomRight.y), CARD_RING);

        ImFont*     monoFont = fonts.monospace;
        ImFont*     boldFont = fonts.tabLabel;
        ImFont*     capsFont = fonts.groupHeader;
        const float rowHeight = ImGui::GetFontSize() + monoFont->FontSize + Scaled(14.0f);

        /*
         * The selection is held as selectedHotkeyControl, a pointer to the
         * CONTROL, and never as an index: hotkeys::Remove compacts the table by
         * moving the tail entry into the hole, so a stored index quietly
         * repoints at a different hotkey and no clamp can catch it.
         *
         * Resolved to an index once, here, and not re-resolved afterwards. A row
         * click below writes selectedHotkeyControl, and re-resolving mid-loop
         * would flip the highlight halfway down the list for a frame.
         */
        int selectedRow = -1;
        for (int i = 0; i < hotkeyCount; ++i)
            if (const Hotkey* hotkey = hotkeys::At(i))
                if (hotkey->control == selectedHotkeyControl)
                    selectedRow = i;
        if (selectedRow < 0 && hotkeyCount > 0)
        {
            selectedRow = 0;
            selectedHotkeyControl = hotkeys::At(0)->control;
        }

        if (hotkeyCount == 0)
        {
            drawList->AddText(capsFont, capsFont->FontSize,
                              ImVec2(listTopLeft.x + Scaled(10.0f), listTopLeft.y + Scaled(12.0f)),
                              TEXT_FAINT, "NOTHING BOUND");
        }
        else
        {
            /*
             * The scroll, hand-rolled exactly as in DrawConfigManager and for
             * the same reason: the rows are placed at absolute screen positions,
             * so a child's own scrolling would never move them. The child below
             * only clips, and its own wheel handling is switched off so the two
             * never fight over the same notch.
             */
            const float listHeight    = listBottomRight.y - listTopLeft.y;
            const float contentHeight = rowHeight * hotkeyCount;
            const float maxScroll     = contentHeight > listHeight ? contentHeight - listHeight : 0.0f;
            if (ImGui::IsMouseHoveringRect(listTopLeft, listBottomRight))
                hotkeyScroll -= ImGui::GetIO().MouseWheel * rowHeight;
            hotkeyScroll = Clamp(hotkeyScroll, 0.0f, maxScroll);

            /*
             * A child, not a PushClipRect: a clip rect clips drawing only, so
             * rows past the bottom edge would stay clickable and a stray click
             * would select a hotkey nobody can see.
             */
            ImGui::SetCursorScreenPos(listTopLeft);
            ImGui::BeginChild("##bindrows",
                              ImVec2(listWidth, listHeight), false,
                              ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar |
                                  ImGuiWindowFlags_NoScrollWithMouse);
            ImDrawList* rowDrawList = ImGui::GetWindowDrawList();

            for (int i = 0; i < hotkeyCount; ++i)
            {
                const Hotkey* hotkey = hotkeys::At(i);
                if (!hotkey || !hotkey->control)
                    continue;

                /*
                 * Absolute screen space, off the list's own origin, shifted by
                 * hotkeyScroll. Rows wholly outside the list are skipped rather
                 * than submitted under the clip.
                 */
                const ImVec2 rowTopLeft(listTopLeft.x, listTopLeft.y + rowHeight * i - hotkeyScroll);
                const ImVec2 rowBottomRight(rowTopLeft.x + Scaled(193.0f),
                                            rowTopLeft.y + rowHeight);
                if (rowBottomRight.y < listTopLeft.y || rowTopLeft.y > listBottomRight.y)
                    continue;

                ImGui::SetCursorScreenPos(rowTopLeft);
                ImGui::PushID(i);
                /*
                 * The row button covers the cap submitted further down, and an
                 * ordinary item refuses to yield to anything submitted after
                 * it: without this the caps never take hover and never become
                 * active, so every one of them is dead to the mouse and the
                 * list is the one place a bind cannot be re-captured.
                 */
                ImGui::SetNextItemAllowOverlap();
                ImGui::InvisibleButton("##row",
                                       ImVec2(rowBottomRight.x - rowTopLeft.x, rowHeight));
                const float hoverAmount =
                    HoverFade(ImGui::GetItemID(), ImGui::IsItemHovered());
                if (ImGui::IsItemClicked())
                    selectedHotkeyControl = hotkey->control;

                const bool isSelected = (selectedRow == i);
                if (isSelected)
                {
                    rowDrawList->AddRectFilled(rowTopLeft, rowBottomRight, SELECTED_BG);
                    rowDrawList->AddRectFilled(
                        rowTopLeft, ImVec2(rowTopLeft.x + Scaled(3.0f), rowBottomRight.y), accent);
                }
                else
                {
                    rowDrawList->AddRectFilled(rowTopLeft, rowBottomRight,
                                               Mix(HoverBgFade(), HOVER_BG, hoverAmount));
                }

                /*
                 * A translucent ramp rather than Tinted: Tinted returns an
                 * opaque blend and would have to know whether it sits over
                 * SELECTED_BG, HOVER_BG or bare LIST_WELL_BG. Alpha composites
                 * over all three identically.
                 */
                if (hotkey->pressGlow > 0.01f)
                {
                    const ImU32 litColor = (accent & 0x00FFFFFFu) |
                                           (static_cast<unsigned>(56.0f * hotkey->pressGlow) << 24);
                    const ImU32 fadedColor = accent & 0x00FFFFFFu;
                    rowDrawList->AddRectFilledMultiColor(
                        ImVec2(rowTopLeft.x + Scaled(3.0f), rowTopLeft.y), rowBottomRight,
                        litColor, fadedColor, fadedColor, litColor);
                }

                /* Fixed cap width: a variable one leaves the column ragged. */
                const ImVec2 capTopLeft(rowBottomRight.x - Scaled(10.0f) - Scaled(52.0f),
                                        std::floor(rowTopLeft.y + Scaled(10.5f)));
                const ImVec2 capBottomRight(capTopLeft.x + Scaled(52.0f),
                                            capTopLeft.y + Scaled(16.0f));
                hotkeys::Keycap("##cap", hotkey->control, capTopLeft, capBottomRight, false);

                /*
                 * Popped here, AFTER the cap, not straight after the row
                 * button. Every cap is submitted under the literal id "##cap",
                 * so outside this scope all of them hash to one single id: they
                 * share hover and active state, and ImGui sees the same item
                 * declared several times in a frame. Inside the row's scope the
                 * id is mixed with i and each cap gets its own.
                 */
                ImGui::PopID();

                rowDrawList->AddText(boldFont, boldFont->FontSize,
                                     ImVec2(rowTopLeft.x + Scaled(10.0f),
                                            rowTopLeft.y + Scaled(7.0f)),
                                     (isSelected || hotkey->engaged) ? TEXT_ROW_SELECTED
                                                                     : TEXT_GROUP,
                                     hotkey->control->label,
                                     nullptr, 0.0f,
                                     nullptr);

                char meta[80];
                char valueText[48];
                hotkeys::DescribeValue(*hotkey, valueText, sizeof(valueText));
                std::snprintf(meta, sizeof(meta), "%s - set %s",
                              hotkey->mode == HotkeyMode::Hold ? "hold" : "toggle", valueText);
                rowDrawList->AddText(monoFont, monoFont->FontSize,
                                     ImVec2(rowTopLeft.x + Scaled(10.0f),
                                            rowTopLeft.y + Scaled(7.0f) + ImGui::GetFontSize() +
                                                Scaled(2.0f)),
                                     (conflicts & (1u << i)) ? DANGER_TEXT : TEXT_ROW_META, meta);

                rowDrawList->AddLine(ImVec2(rowTopLeft.x, rowBottomRight.y),
                                     ImVec2(rowBottomRight.x, rowBottomRight.y), ROW_RULE);
            }
            ImGui::EndChild();
        }

        /* ---- list footer ---- */
        const ImVec2 footerTopLeft(dialogTopLeft.x, dialogBottomRight.y - footerHeight);
        const ImVec2 footerBottomRight(listBottomRight.x, dialogBottomRight.y);
        VerticalGradient(drawList, footerTopLeft, footerBottomRight, FOOTER_TOP, FOOTER_BOTTOM,
                         Scaled(panelRadius), ImDrawFlags_RoundCornersBottomLeft);
        drawList->AddLine(footerTopLeft, ImVec2(footerBottomRight.x, footerTopLeft.y), OUTLINE);

        char tally[32];
        std::snprintf(tally, sizeof(tally), "%d of 32 bound", hotkeyCount);
        drawList->AddText(monoFont, monoFont->FontSize,
                          ImVec2(footerTopLeft.x + Scaled(10.0f),
                                 footerTopLeft.y + (footerHeight - monoFont->FontSize) * 0.5f),
                          TEXT_META, tally);

        if (conflicts)
        {
            int clashes = 0;
            for (int i = 0; i < hotkeyCount; ++i)
                if (conflicts & (1u << i)) ++clashes;
            char warn[32];
            std::snprintf(warn, sizeof(warn), "%d conflict", clashes);
            const float warnWidth =
                monoFont->CalcTextSizeA(monoFont->FontSize, FLT_MAX, 0.0f, warn).x;
            drawList->AddText(monoFont, monoFont->FontSize,
                              ImVec2(footerBottomRight.x - Scaled(10.0f) - warnWidth,
                                     footerTopLeft.y +
                                         (footerHeight - monoFont->FontSize) * 0.5f),
                              DANGER_TEXT, warn);
        }

        /* ---- detail pane ---- */
        const float detailX     = dialogTopLeft.x + Scaled(214.0f);
        const float detailWidth = Scaled(292.0f);
        float       detailY     = dialogTopLeft.y + Scaled(46.0f);

        const Hotkey* picked = (selectedRow >= 0) ? hotkeys::At(selectedRow) : nullptr;
        if (!picked || !picked->control)
        {
            const ImVec2 emptyCapTopLeft(detailX, dialogTopLeft.y + Scaled(101.0f));
            const ImVec2 emptyCapBottomRight(emptyCapTopLeft.x + Scaled(92.0f),
                                             emptyCapTopLeft.y + Scaled(44.0f));
            FramedRect(drawList, emptyCapTopLeft, emptyCapBottomRight, SUNKEN_BG, SUNKEN_RING,
                       Scaled(cardRadius));
            const ImVec2 dashSize = capsFont->CalcTextSizeA(capsFont->FontSize, FLT_MAX, 0.0f, "-");
            drawList->AddText(capsFont, capsFont->FontSize,
                              ImVec2((emptyCapTopLeft.x + emptyCapBottomRight.x - dashSize.x) * 0.5f,
                                     (emptyCapTopLeft.y + emptyCapBottomRight.y - dashSize.y) * 0.5f),
                              TEXT_FAINT, "-");
            drawList->AddText(monoFont, monoFont->FontSize,
                              ImVec2(detailX, emptyCapBottomRight.y + Scaled(14.0f)),
                              TEXT_ROW_META, "Right-click any control to bind it.");
            EndModal();
            return;
        }

        const Control& control = *picked->control;

        ImFont* titleFont = fonts.title;
        drawList->AddText(titleFont, titleFont->FontSize * 0.85f, ImVec2(detailX, detailY),
                          TEXT_TITLE, control.label);
        detailY = dialogTopLeft.y + Scaled(66.0f);

        /*
         * Where the control lives, walked from the same tables the search uses:
         * a hotkey is no use if you cannot find the control it drives.
         */
        int categoryCount = 0;
        const Category* categories = Categories(categoryCount);
        char trail[128] = "";
        for (int categoryIndex = 0; categoryIndex < categoryCount && trail[0] == 0; ++categoryIndex)
            for (int tabSlot = 0;
                 tabSlot < categories[categoryIndex].tabCount && trail[0] == 0; ++tabSlot)
                for (int groupIndex = 0;
                     groupIndex < categories[categoryIndex].tabs[tabSlot].groupCount && trail[0] == 0;
                     ++groupIndex)
                    for (int controlIndex = 0;
                         controlIndex <
                         categories[categoryIndex].tabs[tabSlot].groups[groupIndex].controlCount;
                         ++controlIndex)
                        if (&categories[categoryIndex].tabs[tabSlot].groups[groupIndex]
                                 .controls[controlIndex] == &control)
                        {
                            std::snprintf(trail, sizeof(trail), "%s / %s / %s",
                                          categories[categoryIndex].name,
                                          categories[categoryIndex].tabs[tabSlot].name,
                                          categories[categoryIndex].tabs[tabSlot]
                                              .groups[groupIndex].title);
                            break;
                        }
        drawList->AddText(monoFont, monoFont->FontSize, ImVec2(detailX, detailY), TEXT_DIM, trail);

        detailY = dialogTopLeft.y + Scaled(89.0f);
        drawList->AddLine(ImVec2(detailX, detailY), ImVec2(detailX + detailWidth, detailY),
                          DETAIL_RULE);

        /*
         * ---- hero cap and right column ----
         *
         * MODAL_BODY_BG is handed to the cap as the colour it paints back over
         * its own bottom corners with, so it has to stay the dialog body colour
         * that BeginModal fills.
         */
        const float heroY = dialogTopLeft.y + Scaled(101.0f);
        hotkeys::Keycap("##hero", &control, ImVec2(detailX, heroY),
                        ImVec2(detailX + Scaled(92.0f), heroY + Scaled(44.0f)), true);

        const float columnX     = detailX + Scaled(104.0f);
        const float columnWidth = Scaled(188.0f);
        const float labelWidth  = Scaled(46.0f);

        drawList->AddText(
            ImVec2(columnX, heroY + (Scaled(22.0f) - ImGui::GetFontSize()) * 0.5f), TEXT_LABEL,
            "Mode");
        hotkeys::ModeChips(&control, ImVec2(columnX + labelWidth, heroY),
                           ImVec2(columnX + columnWidth, heroY + Scaled(22.0f)));

        /*
         * Everything except a Colour and an Action. Both halves are here on
         * purpose: this test is a MIRROR of the row gate in DrawContent that
         * decides what may be bound at all, and the two are meant to be read
         * side by side. A slider used to be excluded here too, so its bind
         * could be neither seen nor aimed from the manager.
         *
         * The Action half is unreachable today. The DrawContent gate refuses a
         * button before OpenEditor is ever called, so nothing can put one in
         * the hotkey table and no row in this pane can name one. Do not delete
         * it as dead: it is the half that keeps the mirror complete, and a
         * mirror that has quietly stopped matching its original is worse than
         * no mirror. Should an Action ever reach this pane, the term is also
         * what stops ValuePicker being handed a control whose value is null.
         */
        const bool hasValue = (control.type != ControlType::Color &&
                               control.type != ControlType::Action);
        if (hasValue)
        {
            const float valueY = heroY + Scaled(25.0f);
            drawList->AddText(
                ImVec2(columnX, valueY + (Scaled(22.0f) - ImGui::GetFontSize()) * 0.5f),
                TEXT_LABEL, "Set to");
            hotkeys::ValuePicker(&control, ImVec2(columnX + labelWidth, valueY),
                                 ImVec2(columnX + columnWidth, valueY + Scaled(22.0f)));
        }

        /* ---- caption ---- */
        const char* caption = "click the cap to rebind";
        ImU32       captionTint = TEXT_DIM;
        if (hotkeys::CapturingControl() == &control)
        {
            caption = "press any key  -  esc cancels";
            captionTint = accent;
        }
        else if (picked->engaged)
        {
            caption = (picked->mode == HotkeyMode::Hold) ? "held" : "latched";
            captionTint = accent;
        }
        drawList->AddText(monoFont, monoFont->FontSize,
                          ImVec2(detailX, dialogTopLeft.y + Scaled(154.0f)), captionTint, caption);

        detailY = dialogTopLeft.y + Scaled(174.0f);
        drawList->AddLine(ImVec2(detailX, detailY), ImVec2(detailX + detailWidth, detailY),
                          DETAIL_RULE);

        char liveValue[48];
        hotkeys::DescribeCurrentValue(control, liveValue, sizeof(liveValue));
        DetailRow(drawList, ImVec2(detailX, dialogTopLeft.y + Scaled(184.0f)), detailWidth,
                  "Right now", liveValue);
        DetailRow(drawList, ImVec2(detailX, dialogTopLeft.y + Scaled(202.0f)), detailWidth,
                  "On release",
                  picked->mode == HotkeyMode::Hold ? "restores previous"
                                                   : "stays until pressed again");

        /*
         * The one fact no other surface can show, and the reason this dialog is
         * 520 wide rather than a popup.
         */
        if (const Control* partner = hotkeys::ConflictPartner(selectedRow))
        {
            const float conflictY = dialogTopLeft.y + Scaled(220.0f);
            drawList->AddText(ImVec2(detailX, conflictY), TEXT_KEY, "Conflict");
            char clash[96];
            std::snprintf(clash, sizeof(clash), "also bound: %s", partner->label);
            const float clashWidth =
                monoFont->CalcTextSizeA(monoFont->FontSize, FLT_MAX, 0.0f, clash).x;
            drawList->AddText(monoFont, monoFont->FontSize,
                              ImVec2(detailX + detailWidth - clashWidth,
                                     conflictY + ImGui::GetFontSize() - monoFont->FontSize),
                              DANGER_TEXT, clash);
        }

        /*
         * ---- actions ----
         *
         * Everything past this point may only touch `control`, which is a
         * reference into the static defs tables. `picked` points into the
         * hotkey table and is good for this frame only: the moment Remove runs
         * it names a different control, or a slot past the live count.
         */
        const float buttonY = dialogBottomRight.y - Scaled(14.0f) - Scaled(26.0f);
        ImGui::SetCursorScreenPos(ImVec2(detailX, buttonY));
        if (DangerButton("REMOVE", ImVec2(Scaled(78.0f), Scaled(26.0f))))
        {
            hotkeys::Remove(&control);
            OnChanged(control.id);
            const Hotkey* next = hotkeys::At(selectedRow > 0 ? selectedRow - 1 : 0);
            selectedHotkeyControl = next ? next->control : nullptr;
        }

        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::IsAnyItemHovered())
        {
            const ImVec2 mouse = ImGui::GetIO().MousePos;
            if (mouse.x < dialogTopLeft.x || mouse.x > dialogBottomRight.x ||
                mouse.y < dialogTopLeft.y || mouse.y > dialogBottomRight.y)
            {
                if (hotkeys::IsCapturing()) hotkeys::CancelCapture();
                else                    activeModal = MODAL_NONE;
            }
        }

        EndModal();
    }
    void Panel::DrawProfile()
    {
        /* Floored from position for the same reason as in DrawConfigManager. */
        const ImVec2 panelTopLeft(std::floor(position.x), std::floor(position.y));
        const ImVec2 panelBottomRight(panelTopLeft.x + Scaled(layout.windowWidth),
                                      panelTopLeft.y + Scaled(layout.windowHeight));

        ImVec2 dialogTopLeft, dialogBottomRight;
        if (!BeginModal("##profile", panelTopLeft, panelBottomRight,
                        ImVec2(Scaled(390.0f), Scaled(300.0f)), dialogTopLeft, dialogBottomRight))
            return;

        ImDrawList* drawList = ImGui::GetWindowDrawList();
        if (ModalHeader(dialogTopLeft, dialogBottomRight, "PROFILE"))
            activeModal = MODAL_NONE;

        ImFont* monoFont  = fonts.monospace;
        ImFont* titleFont = fonts.title;
        ImFont* capsFont  = fonts.groupHeader;

        const float padding   = Scaled(15.0f);
        const float bodyX     = dialogTopLeft.x + padding;
        const float bodyWidth = dialogBottomRight.x - dialogTopLeft.x - padding * 2.0f;
        float       cursorY   = dialogTopLeft.y + Scaled(32.0f) + padding;

        /* Avatar, name, badge. */
        const ImVec2 avatarTopLeft(bodyX, cursorY);
        const ImVec2 avatarBottomRight(bodyX + Scaled(54.0f), cursorY + Scaled(54.0f));
        /*
         * linear-gradient(135deg,#31313a,#141419). On a square rect, setting the
         * off-axis corners to the midpoint makes bilinear interpolation exactly
         * a 135 degree ramp.
         */
        drawList->AddRectFilledMultiColor(avatarTopLeft, avatarBottomRight, Hex(0x31313A),
                                          Hex(0x23232A), Hex(0x141419), Hex(0x23232A));
        FramedRect(drawList, avatarTopLeft, avatarBottomRight, 0, BUTTON_RING,
                   Scaled(panelRadius));
        /*
         * The carve colour has to be whatever BeginModal filled the dialog body
         * with, or the four corners show as notches of the wrong grey.
         */
        CarveCorners(drawList, avatarTopLeft, avatarBottomRight, Scaled(panelRadius),
                     Hex(0x101013));
        const ImVec2 avatarTextSize =
            monoFont->CalcTextSizeA(monoFont->FontSize, FLT_MAX, 0.0f, "AVATAR");
        drawList->AddText(monoFont, monoFont->FontSize,
                          ImVec2((avatarTopLeft.x + avatarBottomRight.x - avatarTextSize.x) * 0.5f,
                                 (avatarTopLeft.y + avatarBottomRight.y - avatarTextSize.y) * 0.5f),
                          TEXT_DIM, "AVATAR");

        const float infoX = avatarBottomRight.x + Scaled(12.0f);
        drawList->AddText(titleFont, titleFont->FontSize,
                          ImVec2(infoX, cursorY + Scaled(2.0f)), TEXT_TITLE, brandUser);
        drawList->AddText(monoFont, monoFont->FontSize,
                          ImVec2(infoX, cursorY + Scaled(2.0f) + titleFont->FontSize + Scaled(6.0f)),
                          TEXT_DIM, "uid 84213 | joined mar 2024");

        const ImVec2 badgeTopLeft(infoX, avatarBottomRight.y - Scaled(15.0f));
        const ImVec2 badgeBottomRight(badgeTopLeft.x + Scaled(62.0f),
                                      badgeTopLeft.y + Scaled(15.0f));
        drawList->AddRectFilled(badgeTopLeft, badgeBottomRight, accent);
        drawList->AddRect(badgeTopLeft, badgeBottomRight, OUTLINE);
        const ImVec2 badgeTextSize =
            capsFont->CalcTextSizeA(capsFont->FontSize, FLT_MAX, 0.0f, "PREMIUM");
        drawList->AddText(capsFont, capsFont->FontSize,
                          ImVec2((badgeTopLeft.x + badgeBottomRight.x - badgeTextSize.x) * 0.5f,
                                 (badgeTopLeft.y + badgeBottomRight.y - badgeTextSize.y) * 0.5f),
                          TEXT_ON_ACCENT, "PREMIUM");

        /* Stats. */
        cursorY = avatarBottomRight.y + padding;
        const float cellWidth = (bodyWidth - Scaled(6.0f) * 3.0f) / 4.0f;
        const float cellHeight = Scaled(44.0f);
        for (int statIndex = 0; statIndex < IM_ARRAYSIZE(DEMO_STATS); ++statIndex)
        {
            const ImVec2 cellTopLeft(bodyX + (cellWidth + Scaled(6.0f)) * statIndex, cursorY);
            const ImVec2 cellBottomRight(cellTopLeft.x + cellWidth, cursorY + cellHeight);
            FramedRect(drawList, cellTopLeft, cellBottomRight, Hex(0x0D0D10), CARD_RING);
            drawList->AddText(monoFont, monoFont->FontSize * 1.3f,
                              ImVec2(cellTopLeft.x + Scaled(8.0f), cellTopLeft.y + Scaled(8.0f)),
                              TEXT_STAT, DEMO_STATS[statIndex].value);
            drawList->AddText(capsFont, capsFont->FontSize,
                              ImVec2(cellTopLeft.x + Scaled(8.0f),
                                     cellBottomRight.y - Scaled(14.0f)),
                              TEXT_META, DEMO_STATS[statIndex].label);
        }

        /* Account details. */
        cursorY += cellHeight + Scaled(12.0f);
        const float cardHeight = Scaled(74.0f);
        FramedRect(drawList, ImVec2(bodyX, cursorY),
                   ImVec2(bodyX + bodyWidth, cursorY + cardHeight), Hex(0x0D0D10), CARD_RING);
        float rowY = cursorY + Scaled(11.0f);
        DetailRow(drawList, ImVec2(bodyX + Scaled(11.0f), rowY), bodyWidth - Scaled(22.0f),
                  "Subscription", "214 days left");
        rowY += ImGui::GetFontSize() + Scaled(8.0f);
        DetailRow(drawList, ImVec2(bodyX + Scaled(11.0f), rowY), bodyWidth - Scaled(22.0f),
                  "HWID", "4F2A-91C7-BE03-77D1");
        rowY += ImGui::GetFontSize() + Scaled(8.0f);
        DetailRow(drawList, ImVec2(bodyX + Scaled(11.0f), rowY), bodyWidth - Scaled(22.0f),
                  "Last login", "today 19:04 | de");

        /* Actions. */
        cursorY += cardHeight + Scaled(12.0f);
        const float buttonWidth = (bodyWidth - Scaled(5.0f)) * 0.5f;
        ImGui::SetCursorScreenPos(ImVec2(bodyX, cursorY));
        if (Button("RESET HWID", ImVec2(buttonWidth, Scaled(26.0f))))
            OnChanged("reset hwid");
        ImGui::SetCursorScreenPos(ImVec2(bodyX + buttonWidth + Scaled(5.0f), cursorY));
        if (DangerButton("LOG OUT", ImVec2(buttonWidth, Scaled(26.0f))))
            OnChanged("log out");

        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::IsAnyItemHovered())
        {
            const ImVec2 mouse = ImGui::GetIO().MousePos;
            if (mouse.x < dialogTopLeft.x || mouse.x > dialogBottomRight.x ||
                mouse.y < dialogTopLeft.y || mouse.y > dialogBottomRight.y)
                activeModal = MODAL_NONE;
        }

        EndModal();
    }

    void Panel::DrawSidebar(float height)
    {
        ImDrawList*  drawList = ImGui::GetWindowDrawList();
        const ImVec2 windowTopLeft = ImGui::GetWindowPos();
        const float  sidebarWidth = Scaled(layout.sidebarWidth);
        const ImVec2 sidebarTopLeft = ImVec2(windowTopLeft.x,
                                             windowTopLeft.y + Scaled(layout.headerHeight));
        const ImVec2 sidebarBottomRight = ImVec2(sidebarTopLeft.x + sidebarWidth,
                                                 sidebarTopLeft.y + height);

        /* linear-gradient(180deg, tintCard, transparent 55%) over #111114. */
        drawList->AddRectFilled(sidebarTopLeft, sidebarBottomRight, SIDEBAR_BG);
        drawList->AddLine(ImVec2(sidebarBottomRight.x - 1, sidebarTopLeft.y),
                          ImVec2(sidebarBottomRight.x - 1, sidebarBottomRight.y), RULE);

        int categoryCount = 0;
        const Category* categories = Categories(categoryCount);
        const float inset      = Scaled(12.0f);
        const float tileHeight = Scaled(32.0f); // 11 tabs end above the footer
        const float tileGap    = Scaled(3.0f);
        const float iconSize   = Scaled(TAB_ICON_SIZE);
        const float pillRadius = Scaled(tabPillRadius);
        ImFont*     labelFont  = fonts.tabLabel;
        float       y          = sidebarTopLeft.y + Scaled(6.0f);
        int         flatTabIndex = 0;

        for (int categoryIndex = 0; categoryIndex < categoryCount; ++categoryIndex)
        {
            // the group's name in small capitals above its tabs
            {
                char caption[32];
                std::snprintf(caption, sizeof(caption), "%s", categories[categoryIndex].name);
                for (char* c = caption; *c; ++c)
                    *c = static_cast<char>(std::toupper(static_cast<unsigned char>(*c)));
                ImFont* captionFont = fonts.groupHeader;
                y += Scaled(10.0f);
                drawList->AddText(captionFont, captionFont->FontSize, ImVec2(sidebarTopLeft.x + inset + Scaled(13.0f), y),
                                  TEXT_DIM, caption);
                y += captionFont->FontSize + Scaled(6.0f);
            }
            for (int tabSlot = 0; tabSlot < categories[categoryIndex].tabCount;
                 ++tabSlot, ++flatTabIndex, y += tileHeight + tileGap)
            {
                const Tab&   tab = categories[categoryIndex].tabs[tabSlot];
                const ImVec2 tileTopLeft = ImVec2(sidebarTopLeft.x + inset, y);
                const ImVec2 tileBottomRight = ImVec2(sidebarBottomRight.x - inset, y + tileHeight);

                ImGui::SetCursorScreenPos(tileTopLeft);
                ImGui::PushID(flatTabIndex);
                ImGui::InvisibleButton("##tab", ImVec2(tileBottomRight.x - tileTopLeft.x, tileHeight));
                if (ImGui::IsItemClicked())
                {
                    pendingTabIndex = flatTabIndex;
                    OnChanged(tab.name);
                }
                const float hoverAmount =
                    HoverFade(ImGui::GetItemID(), ImGui::IsItemHovered());
                ImGui::PopID();

                const bool selected = (tabIndex == flatTabIndex);
                if (selected)
                {
                    drawList->AddRectFilled(tileTopLeft, tileBottomRight, SELECTED_BG, pillRadius);
                }
                else if (hoverAmount > 0.0f)
                {
                    drawList->AddRectFilled(tileTopLeft, tileBottomRight,
                                            Mix(SIDEBAR_BG, HOVER_BG, hoverAmount), pillRadius);
                }

                const ImU32 tint = selected ? TEXT_TAB_ACTIVE
                                            : Mix(TEXT_TAB_INACTIVE, TEXT_TAB_HOVER, hoverAmount);
                const ImU32 iconTint = (tint & 0x00FFFFFFu) |
                                       (static_cast<unsigned>(255.0f * iconOpacity) << 24);
                const float iconLeft = tileTopLeft.x + Scaled(13.0f);
                DrawTabIcon(drawList, tab.icon, ImVec2(iconLeft, y + (tileHeight - iconSize) * 0.5f), iconSize,
                            selected ? accent : iconTint);
                drawList->AddText(labelFont, labelFont->FontSize,
                                  ImVec2(std::floor(iconLeft + iconSize + Scaled(13.0f)),
                                         std::floor(y + (tileHeight - labelFont->FontSize) * 0.5f)),
                                  tint, tab.name);
            }
        }
    }

    void Panel::DrawContent()
    {
        // a new page starts at its top: the scroll offset used to carry over from the page before
        static int shownTab = -1;
        if (shownTab != tabIndex)
        {
            shownTab = tabIndex;
            ImGui::SetScrollY(0.0f);
        }
        float highlightRowY = -1.0f;

        int tabCount = 0;
        const Tab* tabs = Tabs(tabCount);
        /*
         * A table-consistency guard, not a runtime repair. tabIndex indexes the
         * flat tabs[] array in defs.cpp, but every value it can take is counted
         * out by DrawSidebar walking the categories[] slices, and those slices
         * are hand-maintained offsets and counts that nothing derives from
         * tabs[] and nothing asserts about. Widen a slice past the end of
         * tabs[] and the sidebar hands out a flat index the array does not
         * have, and the read below is out of bounds: C++ does not check, so
         * release simply renders whatever memory follows the table.
         *
         * It cannot fire while the two agree, and today they do. It is not a
         * repair because the assignment does not stick: tabIndex is overwritten
         * from pendingTabIndex at the top of every frame, so a pendingTabIndex
         * that went out of range comes back next frame and this runs again.
         * DrawSidebar has already compared tabIndex == flatTabIndex by then, so
         * the symptom is a sidebar with no row lit while the content renders
         * tab 0, which is the point: the mismatch stays visible rather than
         * being silently papered over.
         */
        if (tabIndex < 0 || tabIndex >= tabCount)
            tabIndex = 0;
        const Tab& tab = tabs[tabIndex];

        /*
         * Playerlist and Scripts get a dedicated pane above a single column;
         * every other tab is a two-column grid.
         */
        const bool hasFixturePane = IsScriptsTab(tab) || IsPlayerListTab(tab);

        // a tab with a pane keeps its right side for it: the cards run down one column on the left and scroll, and
        // the pane, placed from the window and not the cursor, stays where it is
        constexpr float PANE_WIDTH = 250.0f;
        const float paneReserve = tab.pane ? Scaled(PANE_WIDTH) + Scaled(layout.padding) : 0.0f;
        if (tab.pane)
        {
            const float  right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
            const ImVec2 window = ImGui::GetWindowPos();
            tab.pane(ImGui::GetWindowDrawList(), ImVec2(right - Scaled(PANE_WIDTH), window.y),
                     ImVec2(right, window.y + ImGui::GetWindowSize().y));
        }

        if (IsScriptsTab(tab))
            DrawScriptDirectory();

        if (IsPlayerListTab(tab))
        {
            DrawPlayerList();
            ImGui::SameLine(0.0f, Scaled(layout.padding));
            ImGui::BeginChild("##plbody", ImVec2(0.0f, 0.0f));

            /*
             * Selected player heading, as in the reference: name in the UI face,
             * identity in the monospace face beside it.
             */
            ImDrawList*  drawList = ImGui::GetWindowDrawList();
            const Player& player = DEMO_PLAYERS[playerIndex];
            const ImVec2 headingPos = ImGui::GetCursorScreenPos();
            drawList->AddText(fonts.tabLabel, fonts.tabLabel->FontSize, headingPos, TEXT_TITLE, player.name);

            char identity[64];
            std::snprintf(identity, sizeof(identity), "%s - %d ms - steam_0:1:4821%d",
                          player.team, player.ping, playerIndex);
            const float nameWidth =
                fonts.tabLabel->CalcTextSizeA(fonts.tabLabel->FontSize, FLT_MAX, 0.0f, player.name).x;
            drawList->AddText(fonts.monospace, fonts.monospace->FontSize,
                              ImVec2(headingPos.x + nameWidth + Scaled(8.0f),
                                     headingPos.y + fonts.tabLabel->FontSize - fonts.monospace->FontSize),
                              TEXT_DIM, identity);

            ImGui::Dummy(ImVec2(0.0f, fonts.tabLabel->FontSize + Scaled(6.0f)));
        }

        /*
         * Groups are dealt round-robin across the columns, as the reference
         * does, so a column is filled by striding rather than by splitting.
         */
        // a page picker, a dropdown other cards on the page are keyed on (anti-aim's condition), is drawn as tabs
        // across the top instead of a row in a card. The weapon type keeps its icon grid.
        const Control* picker = nullptr;
        for (int g = 0; g < tab.groupCount && !picker; ++g)
            for (int c = 0; c < tab.groups[g].controlCount && !picker; ++c)
            {
                const Control& candidate = tab.groups[g].controls[c];
                if (candidate.type != ControlType::Dropdown || std::strcmp(candidate.id, "weaponType") == 0)
                    continue;
                for (int h = 0; h < tab.groupCount; ++h)
                    if (tab.groups[h].selector == candidate.value)
                        picker = &candidate;
            }
        if (picker && !hasFixturePane)
            DrawPageTabs(tab, *picker, paneReserve);

        const int columns = hasFixturePane || tab.pane ? 1 : 2;
        BeginGrid(columns, paneReserve);
        for (int column = 0; column < columns; ++column)
        {
            if (column > 0)
                NextGridColumn();

            /* Hidden cards (another weapon type) take no column slot. */
            int visibleIndex = -1;
            for (int groupIndex = 0; groupIndex < tab.groupCount; ++groupIndex)
            {
            const Group& group = tab.groups[groupIndex];
            if (group.selector && *group.selector != group.selectorValue)
                continue;
            if (group.selector2 && *group.selector2 != group.selectorValue2)
                continue;
            const int groupColumn = group.column >= 0 ? group.column % columns : ++visibleIndex % columns;
            if (groupColumn != column)
                continue;
            if (group.controlCount == 1 && &group.controls[0] == picker)
                continue; // the picker's own card, now the tabs above
            BeginCard(group.title);
            bool firstRow = true;
            for (int controlIndex = 0; controlIndex < group.controlCount; ++controlIndex)
            {
                /*
                 * A const reference, which borrows the table entry rather than
                 * copying it: free to pass around and impossible to modify
                 * through. Control::value below is a void*, C++ for "an address
                 * with its type erased", and Control::type is the only record of
                 * what actually sits there. The switch is what Java would write
                 * as an Object field plus instanceof, except nothing here
                 * verifies the pairing: a wrong static_cast reinterprets the
                 * bytes and compiles without complaint.
                 */
                const Control& control = group.controls[controlIndex];
                if (&control == picker || control.inlined)
                    continue; // an inlined colour was drawn on the toggle's row above
                if ((control.hideWhenOn && *control.hideWhenOn) || (control.hideWhenOff && !*control.hideWhenOff)
                    || (control.hideWhenZero && *control.hideWhenZero == 0))
                    continue; // does nothing with the setting it depends on as it is

                /*
                 * The row's screen rect, captured before the widget and closed
                 * after it. Three things downstream need it and none of them can
                 * ask the widget: the right-click hotkey gate, the bound-row
                 * marker and the search highlight.
                 */
                const ImVec2 rowTopLeft = ImGui::GetCursorScreenPos();
                const float  rowWidth   = ImGui::CalcItemWidth();

                // a hairline between rows, edge to edge across the card, centred in the row gap
                if (!firstRow)
                {
                    const float pad = Scaled(layout.groupPadding);
                    const float y   = std::floor(rowTopLeft.y - Scaled(layout.controlGap) * 0.5f);
                    ImGui::GetWindowDrawList()->AddLine(ImVec2(rowTopLeft.x - pad, y),
                                                        ImVec2(rowTopLeft.x + rowWidth + pad, y), ROW_RULE);
                }

                firstRow = false;
                bool changed = false;
                switch (control.type)
                {
                case ControlType::Toggle:
                    // the colour that belongs to this toggle sits left of its switch. The toggle's click area is the
                    // whole row, and of two items under the mouse ImGui gives it to the LAST one submitted: the toggle
                    // goes first and lets the swatch after it take the mouse (clicking the swatch flipped the toggle)
                    if (controlIndex + 1 < group.controlCount && group.controls[controlIndex + 1].inlined)
                        ImGui::SetNextItemAllowOverlap();
                    changed = Checkbox(control.label, static_cast<bool*>(control.value));
                    if (controlIndex + 1 < group.controlCount && group.controls[controlIndex + 1].inlined)
                    {
                        const Control& swatch = group.controls[controlIndex + 1];
                        const ImVec2 swatchTopRight(rowTopLeft.x + rowWidth - Scaled(TOGGLE_TRACK_WIDTH + 8.0f), rowTopLeft.y);
                        const ImVec2 after = ImGui::GetCursorScreenPos();
                        if (ColorSwatch(swatch.label, static_cast<ColorValue*>(swatch.value), swatch.extras,
                                        swatch.extrasCount, &swatchTopRight))
                            OnChanged(swatch.id);
                        ImGui::SetCursorScreenPos(after); // the swatch sits inside the row: the next row starts under it
                    }
                    break;
                case ControlType::SliderInt:
                    changed = Slider(control.label, static_cast<int*>(control.value),
                                            static_cast<int>(control.minValue),
                                            static_cast<int>(control.maxValue),
                                            control.unit);
                    break;
                case ControlType::SliderFloat:
                    changed = Slider(control.label, static_cast<float*>(control.value),
                                              control.minValue, control.maxValue, control.decimals,
                                              control.unit, control.dial);
                    break;
                case ControlType::Dropdown:
                    if (std::strcmp(control.id, "weaponType") == 0)
                    {
                        // one weapon icon font glyph per WEAPON_TYPE_OPTIONS entry in defs.cpp, same order
                        constexpr char WEAPON_TYPE_GLYPHS[] = "jDAWZaYPfe";
                        changed = Dropdown(control.label, static_cast<int*>(control.value),
                                           control.options, control.optionCount, WEAPON_TYPE_GLYPHS);
                        break;
                    }
                    changed = Dropdown(control.label, static_cast<int*>(control.value),
                                        control.options, control.optionCount);
                    break;
                case ControlType::MultiSelect:
                    changed = MultiSelect(control.label, static_cast<int*>(control.value),
                                              control.options, control.optionCount);
                    break;
                case ControlType::Color:
                    changed = ColorSwatch(control.label, static_cast<ColorValue*>(control.value),
                                          control.extras, control.extrasCount);
                    break;
                case ControlType::Text:
                    changed = TextBox(control.label, static_cast<char*>(control.value),
                                      control.capacity);
                    break;
                case ControlType::Action:
                    /*
                     * The one case with no static_cast in it, because there is
                     * nothing to cast: an Action's `value` is null by design,
                     * and every branch above would dereference it. What runs is
                     * Control::action instead, and it is called through its own
                     * field for the reason defs.h gives, that a function
                     * pointer laundered through a void* is not a round trip the
                     * standard promises.
                     *
                     * Full width, so it reads as a button belonging to the card
                     * rather than as a value sitting in a row's right-hand
                     * column. rowWidth is the card's inner width, the same
                     * number PushItemWidth handed every control above, so this
                     * lines up with their tracks without measuring anything of
                     * its own. A zero height leaves Chrome to measure it, which
                     * is what keeps the button the same 24 tall as the footer's.
                     *
                     * Button and not DangerButton. Red is what this tree spends
                     * on REMOVE and on Delete, actions that destroy something
                     * there is no other copy of; this one rewrites nine style
                     * numbers the user can wind straight back by hand, and
                     * touches no config, script or bind. A standing red bar at
                     * the foot of the Style tab would be a warning about
                     * nothing, and would spend the colour that has to still
                     * mean danger three tabs later.
                     *
                     * Button() is on the LEFT of the && so it is submitted on
                     * every frame whatever `action` holds: short-circuiting
                     * would skip the draw call and the row would be blank. The
                     * null test is not decoration either, since `action`
                     * defaults to nullptr, so an Action brace-initialised by
                     * hand rather than through MakeAction arrives here with
                     * nothing to call, and a call through a null function
                     * pointer takes the process down.
                     */
                    // an Action that carries rows is a row that opens them in a panel (defs.cpp MakePanel)
                    if (control.extras)
                    {
                        const char* changedId = nullptr;
                        if (PanelRow(control.label, control.extras, control.extrasCount, &changedId) && changedId)
                            OnChanged(changedId);
                        break;
                    }
                    if (control.disabledWhenOff && !*control.disabledWhenOff)
                    {
                        // drawn, then dimmed under a veil of the card's colour, and its click ignored
                        Button(control.label, ImVec2(rowWidth, 0.0f));
                        ImGui::GetWindowDrawList()->AddRectFilled(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(),
                                                                  (CARD_BG & 0x00FFFFFFu) | (160u << 24), Scaled(buttonRadius));
                        break;
                    }
                    if (Button(control.label, ImVec2(rowWidth, 0.0f)) && control.action)
                    {
                        control.action();
                        /*
                         * Routed through OnChanged like every value control, or
                         * the reset would show on screen and never reach the
                         * .cfg: the autosave is armed by that call and by
                         * nothing else, so the extreme combination this button
                         * exists to escape would come back on the next launch.
                         */
                        changed = true;
                    }
                    break;
                }
                // an (i) mark after the label: hovering it explains what the control is for
                if (control.info)
                {
                    const float  radius = Scaled(6.5f);
                    ImVec2 centre(std::floor(rowTopLeft.x + ImGui::CalcTextSize(control.label).x + Scaled(8.0f) + radius),
                                  std::floor(rowTopLeft.y + Scaled(layout.rowHeight) * 0.5f));
                    if (control.type == ControlType::Action && !control.extras)
                    {
                        // a button's label is centred in it, in the button font: the mark follows it, on the button's middle
                        ImFont* font = Panel::GetFonts().tabLabel;
                        const float label = font->CalcTextSizeA(font->FontSize, FLT_MAX, 0.0f, control.label).x;
                        centre = ImVec2(std::floor(rowTopLeft.x + (rowWidth + label) * 0.5f + Scaled(8.0f) + radius),
                                        std::floor((ImGui::GetItemRectMin().y + ImGui::GetItemRectMax().y) * 0.5f));
                    }
                    const ImVec2 reach(radius + Scaled(3.0f), radius + Scaled(3.0f));
                    const bool hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)
                        && ImGui::IsMouseHoveringRect(ImVec2(centre.x - reach.x, centre.y - reach.y),
                                                      ImVec2(centre.x + reach.x, centre.y + reach.y));
                    const ImU32 ink = hovered ? accent : TEXT_DIM;
                    ImDrawList* drawList = ImGui::GetWindowDrawList();
                    drawList->AddCircle(centre, radius, ink, 24, Scaled(1.2f));
                    // the letter, drawn: a dot over a stem, so it stays centred at any font or scale
                    drawList->AddCircleFilled(ImVec2(centre.x, centre.y - radius * 0.46f), Scaled(1.1f), ink, 8);
                    drawList->AddLine(ImVec2(centre.x, centre.y - radius * 0.12f), ImVec2(centre.x, centre.y + radius * 0.56f),
                                      ink, Scaled(1.6f));

                    if (hovered)
                    {
                        const float  pad  = Scaled(10.0f);
                        const float  wrap = Scaled(280.0f);
                        const ImVec2 size = ImGui::CalcTextSize(control.info, nullptr, false, wrap);
                        const ImVec2 screen = ImGui::GetIO().DisplaySize;
                        ImVec2 boxMin(centre.x + radius + Scaled(8.0f), centre.y + radius + Scaled(6.0f));
                        if (boxMin.x + size.x + pad * 2.0f > screen.x)
                            boxMin.x = screen.x - size.x - pad * 2.0f;
                        if (boxMin.y + size.y + pad * 2.0f > screen.y)
                            boxMin.y = centre.y - radius - Scaled(6.0f) - size.y - pad * 2.0f;
                        const ImVec2 boxMax(boxMin.x + size.x + pad * 2.0f, boxMin.y + size.y + pad * 2.0f);
                        // over everything, cards and scroll clip included
                        ImDrawList* top = ImGui::GetForegroundDrawList();
                        top->AddRectFilled(boxMin, boxMax, POPUP_BG, Scaled(6.0f));
                        top->AddRect(boxMin, boxMax, POPUP_RING, Scaled(6.0f));
                        top->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(boxMin.x + pad, boxMin.y + pad), TEXT_ON,
                                     control.info, nullptr, wrap);
                    }
                }

                // every row ends one full gap above the next, so the hairline sits clear of it: a toggle
                // leaves that gap itself, the other controls stop right at their bottom edge
                {
                    const float gap      = Scaled(layout.controlGap);
                    const float itemEdge = ImGui::GetItemRectMax().y;
                    const float cursorY  = ImGui::GetCursorScreenPos().y;
                    if (cursorY < itemEdge + gap)
                        ImGui::SetCursorScreenPos(ImVec2(rowTopLeft.x, (cursorY > itemEdge ? cursorY : itemEdge) + gap));
                }

                if (changed)
                    OnChanged(control.id);

                const ImVec2 rowBottomRight(rowTopLeft.x + rowWidth,
                                            ImGui::GetCursorScreenPos().y);

                /*
                 * Right-click anywhere on the row opens its hotkey editor.
                 * Hit-tested against the rect rather than the widgets: a row is
                 * several ImGui items, and the ones that swallow left-clicks
                 * would swallow this too, leaving most of the row dead.
                 *
                 * Colour rows are excluded because a Hotkey carries a single
                 * float and cannot express a ColorValue. hotkeys.h points at
                 * this test as the place that gate lives.
                 *
                 * Action rows are excluded for the harder version of the same
                 * reason. A Colour at least has a value the editor could aim
                 * at; a button has none, and a hotkey works only by reading a
                 * control's value and writing another one back. Let one
                 * through and hotkeys::ReadValue falls into its `default`
                 * branch, which dereferences control.value as an int, and an
                 * Action's value is null: the right-click crashes the process
                 * rather than opening anything.
                 */
                /*
                 * Gated on the window being the hovered one as well, because
                 * neither test below knows about stacking: IsMouseHoveringRect
                 * compares screen coordinates and IsMouseClicked reports a
                 * button edge, so both stay true for a row lying UNDER a modal
                 * or a popup. Without this, right-clicking anywhere over the
                 * config manager opens the bind editor for whichever row is
                 * hidden beneath that spot. ChildWindows because these rows
                 * live inside the content child, not in the panel window
                 * itself, and the bare flag would never match.
                 */
                if (control.type != ControlType::Color &&
                    control.type != ControlType::Action &&
                    control.type != ControlType::Text &&
                    !control.transient && // configs don't keep them, so neither could a bind
                    ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows |
                                       ImGuiHoveredFlags_NoPopupHierarchy) &&
                    ImGui::IsMouseHoveringRect(rowTopLeft, rowBottomRight) &&
                    ImGui::IsMouseClicked(ImGuiMouseButton_Right))
                {
                    hotkeys::OpenEditor(&control);
                }

                /*
                 * A bound row wears a marker down its left edge, lit while the
                 * hotkey is engaged, so the panel shows what a key is doing
                 * without the overview being open.
                 */
                if (const Hotkey* hotkey = hotkeys::Find(&control))
                {
                    const float markerWidth = Scaled(2.0f);
                    ImGui::GetWindowDrawList()->AddRectFilled(
                        ImVec2(rowTopLeft.x - Scaled(layout.groupPadding) + Scaled(1.0f),
                               rowTopLeft.y),
                        ImVec2(rowTopLeft.x - Scaled(layout.groupPadding) + Scaled(1.0f) +
                                   markerWidth,
                               rowBottomRight.y),
                        hotkey->engaged ? accent : Tinted(TEXT_FAINT, 0.45f));
                }

                /*
                 * Fades out, so the eye is led to the row without it becoming
                 * permanent furniture.
                 */
                if (&control == highlightedControl && highlightSecondsLeft > 0.0f)
                {
                    highlightRowY = rowTopLeft.y;
                    const float fade = highlightSecondsLeft / HIGHLIGHT_SECONDS;
                    const unsigned alpha = static_cast<unsigned>(220.0f * fade);
                    ImGui::GetWindowDrawList()->AddRect(
                        ImVec2(rowTopLeft.x - Scaled(4.0f), rowTopLeft.y - Scaled(2.0f)),
                        ImVec2(rowTopLeft.x + rowWidth + Scaled(4.0f),
                               ImGui::GetCursorScreenPos().y - Scaled(1.0f)),
                        (accent & 0x00FFFFFFu) | (alpha << 24), 2.0f);
                }
            }
            EndCard();
            }
        }
        EndGrid();

        if (tab.body)
            tab.body();

        // a search jump brings its row into view, a third of the way down the page (the columns don't scroll
        // themselves, so this is the page's own scroll)
        if (scrollToHighlightFrames > 0)
        {
            --scrollToHighlightFrames;
            if (highlightRowY >= 0.0f)
                ImGui::SetScrollY(ImGui::GetScrollY() + (highlightRowY - ImGui::GetWindowPos().y) - ImGui::GetWindowHeight() * 0.3f);
        }

        if (IsPlayerListTab(tab))
            ImGui::EndChild();
    }

    void Panel::DrawPageTabs(const Tab& tab, const Control& picker, float reservedRight)
    {
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        int* value = static_cast<int*>(picker.value);
        const ImVec2 topLeft = ImGui::GetCursorScreenPos();
        const float width  = ImGui::GetContentRegionAvail().x - Scaled(layout.padding) - reservedRight;
        const float height = Scaled(32.0f), inner = Scaled(3.0f);
        const ImVec2 bottomRight(topLeft.x + width, topLeft.y + height);
        drawList->AddRectFilled(topLeft, bottomRight, SUNKEN_BG, Scaled(cardRadius));
        drawList->AddRect(topLeft, bottomRight, BUTTON_RING, Scaled(cardRadius));

        const int   count   = picker.optionCount;
        const float segment = (width - inner * 2.0f) / static_cast<float>(count > 0 ? count : 1);
        ImFont*     font    = fonts.body;
        for (int option = 0; option < count; ++option)
        {
            const ImVec2 cellTopLeft(std::floor(topLeft.x + inner + segment * option), topLeft.y + inner);
            const ImVec2 cellBottomRight(std::floor(topLeft.x + inner + segment * (option + 1)), bottomRight.y - inner);
            ImGui::SetCursorScreenPos(cellTopLeft);
            ImGui::PushID(option);
            ImGui::InvisibleButton("##pagetab", ImVec2(cellBottomRight.x - cellTopLeft.x, cellBottomRight.y - cellTopLeft.y));
            const bool clicked = ImGui::IsItemClicked();
            const float hover = HoverFade(ImGui::GetItemID(), ImGui::IsItemHovered());
            ImGui::PopID();
            if (clicked && *value != option)
            {
                *value = option;
                OnChanged(picker.id);
            }

            const bool selected = *value == option;
            const float cellRadius = Scaled(cardRadius) - inner > 0.0f ? Scaled(cardRadius) - inner : 0.0f;
            if (selected)
            {
                drawList->AddRectFilled(cellTopLeft, cellBottomRight, SELECTED_BG, cellRadius);
                drawList->AddRect(cellTopLeft, cellBottomRight, (accent & 0x00FFFFFFu) | 0x5A000000u, cellRadius);
            }
            else if (hover > 0.0f)
                drawList->AddRectFilled(cellTopLeft, cellBottomRight, Mix(SUNKEN_BG, HOVER_BG, hover), cellRadius);

            // a dot before the name when that option's cards use their own settings (an Override toggle first)
            bool own = false;
            for (int g = 0; g < tab.groupCount; ++g)
            {
                const Group& group = tab.groups[g];
                if (group.selector != picker.value || group.selectorValue != option || group.controlCount == 0)
                    continue;
                const Control& first = group.controls[0];
                const size_t idLength = std::strlen(first.id);
                if (first.type == ControlType::Toggle && idLength >= 8 && std::strcmp(first.id + idLength - 8, "Override") == 0)
                    own = *static_cast<bool*>(first.value);
            }

            const char* name = picker.options[option];
            const float textWidth = font->CalcTextSizeA(font->FontSize, FLT_MAX, 0.0f, name).x;
            const float dotSpace  = own ? Scaled(10.0f) : 0.0f;
            const float textX = std::floor((cellTopLeft.x + cellBottomRight.x - textWidth - dotSpace) * 0.5f + dotSpace);
            const float midY  = (cellTopLeft.y + cellBottomRight.y) * 0.5f;
            if (own)
                drawList->AddCircleFilled(ImVec2(textX - Scaled(7.0f), midY), Scaled(2.5f), accent, 12);
            drawList->AddText(font, font->FontSize, ImVec2(textX, std::floor(midY - font->FontSize * 0.5f)),
                              selected ? TEXT_TITLE : Mix(TEXT_DIM, TEXT_LABEL, hover), name);
        }
        ImGui::SetCursorScreenPos(ImVec2(topLeft.x, bottomRight.y + Scaled(layout.padding)));
        ImGui::Dummy(ImVec2(0.0f, 0.0f));
    }

    void Panel::DrawScriptDirectory()
    {
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        ImFont*     monoFont = fonts.monospace;
        ImFont*     capsFont = fonts.groupHeader;

        const float  width = ImGui::GetContentRegionAvail().x;
        const float  rowHeight = monoFont->FontSize + Scaled(10.0f);
        const float  headerHeight = Scaled(layout.groupHeaderHeight);
        const ImVec2 cardTopLeft = ImGui::GetCursorScreenPos();
        const float  cardHeight = headerHeight + rowHeight * IM_ARRAYSIZE(demoScripts) +
                                  Scaled(34.0f);
        const ImVec2 cardBottomRight = ImVec2(cardTopLeft.x + width, cardTopLeft.y + cardHeight);

        FramedRect(drawList, cardTopLeft, cardBottomRight, CARD_BG, CARD_RING);
        TintWashDiagonal(drawList, cardTopLeft, cardBottomRight, 0.045f, 0.60f);
        VerticalGradient(drawList, cardTopLeft,
                         ImVec2(cardBottomRight.x, cardTopLeft.y + headerHeight),
                         GROUP_HEADER_TOP, GROUP_HEADER_BOTTOM, Scaled(cardRadius), ImDrawFlags_RoundCornersTop);
        TintWash(drawList, cardTopLeft, ImVec2(cardBottomRight.x, cardTopLeft.y + headerHeight),
                 0.11f, 1.0f, false, Scaled(cardRadius), ImDrawFlags_RoundCornersTop);
        drawList->AddLine(ImVec2(cardTopLeft.x, cardTopLeft.y + headerHeight),
                          ImVec2(cardBottomRight.x, cardTopLeft.y + headerHeight), OUTLINE);
        drawList->AddRectFilled(
            ImVec2(cardTopLeft.x + Scaled(8.0f),
                   cardTopLeft.y + (headerHeight - Scaled(5.0f)) * 0.5f),
            ImVec2(cardTopLeft.x + Scaled(13.0f),
                   cardTopLeft.y + (headerHeight + Scaled(5.0f)) * 0.5f), accent);
        drawList->AddText(capsFont, capsFont->FontSize,
                          ImVec2(cardTopLeft.x + Scaled(19.0f),
                                 cardTopLeft.y + (headerHeight - capsFont->FontSize) * 0.5f),
                          TEXT_GROUP, "DIRECTORY");
        drawList->AddText(monoFont, monoFont->FontSize,
                          ImVec2(cardTopLeft.x + Scaled(90.0f),
                                 cardTopLeft.y + (headerHeight - monoFont->FontSize) * 0.5f),
                          TEXT_DIM, "/vintage/scripts");

        float y = cardTopLeft.y + headerHeight;
        for (int rowIndex = 0; rowIndex < IM_ARRAYSIZE(demoScripts); ++rowIndex)
        {
            const ImVec2 rowTopLeft = ImVec2(cardTopLeft.x + 1, y);
            const ImVec2 rowBottomRight = ImVec2(cardBottomRight.x - 1, y + rowHeight);

            ImGui::SetCursorScreenPos(rowTopLeft);
            ImGui::PushID(rowIndex);
            ImGui::InvisibleButton("##file",
                                   ImVec2(rowBottomRight.x - rowTopLeft.x, rowHeight));
            if (ImGui::IsItemClicked())
                pendingScriptIndex = rowIndex;
            const float hoverAmount = HoverFade(ImGui::GetItemID(), ImGui::IsItemHovered());
            ImGui::PopID();

            const bool selected = (scriptIndex == rowIndex);
            if (selected)
            {
                drawList->AddRectFilled(rowTopLeft, rowBottomRight, SELECTED_BG);
                drawList->AddRectFilled(rowTopLeft,
                                        ImVec2(rowTopLeft.x + Scaled(2.0f), rowBottomRight.y),
                                        accent);
            }
            else
            {
                drawList->AddRectFilled(rowTopLeft, rowBottomRight,
                                        Mix(HoverBgFade(), HOVER_BG, hoverAmount));
            }

            drawList->AddRectFilled(
                ImVec2(rowTopLeft.x + Scaled(9.0f), y + (rowHeight - Scaled(5.0f)) * 0.5f),
                ImVec2(rowTopLeft.x + Scaled(14.0f), y + (rowHeight + Scaled(5.0f)) * 0.5f),
                demoScripts[rowIndex].loaded ? accent : TEXT_FAINT);
            drawList->AddText(monoFont, monoFont->FontSize,
                              ImVec2(rowTopLeft.x + Scaled(22.0f),
                                     y + (rowHeight - monoFont->FontSize) * 0.5f),
                              selected ? TEXT_ROW_SELECTED : TEXT_GROUP,
                              demoScripts[rowIndex].name);

            /*
             * Both trailing columns are right-aligned off the same edge, so a
             * long file size can never run into the state label.
             */
            const char* state = demoScripts[rowIndex].loaded ? "LOADED" : "IDLE";
            const float stateWidth =
                capsFont->CalcTextSizeA(capsFont->FontSize, FLT_MAX, 0.0f, state).x;
            const float stateX = rowBottomRight.x - Scaled(9.0f) - stateWidth;
            drawList->AddText(capsFont, capsFont->FontSize,
                              ImVec2(stateX, y + (rowHeight - capsFont->FontSize) * 0.5f),
                              TEXT_META, state);

            const float metaWidth = monoFont->CalcTextSizeA(monoFont->FontSize, FLT_MAX, 0.0f,
                                                            demoScripts[rowIndex].meta).x;
            drawList->AddText(monoFont, monoFont->FontSize,
                              ImVec2(stateX - Scaled(12.0f) - metaWidth,
                                     y + (rowHeight - monoFont->FontSize) * 0.5f),
                              TEXT_ROW_META, demoScripts[rowIndex].meta);
            drawList->AddLine(ImVec2(rowTopLeft.x, rowBottomRight.y),
                              ImVec2(rowBottomRight.x, rowBottomRight.y), Hex(0x17171C));
            y += rowHeight;
        }

        /* Action row. */
        const float buttonHeight = Scaled(24.0f);
        const float buttonY      = y + (Scaled(34.0f) - buttonHeight) * 0.5f;
        drawList->AddText(monoFont, monoFont->FontSize,
                          ImVec2(cardTopLeft.x + Scaled(9.0f),
                                 buttonY + (buttonHeight - monoFont->FontSize) * 0.5f),
                          TEXT_SCRIPT_NAME, demoScripts[scriptIndex].name);

        ImGui::SetCursorScreenPos(
            ImVec2(cardBottomRight.x - Scaled(9.0f) - Scaled(76.0f), buttonY));
        if (AccentButton(demoScripts[scriptIndex].loaded ? "UNLOAD" : "LOAD",
                             ImVec2(Scaled(76.0f), buttonHeight)))
        {
            demoScripts[scriptIndex].loaded = !demoScripts[scriptIndex].loaded;
            OnChanged(demoScripts[scriptIndex].name);
        }
        ImGui::SetCursorScreenPos(
            ImVec2(cardBottomRight.x - Scaled(9.0f) - Scaled(76.0f) - Scaled(5.0f) - Scaled(70.0f),
                   buttonY));
        if (Button("REFRESH", ImVec2(Scaled(70.0f), buttonHeight)))
            OnChanged("refresh scripts");

        /* Header and action strip are both square; the card is rounded 2. */
        drawList->AddRect(cardTopLeft, cardBottomRight, OUTLINE, Scaled(cardRadius));

        /*
         * Every row above was placed with SetCursorScreenPos, which leaves
         * ImGui's own cursor wherever the last one landed. Parking it below the
         * card is what keeps the group column that follows from starting inside
         * the directory.
         */
        ImGui::SetCursorScreenPos(ImVec2(cardTopLeft.x, cardBottomRight.y + Scaled(layout.padding)));
    }

    void Panel::DrawPlayerList()
    {
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        ImFont*     monoFont = fonts.monospace;
        ImFont*     capsFont = fonts.groupHeader;

        const float  width  = Scaled(158.0f);
        const float  headerHeight = Scaled(layout.groupHeaderHeight);
        const float  rowHeight = ImGui::GetFontSize() + monoFont->FontSize + Scaled(13.0f);
        const ImVec2 cardTopLeft = ImGui::GetCursorScreenPos();
        const ImVec2 cardBottomRight = ImVec2(
            cardTopLeft.x + width,
            cardTopLeft.y + headerHeight + rowHeight * IM_ARRAYSIZE(DEMO_PLAYERS));

        FramedRect(drawList, cardTopLeft, cardBottomRight, CARD_BG, CARD_RING);
        TintWashDiagonal(drawList, cardTopLeft, cardBottomRight, 0.045f, 0.60f);
        VerticalGradient(drawList, cardTopLeft,
                         ImVec2(cardBottomRight.x, cardTopLeft.y + headerHeight),
                         GROUP_HEADER_TOP, GROUP_HEADER_BOTTOM, Scaled(cardRadius), ImDrawFlags_RoundCornersTop);
        TintWash(drawList, cardTopLeft, ImVec2(cardBottomRight.x, cardTopLeft.y + headerHeight),
                 0.11f, 1.0f, false, Scaled(cardRadius), ImDrawFlags_RoundCornersTop);
        drawList->AddLine(ImVec2(cardTopLeft.x, cardTopLeft.y + headerHeight),
                          ImVec2(cardBottomRight.x, cardTopLeft.y + headerHeight), OUTLINE);
        drawList->AddRectFilled(
            ImVec2(cardTopLeft.x + Scaled(8.0f),
                   cardTopLeft.y + (headerHeight - Scaled(5.0f)) * 0.5f),
            ImVec2(cardTopLeft.x + Scaled(13.0f),
                   cardTopLeft.y + (headerHeight + Scaled(5.0f)) * 0.5f), accent);
        drawList->AddText(capsFont, capsFont->FontSize,
                          ImVec2(cardTopLeft.x + Scaled(19.0f),
                                 cardTopLeft.y + (headerHeight - capsFont->FontSize) * 0.5f),
                          TEXT_GROUP, "PLAYERS");

        float y = cardTopLeft.y + headerHeight;
        for (int rowIndex = 0; rowIndex < IM_ARRAYSIZE(DEMO_PLAYERS); ++rowIndex)
        {
            const ImVec2 rowTopLeft = ImVec2(cardTopLeft.x + 1, y);
            const ImVec2 rowBottomRight = ImVec2(cardBottomRight.x - 1, y + rowHeight);

            ImGui::SetCursorScreenPos(rowTopLeft);
            ImGui::PushID(rowIndex);
            ImGui::InvisibleButton("##player",
                                   ImVec2(rowBottomRight.x - rowTopLeft.x, rowHeight));
            if (ImGui::IsItemClicked())
                pendingPlayerIndex = rowIndex;
            const float hoverAmount = HoverFade(ImGui::GetItemID(), ImGui::IsItemHovered());
            ImGui::PopID();

            const bool selected = (playerIndex == rowIndex);
            if (selected)
            {
                drawList->AddRectFilled(rowTopLeft, rowBottomRight, SELECTED_BG);
                drawList->AddRectFilled(rowTopLeft,
                                        ImVec2(rowTopLeft.x + Scaled(2.0f), rowBottomRight.y),
                                        accent);
            }
            else
            {
                drawList->AddRectFilled(rowTopLeft, rowBottomRight,
                                        Mix(HoverBgFade(), HOVER_BG, hoverAmount));
            }

            const bool counterTerrorist = (DEMO_PLAYERS[rowIndex].team[0] == 'C');
            drawList->AddRectFilled(
                ImVec2(rowTopLeft.x + Scaled(9.0f), y + Scaled(8.0f)),
                ImVec2(rowTopLeft.x + Scaled(14.0f), y + Scaled(13.0f)),
                counterTerrorist ? Hex(0x6EA8DC) : Hex(0xD8A761));
            drawList->AddText(ImVec2(rowTopLeft.x + Scaled(20.0f), y + Scaled(6.0f)),
                              selected ? TEXT_ROW_SELECTED : TEXT_GROUP,
                              DEMO_PLAYERS[rowIndex].name);

            char meta[32];
            std::snprintf(meta, sizeof(meta), "%s - %d ms", DEMO_PLAYERS[rowIndex].team,
                          DEMO_PLAYERS[rowIndex].ping);
            drawList->AddText(monoFont, monoFont->FontSize,
                              ImVec2(rowTopLeft.x + Scaled(20.0f),
                                     y + Scaled(6.0f) + ImGui::GetFontSize() + Scaled(2.0f)),
                              TEXT_ROW_META, meta);
            drawList->AddLine(ImVec2(rowTopLeft.x, rowBottomRight.y),
                              ImVec2(rowBottomRight.x, rowBottomRight.y), Hex(0x17171C));
            y += rowHeight;
        }

        /*
         * The last row reaches the card edge, so its selection fill and accent
         * marker would square off the rounded bottom corners.
         */
        drawList->AddRect(cardTopLeft, cardBottomRight, OUTLINE, Scaled(cardRadius));

        /*
         * Rewind to the card's own origin and claim its full size. The card was
         * drawn entirely through absolute positions, so ImGui's layout has no
         * idea it exists; without the Dummy the SameLine that follows puts the
         * detail child straight on top of it.
         */
        ImGui::SetCursorScreenPos(ImVec2(cardTopLeft.x, cardTopLeft.y));
        ImGui::Dummy(ImVec2(width, cardBottomRight.y - cardTopLeft.y));
    }

    void Panel::DrawFooter(float width)
    {
        ImDrawList*  drawList = ImGui::GetWindowDrawList();
        const ImVec2 windowTopLeft = ImGui::GetWindowPos();
        const float  footerHeight = Scaled(layout.footerHeight);
        const ImVec2 footerTopLeft = ImVec2(
            windowTopLeft.x, windowTopLeft.y + Scaled(layout.windowHeight) - footerHeight);
        const ImVec2 footerBottomRight = ImVec2(windowTopLeft.x + width,
                                                footerTopLeft.y + footerHeight);

        /*
         * linear-gradient(0deg, tintHead, transparent) runs upward, over
         * linear-gradient(180deg, #151519, #0e0e11).
         */
        VerticalGradient(drawList, footerTopLeft, footerBottomRight, FOOTER_TOP, FOOTER_BOTTOM,
                         Scaled(panelRadius), ImDrawFlags_RoundCornersBottom);
        drawList->AddLine(footerTopLeft, ImVec2(footerBottomRight.x, footerTopLeft.y), RULE);

        // the configs button: a gear and the word, opening the config manager
        const auto openConfigs = [this]() {
            activeModal = MODAL_CONFIGS;
            RefreshConfigList();
            configScroll      = 0.0f;
            configStatus[0]   = '\0';
            configNewOpen     = false;
            configFilter[0]   = '\0';
            configMenuName[0] = '\0';
            configDeleteArmed = false;
        };
        const float  buttonHeight = Scaled(32.0f);
        ImFont*      buttonFont   = fonts.tabLabel;
        const char*  buttonText   = "Configs";
        const float  buttonTextWidth = buttonFont->CalcTextSizeA(buttonFont->FontSize, FLT_MAX, 0.0f, buttonText).x;
        const ImVec2 configsTopLeft(footerTopLeft.x + Scaled(16.0f), footerTopLeft.y + (footerHeight - buttonHeight) * 0.5f);
        const ImVec2 configsBottomRight(configsTopLeft.x + Scaled(34.0f) + buttonTextWidth + Scaled(14.0f),
                                        configsTopLeft.y + buttonHeight);
        ImGui::SetCursorScreenPos(configsTopLeft);
        ImGui::InvisibleButton("##configsbutton", ImVec2(configsBottomRight.x - configsTopLeft.x, buttonHeight));
        const float configsHover = HoverFade(ImGui::GetItemID(), ImGui::IsItemHovered());
        if (ImGui::IsItemClicked())
            openConfigs();
        FramedRect(drawList, configsTopLeft, configsBottomRight,
                   Mix(BUTTON_FACE, BUTTON_FACE_HOVER, configsHover), BUTTON_RING, Scaled(buttonRadius));
        {
            const float midY = (configsTopLeft.y + configsBottomRight.y) * 0.5f;
            DrawCogGlyph(drawList, ImVec2(configsTopLeft.x + Scaled(18.0f), midY), Scaled(TAB_ICON_SIZE) * 0.9f,
                         Mix(TEXT_TAB_INACTIVE, TEXT_TITLE, configsHover));
            drawList->AddText(buttonFont, buttonFont->FontSize,
                              ImVec2(configsTopLeft.x + Scaled(34.0f), std::floor(midY - buttonFont->FontSize * 0.5f)),
                              Mix(TEXT_STRONG, TEXT_TITLE, configsHover), buttonText);
        }


        /*
         * Unload stays hard right where the reference put it, and now wears the
         * cog's shape rather than a filled accent block: the two are the same
         * kind of thing, a square icon button, and only the colour says one of
         * them ends the session.
         *
         * DANGER_FACE and DANGER_RING are the palette's own desaturated red,
         * already used by the CLEAR button in the keybind editor, so the menu
         * has one red rather than two that nearly match.
         */
        const float  unloadSize = Scaled(32.0f);
        const ImVec2 unloadTopLeft(footerBottomRight.x - Scaled(16.0f) - unloadSize,
                                   footerTopLeft.y + (footerHeight - unloadSize) * 0.5f);
        {
            char version[64];
            std::snprintf(version, sizeof(version), "Vintage Legacy  \xC2\xB7  1.36.2.9");
            ImFont* versionFont = fonts.body;
            const float versionWidth = versionFont->CalcTextSizeA(versionFont->FontSize, FLT_MAX, 0.0f, version).x;
            drawList->AddText(versionFont, versionFont->FontSize,
                              ImVec2(std::floor(unloadTopLeft.x - Scaled(14.0f) - versionWidth),
                                     std::floor(footerTopLeft.y + (footerHeight - versionFont->FontSize) * 0.5f)),
                              TEXT_DIM, version);
        }
        const ImVec2 unloadBottomRight(unloadTopLeft.x + unloadSize, unloadTopLeft.y + unloadSize);
        ImGui::SetCursorScreenPos(unloadTopLeft);
        ImGui::InvisibleButton("##unload", ImVec2(unloadSize, unloadSize));
        const float unloadHover = HoverFade(ImGui::GetItemID(), ImGui::IsItemHovered());
        FramedRect(drawList, unloadTopLeft, unloadBottomRight,
                   Mix(BUTTON_FACE, Mix(BUTTON_FACE, accent, 0.18f), unloadHover),
                   Mix(BUTTON_RING, accent, 0.6f + 0.4f * unloadHover), Scaled(buttonRadius));
        DrawExitGlyph(drawList,
                      ImVec2((unloadTopLeft.x + unloadBottomRight.x) * 0.5f,
                             (unloadTopLeft.y + unloadBottomRight.y) * 0.5f),
                      Scaled(16.0f), accent);
        if (ImGui::IsItemClicked())
        {
            OnChanged("unload");
            flushing = true;
            unloadFrames = 2;
        }
    }

    ImTextureID hudBackdrop = nullptr;
    void SetHudBackdrop(ImTextureID texture) { hudBackdrop = texture; }
    ImTextureID HudBackdrop() { return Panel::Get().GetSettings().styleBlur ? hudBackdrop : nullptr; }
    bool WantsBackdrop(bool menuOpen)
    {
        if (!Panel::Get().GetSettings().styleBlur)
            return false;
        std::lock_guard<std::mutex> lock(handoff);
        // switched-off rows are published too (they fade out): only a shown one needs the copy, and for half a second
        // after the last one goes, while it fades (it lost its blur on the first frame of the fade)
        static ULONGLONG lastShown = 0;
        if (std::any_of(indicators.begin(), indicators.end(), [](const IndicatorRow& row) { return row.enabled; }))
            lastShown = GetTickCount64();
        return menuOpen || (lastShown && GetTickCount64() - lastShown < 500);
    }
}
