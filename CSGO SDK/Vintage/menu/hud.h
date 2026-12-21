#pragma once
#include "indicators.h"
#include "imgui.h"

/*
 * The on-screen strips that sit outside the panel: the corner watermark and the
 * active-keybind list. Drawn whether the menu is open or shut, which is the
 * whole point of both.
 *
 * One file for both because they are one visual language, not two. Each is a
 * mirrored accent bar over a translucent frosted body with a hairline accent
 * outline, and that chrome is drawn once here and shared. Split across two
 * files it would be copied, and a copy drifts: the first time the bar's glow or
 * the outline's alpha changed, one of them would follow and the other would
 * not.
 *
 * Owns their appearance, their placement and their content. Owns nothing else:
 * no toggle, no settings field, no accent resolution and no font. Panel decides
 * whether to call either, and hands over a font set and a colour it has already
 * worked out.
 *
 * The colour arrives as a parameter rather than being read from theme::accent,
 * and that is the one non-obvious thing here. Panel publishes the frame's
 * accent AFTER its "is the menu open" early return, so while the menu is shut
 * theme::accent still holds whatever it was when the menu was last visible. A
 * Pulse-mode accent animates off ImGui::GetTime, so reading the global here
 * would leave these frozen on the exact frames they are the only thing on
 * screen. Passing it in sidesteps the ordering entirely.
 *
 * Both go to the FOREGROUND draw list, so they sit above the panel and above
 * every popup rather than being covered by them. That is also why nothing here
 * is a widget: there is no InvisibleButton, no hover and no drag, so neither
 * competes with the menu for a click. The reference this is modelled on lets
 * its keybind window be dragged; these are nailed to a corner, and this file
 * keeps them there.
 *
 * If you are arriving from Java or JavaScript: this .h is the published
 * interface and hud.cpp is the body. C++ has no import, so the #include above
 * is the preprocessor pasting imgui.h in bodily, and any .cpp that wants to
 * draw these pastes this file in the same way.
 */
namespace menu
{
    /*
     * A forward declaration. It tells the compiler a type called Fonts exists
     * without pasting fonts.h in here, which is enough to declare a reference
     * to one and keeps every file that includes this from also paying for
     * fonts.h. The body in hud.cpp includes the real thing, because it has to
     * reach through the reference and read a member.
     */
    struct Fonts;

    namespace hud
    {
        /**
         * The watermark strip in the top-right corner: brand, user and clock.
         *
         * Call once per frame from inside an ImGui frame. Nothing is cached
         * between calls and nothing is allocated: the text is rebuilt into a
         * stack buffer every frame, which is what keeps the clock ticking
         * without any state to keep in step.
         *
         * @param fonts       the panel's font set, borrowed for the call. Only
         *                    `body` is read. It is a reference rather than a
         *                    copy so nothing is duplicated, and `const` is the
         *                    compiler's guarantee that this cannot write back
         *                    through it.
         * @param accentColor the resolved accent for THIS frame, already
         *                    through ResolveColor. See the note above on why
         *                    this is a parameter and not theme::accent.
         * @param brand       product name, drawn first. Null is not handled.
         * @return            the y coordinate just below the strip, so a caller
         *                    can stack something under it without repeating the
         *                    height arithmetic
         */
        float Watermark(const Fonts& fonts, ImU32 accentColor, const char* brand,
                        int ping,                         // ping in ms, -1 when not connected
                        ImTextureID logo, ImVec2 logoSize); // a custom logo, or null for the VL mark

        /**
         * A short message under the watermark ("Config saved"): it slides down from behind the watermark, stays a
         * moment, then fades and slides back up behind it. Drawn by Watermark, so only while the watermark is on.
         */
        void Toast(const char* text);

        /**
         * The on-screen event log (hits, misses, harm). `text` may carry colour bytes, each starting a run:
         * 1 text, 2 accent (names), 3 red (hit groups, harm), 4 white (numbers), 5 grey, 6 green, 7 orange.
         * A '\n' starts a second, indented line. Safe to call from any thread; EventLog draws it.
         */
        void PushLog(const char* text);
        void EventLog(const Fonts& fonts, ImU32 accentColor);

        /** The VL mark (assets/vintage-mark.svg, 150 x 70 units): V in white, L in the accent, from `origin`. */
        void Mark(ImDrawList* drawList, ImVec2 origin, float scale, ImU32 accent);

        /**
         * The keybind list, headed by a keyboard glyph and the word Keybinds,
         * with one row per bind that is currently ENGAGED.
         *
         * Engaged, not merely bound: a Toggle appears while it is latched on
         * and a Hold while its key is down, so the list answers "what is
         * running right now" rather than "what did I configure". That is what
         * the reference does and it is one predicate to change if the other
         * reading is wanted.
         *
         * Each row carries a glyph saying which kind of bind it is, a tick box
         * for a Toggle and a keyboard for a Hold, drawn in plain white so the
         * accent stays the header's alone.
         *
         * Draws nothing at all when no bind is engaged, header included: a
         * permanent empty box in the corner is worse than no box.
         *
         * @param topY  where the strip starts, normally the value Watermark
         *              returned. It is right-aligned to the same margin, so
         *              only the vertical position is a parameter.
         */
        void Keybinds(const Fonts& fonts, ImU32 accentColor, float topY, bool movable);

        /** The spectator list, in the keybind list's style. Hidden while empty unless `movable`. */
        void Spectators(const Fonts& fonts, ImU32 accentColor, float topY, const char* const* names, int count, bool movable);

        /** The cheat's status pills, left side of the screen: blurred glass, a glowing icon, bold title and value. */
        void Indicators(const Fonts& fonts, const IndicatorRow* rows, int count);

        /**
         * Two arrows on a small ring round the crosshair: the real (solid, in the accent) and the fake (hollow,
         * white). Angles are degrees from the view, positive to the left; they turn smoothly and fade in and out.
         */
        void Arrows(ImU32 accentColor, float realFromView, float fakeFromView, bool shown);

        /** The net info bar, bottom centre: a black strip fading out both ways, each value a big number and a small label. */
        void NetInfoBar(const Fonts& fonts, const NetInfoValues& values);

        /** The nade helper's tags, in the indicator pills' glass; `scale` maps the game's screen pixels onto ours. */
        void NadeTags(const Fonts& fonts, ImU32 accentColor, const NadeTag* tags, int count, ImVec2 scale);
    }
}
