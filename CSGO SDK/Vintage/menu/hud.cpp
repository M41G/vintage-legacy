#include "hud.h"
#include "menu.h"
#include "defs.h"
#include "fonts.h"
#include "hotkeys.h"
#include "style.h"
#include "../imgui/imgui_internal.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <chrono>
#include <deque>
#include <mutex>
#include <cstring>
#include <ctime>
#include <initializer_list>
#include <map>
#include <string>
#include <vector>

/*
 * The HUD strips. A shared chrome routine, and two callers with different
 * content.
 *
 * The shape is transcribed from the reference: a two-pixel accent bar across
 * the top, a translucent dark body under it, and text with a drop shadow. The
 * bar's gradient is MIRRORED, running accent to a lighter accent across the
 * left half and back to accent across the right, so the strip reads as lit from
 * the middle. Drawing it as a single left-to-right ramp is the obvious
 * simplification and it loses the whole effect.
 *
 * Not here: no toggle test, no dragging, no settings. See hud.h.
 */
namespace menu::hud
{
    using namespace menu::theme;

    /*
     * A namespace with no name makes everything inside it private to this one
     * .cpp file, the way a value a JavaScript module never exports stays
     * private to that module.
     */
    namespace
    {
        /* Body fill and text, straight off the reference. */
        constexpr ImU32 BODY_BG = Hex(0x28282F, 125);
        constexpr ImU32 LABEL   = Hex(0xFFFFFF);

        /*
         * The label's shadow: pure black rather than the reference's near-black
         * #0F0F0F, and at three times its alpha, so the text keeps its edge
         * over a pale background instead of dissolving into it.
         */
        constexpr ImU32 LABEL_SHADOW = Hex(0x000000, 165);

        /*
         * The separator dots, a little under the text's weight. A filled disc
         * of the same white as the glyphs beside it reads as heavier than they
         * do, because it is solid where they are strokes.
         */
        constexpr ImU32 DOT = Hex(0xFFFFFF, 205);

        /* Design pixels, so every one of them goes through Scaled() below. */
        constexpr float MARGIN      = 10.0f;   /* gap to the screen edges     */
        constexpr float BAR_HEIGHT  = 2.0f;    /* the accent strip on top     */
        constexpr float BODY_HEIGHT = 16.0f;   /* the reference's fixed body  */
        constexpr float PADDING     = 15.0f;   /* total slack around the text */
        constexpr float DOT_RADIUS  = 1.6f;
        constexpr float DOT_GAP     = 6.0f;    /* clear space either side     */

        /** The accent outline's alpha, as a fraction of full. */
        constexpr float OUTLINE_ALPHA = 0.80f;

        /*
         * The bar's bloom: how far it reaches above and below the strip, and
         * how strong it is where it meets the bar.
         *
         * This used to be a stack of progressively larger rectangles with a
         * quadratic falloff, which is the usual way to fake a glow and which
         * banded visibly: four rectangles are four hard edges, and no amount of
         * tuning the alphas hides that they are steps. A gradient quad has the
         * hardware interpolate every row for free, so the falloff is smooth by
         * construction and it costs two quads per side instead of eight.
         *
         * The reach is small on purpose. Smoothing the falloff made the glow
         * read as much larger than the same number had looked when it was
         * banded, because the faint outer half had been invisible before and
         * now is not: a bloom that fades properly needs roughly half the
         * distance one that steps does.
         */
        constexpr float GLOW_REACH = 3.5f;
        constexpr float GLOW_PEAK  = 0.28f;

        /**
         * The frosted body's top sheen, at its brightest.
         *
         * This is the part standing in for a backdrop blur, and it is worth
         * being honest about in the code as well as out of it. A real frosted
         * panel samples what is behind it and convolves that; nothing here can,
         * because this is an overlay and the pixels behind it belong to whatever
         * the host is drawing, not to this file. ImDrawList has no way to read
         * them.
         *
         * What a blur actually buys visually is a surface that looks lit rather
         * than merely see-through, so that is what this does: a white ramp
         * fading down the body, which reads as glass catching the light. It is
         * an approximation and it does not soften what shows through.
         *
         * The real thing is possible in a build where the menu draws over a
         * framebuffer it can sample, which is the game-hook case: copy the
         * region under this rect to a render target, run a two-pass separable
         * Gaussian over it, and submit it through ImDrawList::AddCallback with
         * the blurred texture bound. That is a renderer change and belongs in
         * renderer.cpp, not here; this file would then draw the tint and the
         * sheen ON TOP of that texture and lose nothing else.
         */
        constexpr ImU32 FROST_TOP    = Hex(0xFFFFFF, 16);
        constexpr ImU32 FROST_BOTTOM = Hex(0xFFFFFF, 0);

        /*
         * The title band for a strip that has a title row over a list.
         *
         * Flat: no sheen ramp over this one, unlike the body. The band is only
         * as tall as one row, and a gradient across that little height reads as
         * a smudge rather than as light, which is the whole reason the body's
         * works and this one did not.
         *
         * Darker AND more opaque, not just darker. Frosting is carried by alpha
         * here, so a header that only dropped in colour would still show as
         * much of the scene through it as the rows do and would read as a
         * stripe of paint rather than as a heavier pane.
         */
        constexpr ImU32 HEADER_BG = Hex(0x0E0E12, 205);

        /*
         * The keybind list's own body, a shade under the watermark's.
         *
         * A separate constant rather than a darker BODY_BG, because BODY_BG is
         * the watermark's too and darkening it there was not asked for. The
         * three tones are meant to be read as a stack: header darkest, rows
         * between, watermark lightest.
         */
        constexpr ImU32 LIST_BG = Hex(0x1C1C22, 150);

        /**
         * How far the bar's midpoint is lifted toward white.
         *
         * The reference shifts HSL lightness by +20 to get its second stop.
         * There is no HSL anywhere in this project and adding a colour space
         * for one gradient is not worth it, so this mixes toward white instead.
         * The two are not identical: a lightness shift keeps the hue and drains
         * saturation only as it approaches white, while this drains saturation
         * the whole way. At a third of the distance the difference is small,
         * and it holds up across every hue the picker can produce, which a
         * fixed per-channel offset would not.
         */
        constexpr float LIFT = 0.35f;

        /**
         * How many rows the keybind list can hold.
         *
         * Matched to the hotkey table's own capacity rather than to a taste
         * about how tall the panel should get, so the list can never silently
         * drop a bind that is genuinely engaged. If this were the smaller
         * number it looks like it wants to be, the thirteenth held key would
         * simply not appear and nothing on screen would say why.
         */
        constexpr int MAX_ROWS = 32;

        /**
         * Replaces a packed colour's alpha, keeping its RGB.
         *
         * The accent arrives at whatever alpha the picker left on it, and the
         * outline and the glow each want their own. Written against the default
         * IM_COL32 byte order, exactly as theme::Hex assumes.
         */
        ImU32 WithAlpha(ImU32 color, float alpha)
        {
            const float    clamped = alpha < 0.0f ? 0.0f : (alpha > 1.0f ? 1.0f : alpha);
            const unsigned value   = static_cast<unsigned>(clamped * 255.0f + 0.5f);
            return (color & 0x00FFFFFFu) | (value << IM_COL32_A_SHIFT);
        }

        /**
         * One quad whose colour is mirrored left to right and ramped top to
         * bottom: `edge` at both ends, `mid` halfway, with a separate pair for
         * each horizontal edge.
         *
         * Two quads rather than one, because AddRectFilledMultiColor
         * interpolates between the corners it is given and cannot turn round
         * partway. Its four colours go in corner order, upper-left, upper-right,
         * lower-right, lower-left. The halves meet at the midpoint on the same
         * colour, which is what hides the seam.
         *
         * This draws the bar and both halves of its glow. For the glow the
         * faded pair must keep the SAME RGB as the lit pair and differ only in
         * alpha: ImDrawList interpolates straight, non-premultiplied vertex
         * colours, so fading toward a transparent BLACK instead drags the middle
         * of the ramp dark and the glow reads as a dirty smudge rather than a
         * clean falloff. theme::RULE_FADE exists for the same reason.
         */
        void MirroredQuad(ImDrawList* drawList, float left, float right, float top, float bottom,
                          ImU32 edgeTop, ImU32 midTop, ImU32 edgeBottom, ImU32 midBottom)
        {
            const float centre = (left + right) * 0.5f;
            drawList->AddRectFilledMultiColor(ImVec2(left, top), ImVec2(centre, bottom),
                                              edgeTop, midTop, midBottom, edgeBottom);
            drawList->AddRectFilledMultiColor(ImVec2(centre, top), ImVec2(right, bottom),
                                              midTop, edgeTop, edgeBottom, midBottom);
        }

        /**
         * Draws one strip's chrome: glow, bar, frosted body, accent outline.
         *
         * The whole visual language in one place, so the watermark and the
         * keybind list cannot drift apart. Content is the caller's business and
         * is drawn afterwards, inside the body rect this leaves behind.
         *
         * Every extent is expected to be whole-pixel already; see the note in
         * Metrics for why that matters to the outline.
         */
        void Chrome(ImDrawList* drawList, ImVec2 topLeft, float right, float bottom,
                    float barHeight, ImU32 accentColor, float headerHeight = 0.0f,
                    ImU32 bodyColor = BODY_BG)
        {
            const float barBottom = topLeft.y + barHeight;
            const ImU32 lit       = Mix(accentColor, Hex(0xFFFFFF), LIFT);

            /*
             * The body: the reference's flat tint, then the sheen ramp over it.
             * See FROST_TOP for why the sheen is here and what it stands in for.
             */
            drawList->AddRectFilled(ImVec2(topLeft.x, barBottom), ImVec2(right, bottom), bodyColor);
            drawList->AddRectFilledMultiColor(ImVec2(topLeft.x, barBottom), ImVec2(right, bottom),
                                              FROST_TOP, FROST_TOP, FROST_BOTTOM, FROST_BOTTOM);

            /*
             * The title band, for a strip that has one. Painted OVER the body
             * rather than instead of it, so the rows below keep exactly the
             * fill and sheen they had and only the header changes: one surface
             * with a heavier pane laid on its top edge, rather than two
             * surfaces that have to be kept in agreement. It is opaque enough
             * to bury the sheen underneath it, which is what leaves the band
             * flat while the rows keep their ramp.
             *
             * Before the outline for the reason everything else here is: the
             * outline is a hairline on the rect's own edge, and anything opaque
             * drawn after it eats the pixels where the band meets the sides.
             */
            if (headerHeight > 0.0f)
                drawList->AddRectFilled(ImVec2(topLeft.x, barBottom),
                                        ImVec2(right, barBottom + headerHeight), HEADER_BG);

            /*
             * The bloom, above and below the bar. Drawn after the body so the
             * downward half spills onto the frosted surface rather than being
             * buried under it, and before the bar so the bar stays crisp on top
             * of its own light.
             */
            const float reach     = Scaled(GLOW_REACH);
            const ImU32 glowEdge  = WithAlpha(accentColor, GLOW_PEAK);
            const ImU32 glowMid   = WithAlpha(lit, GLOW_PEAK);
            const ImU32 clearEdge = WithAlpha(accentColor, 0.0f);
            const ImU32 clearMid  = WithAlpha(lit, 0.0f);

            MirroredQuad(drawList, topLeft.x, right, topLeft.y - reach, topLeft.y,
                         clearEdge, clearMid, glowEdge, glowMid);
            MirroredQuad(drawList, topLeft.x, right, barBottom, barBottom + reach,
                         glowEdge, glowMid, clearEdge, clearMid);

            /* The bar itself, flat top to bottom and mirrored across. */
            MirroredQuad(drawList, topLeft.x, right, topLeft.y, barBottom,
                         accentColor, lit, accentColor, lit);

            /*
             * The outline, last so nothing tints it, and handed the rect
             * UNADJUSTED.
             *
             * Resist the urge to inset this by half a pixel. AddRect already
             * does it: the body of that function offsets the path it strokes by
             * +0.5 and -0.49 before drawing, precisely so a 1px stroke on
             * whole-number corners lands inside one row of pixels. Adding
             * another half moves the path onto the integer boundary instead,
             * the stroke straddles two rows, and the anti-aliasing splits it
             * across both at half strength each. That is what made the sides
             * look like a different weight from the bottom.
             *
             * The thickness stays at one DEVICE pixel and is deliberately not
             * scaled. A 1.5px stroke straddles by construction, at every
             * position, whatever the coordinates are.
             */
            drawList->AddRect(topLeft, ImVec2(right, bottom),
                              WithAlpha(accentColor, OUTLINE_ALPHA), 0.0f, 0, 1.0f);
        }

        /**
         * Text with its shadow, the pairing every label in here uses.
         *
         * The offset is one device pixel and not a scaled one, so the shadow
         * stays a hard edge at any scaling instead of spreading further from
         * the glyph the higher the DPI goes.
         */
        void ShadowedText(ImDrawList* drawList, ImFont* font, ImVec2 position, const char* text,
                          ImU32 color = LABEL)
        {
            drawList->AddText(font, font->FontSize, ImVec2(position.x + 1.0f, position.y + 1.0f),
                              LABEL_SHADOW, text);
            drawList->AddText(font, font->FontSize, position, color, text);
        }

        /**
         * The body height a strip needs for one line in `font`.
         *
         * The reference's body is a flat 16 pixels because its font is a fixed
         * 8. This font set is chosen by the host and scales with DPI, so the
         * body takes whichever is taller: the reference height, or the line
         * plus a little air. Pinned at 16 it would clip the descenders of any
         * face larger than the one this was drawn against.
         *
         * Floored, like every extent here, because the outline is a hairline
         * and a fractional edge anti-aliases into two half-lit rows.
         */
        float RowHeight(ImFont* font)
        {
            const float air = font->FontSize + Scaled(5.0f);
            return std::floor(air > Scaled(BODY_HEIGHT) ? air : Scaled(BODY_HEIGHT));
        }


        /**
         * The clock, as "14:32:05", into the caller's buffer.
         *
         * Read fresh on every call rather than cached, which is the entire
         * reason the seconds advance. localtime_s is the bounds-checked form
         * MSVC wants; plain localtime returns a pointer into a shared static
         * buffer that the next call overwrites. It reports 0 on success, unlike
         * almost everything else here, and a failure leaves the empty string
         * this was initialised to rather than a garbage buffer.
         */
        void BuildClock(char* out, int outSize)
        {
            out[0] = '\0';

            const std::time_t now = std::time(nullptr);
            std::tm           local{};
            if (localtime_s(&local, &now) == 0)
                std::strftime(out, static_cast<std::size_t>(outSize), "%H:%M", &local);
        }
    }

    namespace
    {
        ImU32 Mix(ImU32 a, ImU32 b, float t)
        {
            const auto channel = [&](int shift) {
                const float va = static_cast<float>((a >> shift) & 0xFF), vb = static_cast<float>((b >> shift) & 0xFF);
                return static_cast<ImU32>(va + (vb - va) * t) << shift;
            };
            return channel(IM_COL32_R_SHIFT) | channel(IM_COL32_G_SHIFT) | channel(IM_COL32_B_SHIFT);
        }

        /*
         * The pill both the indicators and the watermark sit in: a soft banding-free shadow, dark glass shaded across
         * its whole rounded shape (tinted toward `tint` at the left, plain dark by the right), a sheen fading down the
         * top half, and a faint rim.
         */
        // shadowSize scales how far the soft shadow spreads, shadowStrength how dark it is
        // rounding below 0 makes the full pill (half the height)
        void Glass(ImDrawList* drawList, ImVec2 p0, ImVec2 p1, ImU32 tint, float alpha, float k, int fillAlpha = 215,
                   float shadowSize = 1.0f, float shadowStrength = 1.0f, ImTextureID backdrop = nullptr, float rounding = -1.0f)
        {
            const float h = p1.y - p0.y, r = rounding >= 0.0f ? rounding : h * 0.5f;
            for (int ring = 8; ring >= 1; --ring)
            {
                const float grow = ring * 1.0f * k * shadowSize;
                drawList->AddRectFilled(ImVec2(p0.x - grow, p0.y - grow + 2.0f * k), ImVec2(p1.x + grow, p1.y + grow + 2.0f * k),
                                        IM_COL32(0, 0, 0, static_cast<int>(9 * alpha * shadowStrength)), r + grow);
            }

            // the blurred game frame, over the shadow (the shadow rings cover the inside too, and darkened the blur):
            // the host's copy, 3x3 taps averaged
            if (backdrop) {
                const ImVec2 screen = ImGui::GetIO().DisplaySize;
                const ImVec2 uvMin(p0.x / screen.x, p0.y / screen.y), uvMax(p1.x / screen.x, p1.y / screen.y);
                const ImVec2 texel(6.0f / screen.x, 6.0f / screen.y); // the HUD's light blur, about 5 px (the menu's is 20)
                int tap = 0;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx, ++tap)
                        drawList->AddImageRounded(backdrop, p0, p1, ImVec2(uvMin.x + dx * texel.x, uvMin.y + dy * texel.y),
                                                  ImVec2(uvMax.x + dx * texel.x, uvMax.y + dy * texel.y),
                                                  IM_COL32(255, 255, 255, static_cast<int>(255.0f * alpha / (tap + 1))), r);
            }

            const ImU32 dark = IM_COL32(13, 15, 21, 255);
            const int glassStart = drawList->VtxBuffer.Size;
            drawList->AddRectFilled(p0, p1, IM_COL32(255, 255, 255, static_cast<int>(fillAlpha * alpha)), r);
            ImGui::ShadeVertsLinearColorGradientKeepAlpha(drawList, glassStart, drawList->VtxBuffer.Size,
                p0, ImVec2(p0.x + std::fmin(p1.x - p0.x, h * 3.0f), p0.y), Mix(dark, tint, 0.22f), dark);

            const int sheenStart = drawList->VtxBuffer.Size;
            drawList->AddRectFilled(ImVec2(p0.x + 1.0f, p0.y + 1.0f), ImVec2(p1.x - 1.0f, p0.y + h * 0.5f), IM_COL32(255, 255, 255, 255),
                                    r - 1.0f, ImDrawFlags_RoundCornersTop);
            for (int v = sheenStart; v < drawList->VtxBuffer.Size; ++v)
            {
                const float t = std::fmin(std::fmax((drawList->VtxBuffer[v].pos.y - p0.y) / (h * 0.5f), 0.0f), 1.0f);
                drawList->VtxBuffer[v].col = IM_COL32(255, 255, 255, static_cast<int>(14.0f * alpha * (1.0f - t)));
            }
            drawList->AddRect(p0, p1, IM_COL32(255, 255, 255, static_cast<int>(24 * alpha)), r, 0, 1.0f);
        }

        // the round icon well at the pill's left end: a glow fading out, a tinted disc, a lit ring
        void IconWell(ImDrawList* drawList, ImVec2 c, float well, ImU32 color, float alpha, float k)
        {
            for (int ring = 6; ring >= 1; --ring)
                drawList->AddCircleFilled(c, well + ring * 1.4f * k, WithAlpha(color, 0.03f * alpha), 40);
            drawList->AddCircleFilled(c, well, WithAlpha(color, 0.28f * alpha), 40);
            drawList->AddCircle(c, well, WithAlpha(color, 0.85f * alpha), 40, 1.4f * k);
        }
    }

    void Mark(ImDrawList* drawList, ImVec2 origin, float scale, ImU32 accent)
    {
        const auto part = [&](std::initializer_list<ImVec2> units, ImU32 from, ImU32 to, ImVec2 along) {
            ImVec2 points[6];
            int count = 0;
            for (const ImVec2& unit : units)
                points[count++] = ImVec2(origin.x + unit.x * scale, origin.y + unit.y * scale);
            const int firstVertex = drawList->VtxBuffer.Size;
            drawList->AddConvexPolyFilled(points, count, IM_COL32_WHITE);
            ImGui::ShadeVertsLinearColorGradientKeepAlpha(drawList, firstVertex, drawList->VtxBuffer.Size,
                origin, ImVec2(origin.x + along.x * scale, origin.y + along.y * scale), from, to);
        };
        const ImU32 white = Hex(0xFFFFFF), steel = Hex(0xC9D3E6), light = Mix(accent, Hex(0xFFFFFF), 0.8f) | IM_COL32_A_MASK;
        part({ { 0, 0 }, { 24, 0 }, { 47, 50 }, { 34, 70 } }, white, steel, ImVec2(30, 70));
        part({ { 47, 50 }, { 70, 0 }, { 86, 0 }, { 54, 70 } }, white, steel, ImVec2(30, 70));
        part({ { 47, 50 }, { 54, 70 }, { 34, 70 } }, white, steel, ImVec2(30, 70));
        const ImVec2 lAlong(150, 40);
        part({ { 96, 0 }, { 112, 0 }, { 85, 56 }, { 63, 70 } }, light, accent, lAlong);
        part({ { 85, 56 }, { 150, 56 }, { 143, 70 }, { 63, 70 } }, light, accent, lAlong);
    }

    namespace
    {
        char  toastText[96] = {};
        float toastStart    = -100.0f; // ImGui time the toast was raised
    }

    void Toast(const char* text)
    {
        std::snprintf(toastText, sizeof(toastText), "%s", text);
        toastStart = static_cast<float>(ImGui::GetTime());
    }

    namespace
    {
        // timed from the push (steady clock), not the first frame drawn: an event logged while the overlay wasn't drawing
        // (just after inject) showed up late with its full life still ahead (audit)
        using LogClock = std::chrono::steady_clock;
        struct LogEntry { std::string text; LogClock::time_point start; };
        std::mutex           logLock;   // pushed from the game's threads, drawn on the render thread
        std::deque<LogEntry> logEntries;
        constexpr float LOG_LIFE = 8.0f, LOG_IN = 0.25f, LOG_OUT = 0.5f, LOG_CLOSE = 0.15f;
        constexpr size_t LOG_MAX = 8;

        ImU32 LogColor(char code, ImU32 accent, float alpha)
        {
            ImU32 c;
            switch (code)
            {
            case 2:  c = accent; break;                      // names
            case 3:  c = IM_COL32(255, 108, 108, 255); break; // hit groups, harm, misses
            case 4:  c = IM_COL32(255, 255, 255, 255); break; // numbers
            case 5:  c = IM_COL32(135, 140, 152, 255); break; // details
            case 6:  c = IM_COL32(120, 222, 140, 255); break; // good
            case 7:  c = IM_COL32(255, 190, 95, 255); break;  // reasons
            default: c = IM_COL32(215, 219, 226, 255); break; // text
            }
            return WithAlpha(c, alpha);
        }
    }

    void PushLog(const char* text)
    {
        std::lock_guard<std::mutex> lock(logLock);
        logEntries.push_back({ text, LogClock::now() });
        while (logEntries.size() > LOG_MAX)
            logEntries.pop_front();
    }

    void EventLog(const Fonts& fonts, ImU32 accentColor)
    {
        ImFont* font = fonts.indicatorValue;
        if (!font)
            return;

        const auto clockNow = LogClock::now();
        const auto ageOf = [&](const LogEntry& entry) { return std::chrono::duration<float>(clockNow - entry.start).count(); };
        std::vector<LogEntry> entries;
        {
            std::lock_guard<std::mutex> lock(logLock);
            while (!logEntries.empty() && ageOf(logEntries.front()) >= LOG_LIFE)
                logEntries.pop_front();
            entries.assign(logEntries.begin(), logEntries.end());
        }
        if (entries.empty())
            return;

        const ImGuiIO& io = ImGui::GetIO();
        const float k = std::fmax(io.DisplaySize.y / 1080.0f, 1.0f) * 0.85f; // the watermark's scale
        const float size = font->FontSize * 0.9f * 0.85f, lineHeight = std::floor(size * 1.35f);
        const float hookRoom = 14.0f * k;
        ImDrawList* drawList = ImGui::GetForegroundDrawList();

        float y = std::floor(10.0f * k);
        for (const LogEntry& entry : entries)
        {
            const float age = ageOf(entry);
            float alpha = 1.0f, slide = 1.0f, collapse = 1.0f;
            if (age < LOG_IN)
            {
                const float t = age / LOG_IN;
                slide = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
                alpha = t;
            }
            else if (age > LOG_LIFE - LOG_OUT - LOG_CLOSE)
            {
                // fade out first, then close the gap: closing while it faded slid the next one over its text (audit)
                const float t = std::fmin((age - (LOG_LIFE - LOG_OUT - LOG_CLOSE)) / LOG_OUT, 1.0f);
                alpha = 1.0f - t * t * (3.0f - 2.0f * t);
                const float c = std::fmax((age - (LOG_LIFE - LOG_CLOSE)) / LOG_CLOSE, 0.0f);
                collapse = 1.0f - c * c * (3.0f - 2.0f * c);
            }

            // lines, each a run of colour segments
            struct Segment { char code; std::string text; };
            std::vector<std::vector<Segment>> lines(1);
            char code = 1;
            for (const char ch : entry.text)
            {
                if (ch == '\n') { lines.emplace_back(); continue; }
                if (ch >= 1 && ch <= 7) { code = ch; continue; }
                auto& line = lines.back();
                if (line.empty() || line.back().code != code)
                    line.push_back({ code, {} });
                line.back().text += ch;
            }

            // plain text with a soft drop shadow, no box
            const float height = lineHeight * lines.size();
            const float x0 = std::floor(10.0f * k - 24.0f * k * (1.0f - slide));

            for (size_t i = 0; i < lines.size(); ++i)
            {
                float x = x0;
                const float top = y + lineHeight * i, textY = std::floor(top + (lineHeight - size) * 0.5f);
                if (i)
                {
                    // the "continued" hook: down from the line above, then across
                    const ImU32 hook = LogColor(5, accentColor, alpha);
                    const float hx = std::floor(x + 3.0f * k) + 0.5f, mid = std::floor(top + lineHeight * 0.5f) + 0.5f;
                    drawList->AddLine(ImVec2(hx, top - 1.0f * k), ImVec2(hx, mid), hook, 1.2f * k);
                    drawList->AddLine(ImVec2(hx, mid), ImVec2(hx + 7.0f * k, mid), hook, 1.2f * k);
                    x += hookRoom;
                }
                for (const Segment& segment : lines[i])
                {
                    const char* text = segment.text.c_str();
                    drawList->AddText(font, size, ImVec2(std::floor(x) + 1.0f, textY + 2.0f), IM_COL32(0, 0, 0, static_cast<int>(70 * alpha)), text);
                    drawList->AddText(font, size, ImVec2(std::floor(x) + 1.0f, textY + 1.0f), IM_COL32(0, 0, 0, static_cast<int>(190 * alpha)), text);
                    drawList->AddText(font, size, ImVec2(std::floor(x), textY), LogColor(segment.code, accentColor, alpha), text);
                    x += font->CalcTextSizeA(size, FLT_MAX, 0.0f, text).x;
                }
            }
            y += (height + 2.0f * k) * collapse;
        }
    }

    float Watermark(const Fonts& fonts, ImU32 accentColor, const char* brand, int ping, ImTextureID logo, ImVec2 logoSize)
    {
        ImFont* titleFont = fonts.indicator;
        ImFont* lineFont  = fonts.indicatorValue;
        if (!titleFont || !lineFont)
            return 0.0f;

        const ImGuiIO& io = ImGui::GetIO();
        constexpr float SIZE = 0.85f; // the watermark a size under the indicators: chrome, not information
        const float k = std::fmax(io.DisplaySize.y / 1080.0f, 1.0f) * SIZE; // the indicators' scale, times SIZE
        const float h = std::floor(40.0f * k), r = h * 0.5f;
        // the pills' fonts drawn a size down: the watermark is chrome, the indicators are information
        const float titleSize = titleFont->FontSize * 0.78f * SIZE, lineSize = lineFont->FontSize * 0.9f * SIZE;
        const ImU32 white = IM_COL32(245, 247, 250, 255);
        const auto width = [](ImFont* font, float size, const char* text) { return font->CalcTextSizeA(size, FLT_MAX, 0.0f, text).x; };

        // the name up to its first dot, in capitals
        const char* dot = std::strchr(brand, '.');
        char word[32];
        std::snprintf(word, sizeof(word), "%.*s", dot ? static_cast<int>(dot - brand) : static_cast<int>(std::strlen(brand)), brand);
        for (char* c = word; *c; ++c)
            *c = static_cast<char>(std::toupper(static_cast<unsigned char>(*c)));

        // the frame rate read twice a second, so the digits don't churn
        static float fpsShown = 0.0f, fpsTimer = 0.0f;
        fpsTimer -= io.DeltaTime;
        if (fpsTimer <= 0.0f) { fpsShown = io.Framerate; fpsTimer = 0.5f; }
        char pingText[16], fpsText[16], clock[16];
        if (ping >= 0) std::snprintf(pingText, sizeof(pingText), "%d ms", ping);
        else           std::snprintf(pingText, sizeof(pingText), "offline");
        std::snprintf(fpsText, sizeof(fpsText), "%d fps", static_cast<int>(fpsShown + 0.5f));
        BuildClock(clock, static_cast<int>(sizeof(clock)));

        enum class Glyph { Ping, Fps, Clock };
        struct Segment { Glyph glyph; const char* text; };
        const Segment segments[] = { { Glyph::Ping, pingText }, { Glyph::Fps, fpsText }, { Glyph::Clock, clock } };

        // the layout, left to right: mark, divider, name, then the stats in an inset capsule
        const float side = 15.0f * k, gap = 12.0f * k, iconSize = 12.0f * k, iconGap = 6.0f * k, capsulePad = 10.0f * k;
        const float markHeight = 16.0f * k;
        float markWidth = 150.0f * markHeight / 70.0f;
        if (logo && logoSize.x > 0.0f && logoSize.y > 0.0f)
            markWidth = logoSize.x * markHeight / logoSize.y;
        const float brandWidth = width(titleFont, titleSize, word);
        float capsuleWidth = capsulePad * 2.0f;
        for (int i = 0; i < 3; ++i)
            capsuleWidth += iconSize + iconGap + width(lineFont, lineSize, segments[i].text) + (i < 2 ? gap : 0.0f);
        const float target = side + markWidth + gap + 1.0f + gap + brandWidth + gap + capsuleWidth + 6.0f * k;

        // the width eases like the indicator pills, so a new digit count doesn't snap the shape
        static float shownWidth = 0.0f;
        shownWidth = shownWidth <= 0.0f ? target : shownWidth + (target - shownWidth) * (1.0f - std::exp(-io.DeltaTime * 20.0f));

        const float right = std::floor(io.DisplaySize.x - 28.0f * k);
        const float top   = std::floor(14.0f * k); // a little nearer the screen's top edge
        const float midY  = top + r;
        const ImVec2 p0(right - shownWidth, top), p1(right, top + h);
        ImDrawList* drawList = ImGui::GetForegroundDrawList();

        // The toast, drawn before the watermark so it starts hidden behind it: out and down under it, a moment there,
        // then fading as it slides back up. Its bottom is handed back, so the keybind list under it moves with it
        float toastBottom = 0.0f;
        {
            constexpr float IN = 0.35f, HOLD = 2.2f, OUT = 0.45f;
            const float age = static_cast<float>(ImGui::GetTime()) - toastStart;
            if (toastText[0] && age >= 0.0f && age < IN + HOLD + OUT)
            {
                float slide = 1.0f, alpha = 1.0f;
                if (age < IN)
                {
                    const float t = age / IN;
                    slide = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t); // ease out
                }
                else if (age > IN + HOLD)
                {
                    const float t = (age - IN - HOLD) / OUT;
                    slide = alpha = 1.0f - t * t * (3.0f - 2.0f * t); // smoothstep back
                }

                const float tickRoom = 18.0f * k, pad = 12.0f * k, toastHeight = h * 0.86f;
                const float toastWidth = pad + tickRoom + width(lineFont, lineSize, toastText) + pad;
                const float hiddenTop = top + (h - toastHeight) * 0.5f, shownTop = top + h + 6.0f * k;
                const float toastTop = std::floor(hiddenTop + (shownTop - hiddenTop) * slide);
                const ImVec2 t0(right - toastWidth, toastTop), t1(right, toastTop + toastHeight);
                Glass(drawList, t0, t1, accentColor, alpha, k, 245);

                // a tick in an accent disc, then the message
                const ImVec2 disc(t0.x + pad + 6.0f * k, (t0.y + t1.y) * 0.5f);
                const ImU32  tint = (accentColor & 0x00FFFFFFu) | (static_cast<ImU32>(255 * alpha) << 24);
                drawList->AddCircleFilled(disc, 6.5f * k, tint, 20);
                const ImU32 tickColor = IM_COL32(255, 255, 255, static_cast<int>(255 * alpha));
                drawList->AddLine(ImVec2(disc.x - 3.0f * k, disc.y + 0.2f * k), ImVec2(disc.x - 0.8f * k, disc.y + 2.4f * k), tickColor, 1.6f * k);
                drawList->AddLine(ImVec2(disc.x - 0.8f * k, disc.y + 2.4f * k), ImVec2(disc.x + 3.2f * k, disc.y - 2.4f * k), tickColor, 1.6f * k);
                const ImVec2 textAt(std::floor(t0.x + pad + tickRoom), std::floor((t0.y + t1.y - lineSize) * 0.5f));
                drawList->AddText(lineFont, lineSize, ImVec2(textAt.x + 1.0f * k, textAt.y + 1.0f * k), IM_COL32(0, 0, 0, static_cast<int>(140 * alpha)), toastText);
                drawList->AddText(lineFont, lineSize, textAt, IM_COL32(255, 255, 255, static_cast<int>(235 * alpha)), toastText);
                if (slide > 0.0f)
                    toastBottom = t1.y;
            }
        }

        Glass(drawList, p0, p1, accentColor, 1.0f, k, 245);

        const auto shadowed = [&](ImFont* font, float size, ImVec2 at, ImU32 color, const char* text) {
            drawList->AddText(font, size, ImVec2(at.x + 1.0f * k, at.y + 1.0f * k), IM_COL32(0, 0, 0, 140), text);
            drawList->AddText(font, size, at, color, text);
        };

        // the mark, or the user's logo, centred on the pill's middle
        float x = p0.x + side;
        const ImVec2 markTopLeft(std::floor(x), std::floor(midY - markHeight * 0.5f));
        if (logo && logoSize.x > 0.0f && logoSize.y > 0.0f)
            drawList->AddImage(logo, markTopLeft, ImVec2(markTopLeft.x + markWidth, markTopLeft.y + markHeight));
        else
            Mark(drawList, markTopLeft, markHeight / 70.0f, accentColor);
        x += markWidth + gap;
        drawList->AddLine(ImVec2(std::floor(x) + 0.5f, midY - h * 0.24f), ImVec2(std::floor(x) + 0.5f, midY + h * 0.24f), IM_COL32(255, 255, 255, 30), 1.0f);
        x += 1.0f + gap;

        shadowed(titleFont, titleSize, ImVec2(std::floor(x), std::floor(midY - titleSize * 0.5f)), white, word);
        x += brandWidth + gap;

        // the stats in a darker inset capsule
        const ImVec2 c0(std::floor(x), top + 6.0f * k), c1(std::floor(x + capsuleWidth), top + h - 6.0f * k);
        const float capsuleRadius = (c1.y - c0.y) * 0.5f;
        drawList->AddRectFilled(c0, c1, IM_COL32(0, 0, 0, 90), capsuleRadius);
        drawList->AddRect(c0, c1, IM_COL32(255, 255, 255, 14), capsuleRadius, 0, 1.0f);
        x = c0.x + capsulePad;

        const float w = 1.5f * k;
        const float textY = std::floor(midY - lineSize * 0.5f);
        for (int i = 0; i < 3; ++i)
        {
            const Segment& segment = segments[i];
            const ImVec2 ic(x + iconSize * 0.5f, midY);
            const float s = iconSize * 0.5f;
            switch (segment.glyph)
            {
            case Glyph::Ping: // signal: three arcs over a dot
                for (int arc = 1; arc <= 3; ++arc)
                {
                    drawList->PathArcTo(ImVec2(ic.x, ic.y + s * 0.65f), s * 0.42f * arc, -IM_PI * 0.75f, -IM_PI * 0.25f, 12);
                    drawList->PathStroke(accentColor, 0, w);
                }
                drawList->AddCircleFilled(ImVec2(ic.x, ic.y + s * 0.65f), 1.4f * k, accentColor, 10);
                break;
            case Glyph::Fps: // pulse line
            {
                const ImVec2 points[] = { ImVec2(ic.x - s, ic.y), ImVec2(ic.x - s * 0.45f, ic.y), ImVec2(ic.x - s * 0.15f, ic.y - s * 0.8f),
                                          ImVec2(ic.x + s * 0.2f, ic.y + s * 0.8f), ImVec2(ic.x + s * 0.5f, ic.y), ImVec2(ic.x + s, ic.y) };
                drawList->AddPolyline(points, 6, accentColor, 0, w);
                break;
            }
            case Glyph::Clock:
                drawList->AddCircle(ic, s * 0.92f, accentColor, 24, w);
                drawList->AddLine(ic, ImVec2(ic.x, ic.y - s * 0.55f), accentColor, w);
                drawList->AddLine(ic, ImVec2(ic.x + s * 0.4f, ic.y + s * 0.25f), accentColor, w);
                break;
            }
            x += iconSize + iconGap;
            shadowed(lineFont, lineSize, ImVec2(std::floor(x), textY), white, segment.text);
            x += width(lineFont, lineSize, segment.text) + gap;
        }

        return std::fmax(p1.y, toastBottom) + Scaled(6.0f);
    }

    namespace
    {
        // where a list sits; x < 0 means its default spot. Loaded from and saved to its own file
        struct ListPlace
        {
            ImVec2 placed{ -1.0f, -1.0f };
            bool   loaded = false, dragging = false;
            ImVec2 grab;
            float  shown = 0.0f, height = 0.0f, width = 0.0f; // eased: the card fades, grows and narrows toward its rows
            int    lastCount = 0;                             // the rows it had, kept up while it fades out: copies, as
            char   lastNames[MAX_ROWS][64]{};                 // a spectator's name lives only as long as the frame
            char   lastStates[MAX_ROWS][16]{};                // (all of MAX_ROWS: 16 dropped engaged binds 17 to 32)
            const char* nameOf[MAX_ROWS]{};
            const char* stateOf[MAX_ROWS]{};
        };

        // Text that reads on any background: a dark outline all round instead of a drop shadow
        void OutlinedText(ImDrawList* drawList, ImFont* font, ImVec2 position, const char* text, ImU32 color, float alpha)
        {
            const float shown = alpha * (((color >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f);
            const ImU32 edge = IM_COL32(0, 0, 0, static_cast<int>(120.0f * shown));
            static constexpr float AROUND[4][2] = { { -1, 0 }, { 1, 0 }, { 0, -1 }, { 0, 1 } };
            for (const auto& offset : AROUND)
                drawList->AddText(font, font->FontSize, ImVec2(position.x + offset[0], position.y + offset[1]), edge, text);
            drawList->AddText(font, font->FontSize, position, WithAlpha(color, shown), text);
        }

        /*
         * A HUD list: the accent bar, a dark header box with the title centred in lower case, then the rows on
         * nothing at all, name on the left and its state on the right, text shadowed so it reads on the world.
         * Shown with no rows only while `movable` (menu open), so the header can be grabbed and dragged.
         */
        void DrawList(ImFont* font, ImFont* smallFont, ImU32 accentColor, ImVec2 defaultTopLeft, const char* title, const char* const* names,
                      const char* const* states, int count, bool movable, const char* positionFile, ListPlace& place)
        {
            if (!place.loaded)
            {
                place.loaded = true;
                if (FILE* file = std::fopen(positionFile, "r"))
                {
                    if (std::fscanf(file, "%f %f", &place.placed.x, &place.placed.y) != 2)
                        place.placed = ImVec2(-1.0f, -1.0f);
                    std::fclose(file);
                }
            }
            // the card fades in with its first row and out after its last; while it fades out it keeps those rows
            const bool  wanted = count > 0 || movable;
            const float ease = 1.0f - std::exp(-ImGui::GetIO().DeltaTime * 14.0f);
            place.shown += ((wanted ? 1.0f : 0.0f) - place.shown) * ease;
            if (!wanted && place.shown < 0.02f)
            {
                place.shown = 0.0f;
                place.lastCount = 0;
                return;
            }
            if (count > 0 || movable)
            {
                place.lastCount = count < MAX_ROWS ? count : MAX_ROWS;
                for (int i = 0; i < place.lastCount; ++i)
                {
                    std::snprintf(place.lastNames[i], sizeof place.lastNames[i], "%s", names[i] ? names[i] : "");
                    std::snprintf(place.lastStates[i], sizeof place.lastStates[i], "%s", states && states[i] ? states[i] : "");
                }
            }
            for (int i = 0; i < MAX_ROWS; ++i)
                place.nameOf[i] = place.lastNames[i], place.stateOf[i] = place.lastStates[i];
            names = place.nameOf;
            states = place.stateOf;
            count = place.lastCount;
            const float alpha = place.shown;

            const float barHeight = std::floor(Scaled(BAR_HEIGHT));
            const float rowHeight = RowHeight(font) + Scaled(2.0f);
            const float sidePad   = Scaled(12.0f);
            const float tracking  = Scaled(1.5f); // the menu's card titles: small caps, spaced out
            const auto  textWidth = [font](const char* text) { return font->CalcTextSizeA(font->FontSize, FLT_MAX, 0.0f, text).x; };
            const auto  smallWidth = [smallFont](const char* text) { return smallFont->CalcTextSizeA(smallFont->FontSize, FLT_MAX, 0.0f, text).x; };
            const auto  spaced = [&](ImDrawList* list, ImVec2 at, const char* text, ImU32 color) {
                for (const char* c = text; *c; ++c)
                {
                    const char glyph[2] = { *c, 0 };
                    list->AddText(smallFont, smallFont->FontSize, at, color, glyph);
                    at.x += smallWidth(glyph) + tracking;
                }
            };

            const float headerWidth = smallWidth(title) + tracking * static_cast<float>(std::strlen(title));
            float widest = headerWidth + sidePad * 2.0f;
            for (int i = 0; i < count; ++i)
            {
                const bool hasState = states && states[i] && states[i][0];
                const float row = sidePad * 2.0f + textWidth(names[i]) + (hasState ? Scaled(24.0f) + textWidth(states[i]) : 0.0f);
                widest = row > widest ? row : widest;
            }
            const float width = std::floor(widest > Scaled(170.0f) ? widest : Scaled(170.0f));

            const ImGuiIO& io = ImGui::GetIO();
            ImVec2 topLeft = place.placed.x >= 0.0f ? place.placed
                : ImVec2(std::floor(defaultTopLeft.x < 0.0f ? io.DisplaySize.x - Scaled(MARGIN) - width : defaultTopLeft.x), std::floor(defaultTopLeft.y));
            // a saved spot from a bigger resolution: kept on screen so its header can still be grabbed
            if (place.placed.x >= 0.0f && io.DisplaySize.x > 0.0f)
            {
                topLeft.x = std::clamp(topLeft.x, 0.0f, (std::max)(0.0f, io.DisplaySize.x - width));
                topLeft.y = std::clamp(topLeft.y, 0.0f, (std::max)(0.0f, io.DisplaySize.y - barHeight));
            }

            // drag by the header while the menu is open; saved on release
            const float headerBottom = topLeft.y + barHeight + rowHeight;
            const bool  overHeader = io.MousePos.x >= topLeft.x && io.MousePos.x <= topLeft.x + width &&
                                     io.MousePos.y >= topLeft.y && io.MousePos.y <= headerBottom;
            if (movable && !place.dragging && overHeader && ImGui::IsMouseClicked(0))
            {
                place.dragging = true;
                place.grab = ImVec2(io.MousePos.x - topLeft.x, io.MousePos.y - topLeft.y);
            }
            if (place.dragging)
            {
                if (movable && io.MouseDown[0])
                {
                    topLeft.x = std::floor(std::fmax(0.0f, std::fmin(io.MousePos.x - place.grab.x, io.DisplaySize.x - width)));
                    topLeft.y = std::floor(std::fmax(0.0f, std::fmin(io.MousePos.y - place.grab.y, io.DisplaySize.y - barHeight - rowHeight)));
                    place.placed = topLeft;
                }
                else
                {
                    place.dragging = false;
                    if (FILE* file = std::fopen(positionFile, "w"))
                    {
                        std::fprintf(file, "%.0f %.0f\n", place.placed.x, place.placed.y);
                        std::fclose(file);
                    }
                }
            }

            // the card eases toward its size: rows slide in and out under the header instead of popping
            const float targetHeight = barHeight + rowHeight * (count + 1) + (count > 0 ? Scaled(6.0f) : Scaled(2.0f));
            place.height = place.height <= 0.0f ? targetHeight : place.height + (targetHeight - place.height) * ease;
            place.width  = place.width <= 0.0f ? width : place.width + (width - place.width) * ease;
            const float k = Scaled(1.0f), radius = Scaled(9.0f);
            const float right = std::floor(topLeft.x + place.width), bottom = std::floor(topLeft.y + place.height);
            const ImVec2 p0(topLeft.x, topLeft.y), p1(right, bottom);

            ImDrawList* drawList = ImGui::GetForegroundDrawList();
            // a soft shadow under the card
            for (int ring = 8; ring >= 1; --ring)
            {
                const float grow = ring * 1.2f * k;
                drawList->AddRectFilled(ImVec2(p0.x - grow, p0.y - grow + 3.0f * k), ImVec2(p1.x + grow, p1.y + grow + 3.0f * k),
                                        IM_COL32(0, 0, 0, static_cast<int>(10 * alpha)), radius + grow);
            }
            // frosted glass: dark, a little of the accent from the left, a sheen fading down from the top edge
            const ImU32 dark = IM_COL32(13, 15, 21, 255);
            const int   glassStart = drawList->VtxBuffer.Size;
            drawList->AddRectFilled(p0, p1, IM_COL32(255, 255, 255, static_cast<int>(222 * alpha)), radius);
            ImGui::ShadeVertsLinearColorGradientKeepAlpha(drawList, glassStart, drawList->VtxBuffer.Size,
                p0, ImVec2(p1.x, p1.y), Mix(dark, accentColor, 0.12f), dark);
            const float titleBottom = topLeft.y + barHeight + rowHeight; // after a drag moved it
            const int   sheenStart = drawList->VtxBuffer.Size;
            drawList->AddRectFilled(ImVec2(p0.x + 1.0f, p0.y + 1.0f), ImVec2(p1.x - 1.0f, titleBottom), IM_COL32(255, 255, 255, 255),
                                    radius - 1.0f, ImDrawFlags_RoundCornersTop);
            for (int v = sheenStart; v < drawList->VtxBuffer.Size; ++v)
            {
                const float t = std::fmin(std::fmax((drawList->VtxBuffer[v].pos.y - p0.y) / (titleBottom - p0.y), 0.0f), 1.0f);
                drawList->VtxBuffer[v].col = IM_COL32(255, 255, 255, static_cast<int>(16.0f * alpha * (1.0f - t)));
            }
            // the accent along the top, glowing down a little, and a faint line under the title
            const float midX = std::floor((p0.x + p1.x) * 0.5f);
            const auto  fadeLine = [&](float top, float bottomY, float strength) {
                const ImU32 solid = WithAlpha(accentColor, strength * alpha), clear = WithAlpha(accentColor, 0.0f);
                drawList->AddRectFilledMultiColor(ImVec2(p0.x + radius, top), ImVec2(midX, bottomY), clear, solid, solid, clear);
                drawList->AddRectFilledMultiColor(ImVec2(midX, top), ImVec2(p1.x - radius, bottomY), solid, clear, clear, solid);
            };
            fadeLine(p0.y + 1.0f, p0.y + 1.0f + Scaled(2.0f), 1.0f);
            const int glowStart = drawList->VtxBuffer.Size;
            fadeLine(p0.y + 1.0f + Scaled(2.0f), p0.y + Scaled(12.0f), 0.18f);
            for (int v = glowStart; v < drawList->VtxBuffer.Size; ++v) // the glow fades downward too
                if (drawList->VtxBuffer[v].pos.y > p0.y + Scaled(6.0f))
                    drawList->VtxBuffer[v].col &= 0x00FFFFFFu;
            if (count > 0)
                drawList->AddLine(ImVec2(p0.x + sidePad, titleBottom), ImVec2(p1.x - sidePad, titleBottom),
                                  IM_COL32(255, 255, 255, static_cast<int>(18 * alpha)));
            drawList->AddRect(p0, p1, IM_COL32(255, 255, 255, static_cast<int>(26 * alpha)), radius, 0, 1.0f);

            const float barBottom = topLeft.y + barHeight;
            spaced(drawList, ImVec2(std::floor(topLeft.x + sidePad), std::floor(barBottom + (rowHeight - smallFont->FontSize) * 0.5f)), title,
                   WithAlpha(Hex(0x9AA0AB), alpha));

            // the rows, clipped to the card as it grows, each fading in as the card reaches it
            drawList->PushClipRect(ImVec2(p0.x, titleBottom), ImVec2(p1.x, p1.y - 1.0f), true);
            for (int i = 0; i < count; ++i)
            {
                const float rowTop = titleBottom + Scaled(3.0f) + rowHeight * static_cast<float>(i);
                const float reach = std::fmin(std::fmax((bottom - rowTop) / rowHeight, 0.0f), 1.0f);
                const float textY = rowTop + (rowHeight - font->FontSize) * 0.5f;
                OutlinedText(drawList, font, ImVec2(topLeft.x + sidePad, textY), names[i], Hex(0xE6EAF2), alpha * reach);
                // the state: the plain word in the row's own font, grey and dimmer than the name
                if (states && states[i] && states[i][0])
                    drawList->AddText(font, font->FontSize, ImVec2(std::floor(right - sidePad - textWidth(states[i])), textY),
                                      WithAlpha(Hex(0x7C8494), alpha * reach), states[i]);
            }
            drawList->PopClipRect();
        }
    }

    void Keybinds(const Fonts& fonts, ImU32 accentColor, float topY, bool movable)
    {
        static ListPlace place;
        ImFont* font = fonts.body;
        if (!font)
            return;

        // engaged, not merely bound: a Toggle latched on or a Hold's key down
        const char* names[MAX_ROWS] = {};
        const char* states[MAX_ROWS] = {};
        int count = 0;
        for (int i = 0; i < hotkeys::Count() && count < MAX_ROWS; ++i)
        {
            const Hotkey* hotkey = hotkeys::At(i);
            if (!hotkey || !hotkey->control || !hotkey->engaged)
                continue;
            names[count]  = hotkey->control->label;
            states[count] = hotkey->mode == HotkeyMode::Toggle ? "toggled" : "holding";
            ++count;
        }
        DrawList(font, fonts.groupHeader ? fonts.groupHeader : font, accentColor, ImVec2(-1.0f, topY), "KEYBINDS", names, states, count,
                 movable, "vintage_keybinds.txt", place);
    }

    void Spectators(const Fonts& fonts, ImU32 accentColor, float topY, const char* const* names, int count, bool movable)
    {
        static ListPlace place;
        ImFont* font = fonts.body;
        if (!font)
            return;
        DrawList(font, fonts.groupHeader ? fonts.groupHeader : font, accentColor, ImVec2(-1.0f, topY), "SPECTATORS", names, nullptr,
                 count < MAX_ROWS ? count : MAX_ROWS,
                 movable, "vintage_spectators.txt", place);
    }

    void Arrows(ImU32 accentColor, float realFromView, float fakeFromView, bool shown)
    {
        const ImGuiIO& io = ImGui::GetIO();
        const float k = std::fmax(io.DisplaySize.y / 1080.0f, 1.0f);
        const float follow = 1.0f - std::exp(-io.DeltaTime * 18.0f);

        // eased the short way round, so a flick sweeps instead of jumping and -179 to 179 doesn't go the long way
        static float real = 0.0f, fake = 0.0f, alpha = 0.0f;
        constexpr float TURN = 6.2831853f;
        const float toRadians = TURN / 360.0f;
        if (alpha <= 0.0f)
            real = realFromView * toRadians, fake = fakeFromView * toRadians; // appearing: start where they are
        real += std::remainder(realFromView * toRadians - real, TURN) * follow;
        fake += std::remainder(fakeFromView * toRadians - fake, TURN) * follow;
        alpha += ((shown ? 1.0f : 0.0f) - alpha) * follow;
        if (alpha < 0.01f)
        {
            alpha = 0.0f;
            return;
        }

        const ImVec2 centre(std::floor(io.DisplaySize.x * 0.5f), std::floor(io.DisplaySize.y * 0.5f));
        ImDrawList* drawList = ImGui::GetBackgroundDrawList();
        // straight ahead is up the screen; yaw grows to the left
        const auto arrow = [&](float angle, float radius, ImU32 color, bool solid) {
            const ImVec2 out(-std::sin(angle), -std::cos(angle)), across(-out.y, out.x);
            const float length = 12.0f * k, half = 6.5f * k;
            const ImVec2 base(centre.x + out.x * radius, centre.y + out.y * radius);
            const ImVec2 tip(base.x + out.x * length, base.y + out.y * length);
            const ImVec2 left(base.x + across.x * half, base.y + across.y * half), right(base.x - across.x * half, base.y - across.y * half);
            const ImU32 shade = IM_COL32(0, 0, 0, static_cast<int>(150 * alpha));
            if (solid)
            {
                drawList->AddTriangle(tip, left, right, shade, 3.0f * k); // dark edge, so it reads on bright walls
                drawList->AddTriangleFilled(tip, left, right, WithAlpha(color, alpha));
            }
            else
            {
                drawList->AddTriangle(tip, left, right, shade, 3.6f * k);
                drawList->AddTriangle(tip, left, right, WithAlpha(color, alpha), 1.6f * k);
            }
        };
        // the fake a step further out, so the two stay apart when they point the same way
        arrow(fake, 46.0f * k, IM_COL32(235, 238, 244, 255), false);
        arrow(real, 30.0f * k, accentColor, true);
    }

    void Indicators(const Fonts& fonts, const IndicatorRow* rows, int count)
    {
        ImFont* titleFont = fonts.indicator;
        ImFont* valueFont = fonts.indicatorValue;
        if (!titleFont || !valueFont)
            return;

        struct Shown { float pill = 0.0f, value = 0.0f, width = 0.0f; float colour[3] = { -1.0f, 0.0f, 0.0f }; std::string text; };
        static std::map<std::string, Shown> shown;

        const ImGuiIO& io = ImGui::GetIO();
        const float k  = std::fmax(io.DisplaySize.y / 1080.0f, 1.0f);
        // frame-rate independent easing toward the target: about 90% of the way in 0.2 s
        const float follow = 1.0f - std::exp(-io.DeltaTime * 12.0f);
        const float h = std::floor(53.0f * k), r = h * 0.5f;
        const float x = 28.0f * k;
        float y = std::floor(io.DisplaySize.y * 0.6778f - 250.0f * k);
        ImDrawList* drawList = ImGui::GetBackgroundDrawList();

        const auto shadowedText = [&](ImFont* font, ImVec2 at, ImU32 color, float alpha, const char* text) {
            drawList->AddText(font, font->FontSize, ImVec2(at.x + 1.0f * k, at.y + 1.0f * k), IM_COL32(0, 0, 0, static_cast<int>(150 * alpha)), text);
            drawList->AddText(font, font->FontSize, at, WithAlpha(color, alpha), text);
        };

        // the line icons, about 14 px across at 1080p, in white
        const auto icon = [&](const IndicatorRow& row, ImVec2 c, float alpha) {
            const ImU32 ink = IM_COL32(245, 247, 250, static_cast<int>(240 * alpha));
            const float s = 8.25f * k, w = 2.0f * k;
            const auto line = [&](float x0, float y0, float x1, float y1) {
                drawList->AddLine(ImVec2(c.x + x0 * s, c.y + y0 * s), ImVec2(c.x + x1 * s, c.y + y1 * s), ink, w);
            };
            const std::string id = row.id;
            if (row.glyph[0] && fonts.weaponIcons) {
                ImFont* glyphs = fonts.weaponIcons;
                const float size = 22.0f * k;
                const ImVec2 extent = glyphs->CalcTextSizeA(size, FLT_MAX, 0.0f, row.glyph);
                drawList->AddText(glyphs, size, ImVec2(std::floor(c.x - extent.x * 0.5f), std::floor(c.y - extent.y * 0.5f)), ink, row.glyph);
            }
            else if (id == "lby") { // clock
                drawList->AddCircle(c, s, ink, 24, w);
                line(0.0f, 0.0f, 0.0f, -0.65f);
                line(0.0f, 0.0f, 0.45f, 0.3f);
            }
            else if (id == "lc") { // a chain link, struck through like the hide shots eye: the link to our old positions cut
                for (const float sign : { -1.0f, 1.0f }) { // two short links on the diagonal, apart
                    const ImVec2 centre(c.x + 0.5f * sign * s, c.y - 0.5f * sign * s);
                    const float ca = std::cos(-IM_PI * 0.25f), sa = std::sin(-IM_PI * 0.25f), half = 0.2f * s, radius = 0.27f * s;
                    ImVec2 path[50];
                    int count = 0;
                    for (int i = 0; i <= 24; ++i) {
                        const float t = -IM_PI * 0.5f + IM_PI * i / 24.0f;
                        const float px = half + radius * std::cos(t), py = radius * std::sin(t);
                        path[count++] = ImVec2(centre.x + px * ca - py * sa, centre.y + px * sa + py * ca);
                    }
                    for (int i = 0; i <= 24; ++i) {
                        const float t = IM_PI * 0.5f + IM_PI * i / 24.0f;
                        const float px = -half + radius * std::cos(t), py = radius * std::sin(t);
                        path[count++] = ImVec2(centre.x + px * ca - py * sa, centre.y + px * sa + py * ca);
                    }
                    drawList->AddPolyline(path, count, ink, ImDrawFlags_Closed, w);
                }
                line(-0.42f, -0.42f, 0.42f, 0.42f);
            }
            else if (id == "side") { // arrow the way the anti-aim faces
                const char side = row.title[0];
                const float dx = side == 'L' ? -1.0f : side == 'R' ? 1.0f : 0.0f, dy = side == 'B' ? 1.0f : 0.0f;
                const float px = -dy, py = dx;
                drawList->AddTriangleFilled(ImVec2(c.x + dx * s, c.y + dy * s),
                    ImVec2(c.x + (-dx * 0.6f + px * 0.85f) * s, c.y + (-dy * 0.6f + py * 0.85f) * s),
                    ImVec2(c.x + (-dx * 0.6f - px * 0.85f) * s, c.y + (-dy * 0.6f - py * 0.85f) * s), ink);
            }
            else if (id == "dmg") { // crosshair
                drawList->AddCircle(c, s * 0.65f, ink, 24, w);
                line(0.0f, -1.15f, 0.0f, -0.35f); line(0.0f, 0.35f, 0.0f, 1.15f);
                line(-1.15f, 0.0f, -0.35f, 0.0f); line(0.35f, 0.0f, 1.15f, 0.0f);
            }
            else if (id == "dt") { // two chevrons in a ring: two shots, fast
                drawList->AddCircle(c, s, ink, 32, w);
                line(-0.5f, -0.38f, -0.12f, 0.0f); line(-0.12f, 0.0f, -0.5f, 0.38f);
                line(0.05f, -0.38f, 0.43f, 0.0f); line(0.43f, 0.0f, 0.05f, 0.38f);
            }
            else if (id == "hs") { // eye, struck through
                drawList->AddEllipse(c, ImVec2(s, s * 0.55f), ink, 0.0f, 24, w);
                drawList->AddCircleFilled(c, 0.25f * s, ink, 12);
                line(-0.85f, 0.85f, 0.85f, -0.85f);
            }
            else if (id == "fd") { // head and shoulders ducked under a line, an arrow pushing down
                line(-1.0f, -0.2f, 1.0f, -0.2f);
                line(0.0f, -1.05f, 0.0f, -0.5f);
                line(-0.22f, -0.72f, 0.0f, -0.5f); line(0.22f, -0.72f, 0.0f, -0.5f);
                drawList->AddCircle(ImVec2(c.x, c.y + 0.3f * s), 0.3f * s, ink, 20, w);
                drawList->PathArcTo(ImVec2(c.x, c.y + 1.15f * s), 0.62f * s, IM_PI, IM_PI * 2.0f, 16);
                drawList->PathStroke(ink, 0, w);
            }
            else if (id == "baim") { // body
                drawList->AddCircleFilled(ImVec2(c.x, c.y - 0.7f * s), 0.3f * s, ink, 16);
                line(0.0f, -0.35f, 0.0f, 0.4f);
                line(-0.6f, -0.1f, 0.6f, -0.1f);
                line(0.0f, 0.4f, -0.45f, 1.05f); line(0.0f, 0.4f, 0.45f, 1.05f);
            }
            else { // atom
                drawList->AddCircleFilled(c, 0.25f * s, ink, 12);
                drawList->AddEllipse(c, ImVec2(s, s * 0.4f), ink, 0.6f, 24, w * 0.8f);
                drawList->AddEllipse(c, ImVec2(s, s * 0.4f), ink, -0.6f, 24, w * 0.8f);
            }
        };

        for (int i = 0; i < count; ++i)
        {
            const IndicatorRow& row = rows[i];
            Shown& state = shown[row.id];
            // the state colour eases toward its target, so a colour that changes (the bomb's heat, a defuse turning
            // green) blends instead of snapping
            const bool firstFrame = state.colour[0] < 0.0f;
            for (int channel = 0; channel < 3; ++channel)
            {
                const float target = static_cast<float>((row.color >> (channel * 8)) & 0xFF);
                state.colour[channel] = firstFrame ? target : state.colour[channel] + (target - state.colour[channel]) * follow;
            }
            const ImU32 colour = IM_COL32(static_cast<int>(state.colour[0] + 0.5f), static_cast<int>(state.colour[1] + 0.5f),
                                          static_cast<int>(state.colour[2] + 0.5f), (row.color >> IM_COL32_A_SHIFT) & 0xFF);
            const bool hasValue = row.enabled && row.value[0];
            if (row.value[0])
                state.text = row.value;
            state.pill  += ((row.enabled ? 1.0f : 0.0f) - state.pill) * follow;
            state.value += ((hasValue ? 1.0f : 0.0f) - state.value) * follow;
            if (state.pill < 0.01f && !row.enabled)
                state.pill = 0.0f;
            if (state.pill <= 0.0f)
                continue;

            const float t = state.pill;
            const float eased = t * t * (3.0f - 2.0f * t);
            const float left = std::floor(x - 24.0f * k * (1.0f - eased));
            // the value sits under the title; the title rises to make room as the value fades in
            const float titleWidth = titleFont->CalcTextSizeA(titleFont->FontSize, FLT_MAX, 0.0f, row.title).x;
            // full width while the value shows at all: a value that flickers (LC) would otherwise hang out of a half-grown pill
            const float valueWidth = state.text.empty() || state.value < 0.01f ? 0.0f
                : valueFont->CalcTextSizeA(valueFont->FontSize, FLT_MAX, 0.0f, state.text.c_str()).x;
            const float textX = left + h + 6.0f * k;
            // the shape eases to its new width, faster than the fades (about 90% in 0.12 s)
            const float targetWidth = textX - left + std::fmax(titleWidth, valueWidth) + 18.0f * k;
            state.width = state.width <= 0.0f ? targetWidth
                : state.width + (targetWidth - state.width) * (1.0f - std::exp(-io.DeltaTime * 20.0f));
            const float width = state.width;
            const ImVec2 p0(left, y), p1(left + width, y + h);

            // 50% opaque, more see-through than the default fill (215, 84%); a lighter, wider shadow
            Glass(drawList, p0, p1, colour, eased, k, 128, 1.3f, 0.6f, HudBackdrop()); // with the game frame blurred behind it

            // the icon well, the icon on top
            const ImVec2 c(left + r, y + r);
            IconWell(drawList, c, r - 7.7f * k, colour, eased, k);
            if (row.progress >= 0.0f)
            {
                // a timer ring around the well: a faint track, the share left drawn clockwise from the top
                const float ringRadius = r - 4.0f * k, thickness = 2.6f * k;
                drawList->AddCircle(c, ringRadius, IM_COL32(255, 255, 255, static_cast<int>(26 * eased)), 48, thickness);
                const float share = row.progress > 1.0f ? 1.0f : row.progress;
                if (share > 0.0f)
                {
                    drawList->PathArcTo(c, ringRadius, -IM_PI * 0.5f, -IM_PI * 0.5f + 2.0f * IM_PI * share, 48);
                    drawList->PathStroke(WithAlpha(colour, eased), 0, thickness);
                }
            }
            icon(row, c, eased);

            const float stacked = state.value * (state.text.empty() ? 0.0f : 1.0f);
            const float blockHeight = titleFont->FontSize + valueFont->FontSize * stacked;
            const float titleY = std::floor(y + (h - blockHeight) * 0.5f);
            shadowedText(titleFont, ImVec2(std::floor(textX), titleY), row.titleColor ? row.titleColor : colour, eased, row.title);
            if (stacked > 0.0f)
                shadowedText(valueFont, ImVec2(std::floor(textX), std::floor(titleY + titleFont->FontSize - 1.0f * k)),
                             row.valueColor, eased * stacked, state.text.c_str());

            y += (h + 8.0f * k) * eased;
        }
    }

    void NadeTags(const Fonts& fonts, ImU32 accentColor, const NadeTag* tags, int count, ImVec2 scale)
    {
        ImFont* textFont = fonts.indicatorValue;
        ImFont* iconFont = fonts.weaponIcons;
        if (!textFont || !iconFont)
            return;

        const ImGuiIO& io = ImGui::GetIO();
        const float k = std::fmax(io.DisplaySize.y / 1080.0f, 1.0f); // the indicator pills' scale
        // smaller than the pills: these sit in the world, over the map
        const float textSize = textFont->FontSize * 0.8f;
        const float line = std::floor(textSize * 1.1f);
        const float subSize = textSize * 0.85f, iconSize = 20.0f * k, dot = 3.5f * k;
        ImDrawList* drawList = ImGui::GetBackgroundDrawList();
        const auto width = [&](ImFont* font, float size, const char* text) { return font->CalcTextSizeA(size, FLT_MAX, 0.0f, text).x; };
        const auto shadowed = [&](ImFont* font, float size, ImVec2 at, ImU32 color, float alpha, const char* text) {
            drawList->AddText(font, size, ImVec2(at.x + 1.0f * k, at.y + 1.0f * k), IM_COL32(0, 0, 0, static_cast<int>(150 * alpha)), text);
            drawList->AddText(font, size, at, WithAlpha(color, alpha), text);
        };

        for (int i = 0; i < count; ++i)
        {
            const NadeTag& tag = tags[i];
            const float  alpha = tag.alpha;
            const ImVec2 at(tag.x * scale.x, tag.y * scale.y);
            const bool   spot = tag.glyph[0] != '\0';
            const float  pad = (spot ? 3.0f : 5.0f) * k, gap = (spot ? 4.0f : 5.0f) * k; // spot tags kept tight round their big icon

            // the left part: a spot's grenade icon, or the aim point's dot (the tag starts beside it)
            const float lead = spot ? width(iconFont, iconSize, tag.glyph) : dot * 2.0f;
            float widest = 0.0f;
            for (int n = 0; n < tag.lineCount; ++n)
                widest = std::fmax(widest, width(textFont, textSize, tag.lines[n]));
            if (tag.sub[0])
                widest = std::fmax(widest, width(textFont, subSize, tag.sub));
            const float textHeight = line * tag.lineCount + (tag.sub[0] ? std::floor(subSize * 1.1f) : 0.0f);
            const float h = std::floor(std::fmax(spot ? iconSize : 0.0f, textHeight) + pad * 2.0f);
            const float w = std::floor(pad + lead + gap + 1.0f + gap + widest + pad);
            const ImVec2 p0 = spot ? ImVec2(std::floor(at.x - w * 0.5f), std::floor(at.y - h))
                                   : ImVec2(std::floor(at.x - pad - dot), std::floor(at.y - h * 0.5f));
            const ImVec2 p1(p0.x + w, p0.y + h);

            // 75% fill over the blur, so the text holds on bright walls
            Glass(drawList, p0, p1, tag.color, alpha, k, 191, 1.0f, 0.6f, HudBackdrop(), std::fmin((spot ? 5.0f : 6.0f) * k, h * 0.5f));

            const float leadX = p0.x + pad;
            if (spot)
            {
                const float iconWidth = width(iconFont, iconSize, tag.glyph);
                shadowed(iconFont, iconSize, ImVec2(std::floor(leadX + (lead - iconWidth) * 0.5f), std::floor(p0.y + (h - iconSize) * 0.5f)),
                         tag.color, alpha, tag.glyph);
            }
            else
            {
                // the dot on the aim point, with a soft glow of its colour
                for (int ring = 4; ring >= 1; --ring)
                    drawList->AddCircleFilled(at, dot + ring * 1.3f * k, WithAlpha(tag.accent ? tag.accent : tag.color, 0.06f * alpha), 24);
                drawList->AddCircleFilled(at, dot + 1.0f * k, IM_COL32(0, 0, 0, static_cast<int>(140 * alpha)), 24);
                drawList->AddCircleFilled(at, dot, WithAlpha(tag.color, alpha), 24);
            }

            // the divider in a faint accent, then the lines
            const float rule = std::floor(leadX + lead + gap);
            drawList->AddLine(ImVec2(rule, p0.y + pad), ImVec2(rule, p1.y - pad), WithAlpha(tag.accent ? tag.accent : accentColor, 0.45f * alpha), 1.0f);
            float y = std::floor(p0.y + (h - textHeight) * 0.5f);
            for (int n = 0; n < tag.lineCount; ++n, y += line)
                shadowed(textFont, textSize, ImVec2(rule + 1.0f + gap, y), IM_COL32(236, 239, 244, 255), alpha, tag.lines[n]);
            if (tag.sub[0])
                shadowed(textFont, subSize, ImVec2(rule + 1.0f + gap, y), IM_COL32(160, 166, 178, 255), alpha, tag.sub);
        }
    }

    void NetInfoBar(const Fonts& fonts, const NetInfoValues& values)
    {
        ImFont* numberFont = fonts.indicator;
        ImFont* labelFont  = fonts.indicatorValue;
        if (!numberFont || !labelFont)
            return;

        const ImGuiIO& io = ImGui::GetIO();
        const float k = std::fmax(io.DisplaySize.y / 1080.0f, 1.0f);
        ImDrawList* drawList = ImGui::GetBackgroundDrawList();

        // the strip: black, alpha 200 at the centre fading to 0 300 px out each side
        const float cx = std::floor(io.DisplaySize.x * 0.5f), bottom = io.DisplaySize.y, top = bottom - std::floor(30.0f * k);
        const float reach = 300.0f * k;
        const ImU32 dark = IM_COL32(0, 0, 0, 200), clear = IM_COL32(0, 0, 0, 0);
        drawList->AddRectFilledMultiColor(ImVec2(cx - reach, top), ImVec2(cx, bottom), clear, dark, dark, clear);
        drawList->AddRectFilledMultiColor(ImVec2(cx, top), ImVec2(cx + reach, bottom), dark, clear, clear, dark);

        char numbers[4][16];
        std::snprintf(numbers[0], sizeof(numbers[0]), "%d", values.ping);
        std::snprintf(numbers[1], sizeof(numbers[1]), "%d", values.fps);
        std::snprintf(numbers[2], sizeof(numbers[2]), "%.1f", values.variance);
        std::snprintf(numbers[3], sizeof(numbers[3]), "%d", values.speed);
        const char* const labels[4] = { "ms", "fps", "var", "speed" };

        // the pills' fonts: the bold title for the number, the value face a size down for its label
        const float numberSize = numberFont->FontSize, labelSize = labelFont->FontSize * 0.8f;
        const float space = 3.0f * k, gap = 16.0f * k;
        const auto width = [](ImFont* font, float size, const char* text) { return font->CalcTextSizeA(size, FLT_MAX, 0.0f, text).x; };
        float total = gap * 3.0f;
        for (int i = 0; i < 4; ++i)
            total += width(numberFont, numberSize, numbers[i]) + space + width(labelFont, labelSize, labels[i]);

        const auto shadowed = [&](ImFont* font, float size, ImVec2 at, ImU32 color, const char* text) {
            drawList->AddText(font, size, ImVec2(at.x + 1.0f * k, at.y + 1.0f * k), IM_COL32(0, 0, 0, 150), text);
            drawList->AddText(font, size, at, color, text);
        };
        const float numberY = std::floor(top + (bottom - top - numberSize) * 0.5f);
        const float labelY  = std::floor(numberY + numberSize - labelSize - 1.0f * k); // bottoms lined up
        float x = std::floor(cx - total * 0.5f);
        for (int i = 0; i < 4; ++i)
        {
            shadowed(numberFont, numberSize, ImVec2(x, numberY), values.color, numbers[i]);
            x += width(numberFont, numberSize, numbers[i]) + space;
            shadowed(labelFont, labelSize, ImVec2(std::floor(x), labelY), IM_COL32(255, 255, 255, 235), labels[i]);
            x = std::floor(x + width(labelFont, labelSize, labels[i]) + gap);
        }
    }
}
