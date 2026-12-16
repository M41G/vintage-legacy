#include "hud.h"
#include "defs.h"
#include "fonts.h"
#include "hotkeys.h"
#include "style.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <map>
#include <string>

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
                std::strftime(out, static_cast<std::size_t>(outSize), "%H:%M:%S", &local);
        }
    }

    float Watermark(const Fonts& fonts, ImU32 accentColor, const char* brand, const char* user)
    {
        ImFont* big   = fonts.brand;
        ImFont* small = fonts.brandLine;
        if (!big || !small)
            return 0.0f;

        /* the same panel as the cheat's indicators (ESP.cpp), mirrored into the top-right corner */
        constexpr ImU32 TITLE = Hex(0xDCDCDC);
        constexpr ImU32 LINE  = Hex(0xE6E6E6, 180);

        char clock[16];
        BuildClock(clock, static_cast<int>(sizeof(clock)));

        /* the name up to its first dot in capitals as the title, any rest ("name.tld") small beside it */
        const char* dot = std::strchr(brand, '.');
        const int   wordLength = dot ? static_cast<int>(dot - brand) : static_cast<int>(std::strlen(brand));
        char word[32];
        std::snprintf(word, sizeof(word), "%.*s", wordLength, brand);
        for (char* c = word; *c; ++c)
            *c = static_cast<char>(std::toupper(static_cast<unsigned char>(*c)));
        const char* rest   = dot ? dot : "";
        const char* before = "beta - ";
        char after[24];
        std::snprintf(after, sizeof(after), " - %s", clock);

        const auto width = [](ImFont* font, const char* text) {
            return font->CalcTextSizeA(font->FontSize, FLT_MAX, 0.0f, text).x;
        };

        const float s      = std::fmax(ImGui::GetIO().DisplaySize.y / 1080.0f, 1.0f); /* the indicators' scale */
        const float right  = std::floor(ImGui::GetIO().DisplaySize.x - MARGIN * s);
        const float top    = std::floor(MARGIN * s);
        const float bottom = top + std::floor(60.0f * s);
        const float left   = right - std::floor(310.0f * s);
        const float textRight = right - std::floor(15.0f * s);

        ImDrawList* drawList = ImGui::GetForegroundDrawList();
        drawList->AddRectFilledMultiColor(ImVec2(left, top), ImVec2(right, bottom),
                                          Hex(0x000000, 0), Hex(0x000000, 100), Hex(0x000000, 100), Hex(0x000000, 0));
        drawList->AddRectFilled(ImVec2(right - std::floor(4.0f * s), top - 1.0f), ImVec2(right, bottom + 1.0f), accentColor);

        const float titleY = top + 6.0f * s;
        float x = textRight - width(small, rest);
        ShadowedText(drawList, small, ImVec2(x, titleY + big->FontSize - small->FontSize - 3.0f * s), rest, LINE);
        x -= width(big, word);
        ShadowedText(drawList, big, ImVec2(x, titleY), word, TITLE);

        const float lineY = top + 36.0f * s;
        x = textRight - width(small, after);
        ShadowedText(drawList, small, ImVec2(x, lineY), after, LINE);
        x -= width(small, user);
        ShadowedText(drawList, small, ImVec2(x, lineY), user, accentColor);
        x -= width(small, before);
        ShadowedText(drawList, small, ImVec2(x, lineY), before, LINE);

        return bottom + Scaled(4.0f);
    }

    namespace
    {
        // where a list sits; x < 0 means its default spot. Loaded from and saved to its own file
        struct ListPlace
        {
            ImVec2 placed{ -1.0f, -1.0f };
            bool   loaded = false, dragging = false;
            ImVec2 grab;
        };

        /*
         * A HUD list: the accent bar, a dark header box with the title centred in lower case, then the rows on
         * nothing at all, name on the left and its state on the right, text shadowed so it reads on the world.
         * Shown with no rows only while `movable` (menu open), so the header can be grabbed and dragged.
         */
        void DrawList(ImFont* font, ImU32 accentColor, ImVec2 defaultTopLeft, const char* title, const char* const* names,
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
            if (count == 0 && !movable)
                return;

            const float barHeight = std::floor(Scaled(BAR_HEIGHT));
            const float rowHeight = RowHeight(font);
            const float sidePad   = Scaled(10.0f);
            const auto  textWidth = [font](const char* text) { return font->CalcTextSizeA(font->FontSize, FLT_MAX, 0.0f, text).x; };

            const float headerWidth = textWidth(title);
            float widest = headerWidth + Scaled(PADDING);
            for (int i = 0; i < count; ++i)
            {
                const bool hasState = states && states[i] && states[i][0];
                const float row = sidePad * 2.0f + textWidth(names[i]) + (hasState ? Scaled(30.0f) + textWidth(states[i]) : 0.0f);
                widest = row > widest ? row : widest;
            }
            const float width = std::floor(widest > Scaled(170.0f) ? widest : Scaled(170.0f));

            const ImGuiIO& io = ImGui::GetIO();
            ImVec2 topLeft = place.placed.x >= 0.0f ? place.placed
                : ImVec2(std::floor(defaultTopLeft.x < 0.0f ? io.DisplaySize.x - Scaled(MARGIN) - width : defaultTopLeft.x), std::floor(defaultTopLeft.y));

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

            const float right     = topLeft.x + width;
            const float barBottom = topLeft.y + barHeight;

            // only the bar and the header box get a backdrop; the rows sit on the world
            ImDrawList* drawList = ImGui::GetForegroundDrawList();
            Chrome(drawList, topLeft, right, barBottom + rowHeight, barHeight, accentColor, rowHeight, LIST_BG);
            ShadowedText(drawList, font, ImVec2(std::floor(topLeft.x + (width - headerWidth) * 0.5f), barBottom + (rowHeight - font->FontSize) * 0.5f), title);

            for (int i = 0; i < count; ++i)
            {
                const float textY = barBottom + rowHeight * static_cast<float>(i + 1) + (rowHeight - font->FontSize) * 0.5f;
                ShadowedText(drawList, font, ImVec2(topLeft.x + sidePad, textY), names[i]);
                if (states && states[i] && states[i][0])
                    ShadowedText(drawList, font, ImVec2(std::floor(right - sidePad - textWidth(states[i])), textY), states[i]);
            }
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
            states[count] = hotkey->mode == HotkeyMode::Toggle ? "[toggled]" : "[holding]";
            ++count;
        }
        DrawList(font, accentColor, ImVec2(-1.0f, topY), "keybinds", names, states, count, movable, "vintage_keybinds.txt", place);
    }

    void Spectators(const Fonts& fonts, ImU32 accentColor, float topY, const char* const* names, int count, bool movable)
    {
        static ListPlace place;
        ImFont* font = fonts.body;
        if (!font)
            return;
        DrawList(font, accentColor, ImVec2(-1.0f, topY), "spectators", names, nullptr, count < MAX_ROWS ? count : MAX_ROWS,
                 movable, "vintage_spectators.txt", place);
    }

    void Indicators(const Fonts& fonts, const IndicatorRow* rows, int count)
    {
        ImFont* titleFont = fonts.indicator;
        ImFont* valueFont = fonts.indicatorValue;
        if (!titleFont || !valueFont)
            return;

        struct Shown { float pill = 0.0f, value = 0.0f; std::string text; };
        static std::map<std::string, Shown> shown;

        const ImGuiIO& io = ImGui::GetIO();
        const float k  = std::fmax(io.DisplaySize.y / 1080.0f, 1.0f);
        // frame-rate independent easing toward the target: about 90% of the way in 0.2 s
        const float follow = 1.0f - std::exp(-io.DeltaTime * 12.0f);
        const float h = std::floor(38.0f * k), r = h * 0.5f;
        const float x = 28.0f * k;
        float y = std::floor(io.DisplaySize.y * 0.6778f - 250.0f * k);
        ImDrawList* drawList = ImGui::GetBackgroundDrawList();

        const auto withAlpha = [](ImU32 color, float alpha) {
            const float a = static_cast<float>((color >> IM_COL32_A_SHIFT) & 0xFF) * alpha;
            return (color & ~IM_COL32_A_MASK) | (static_cast<ImU32>(a < 0.0f ? 0.0f : a > 255.0f ? 255.0f : a) << IM_COL32_A_SHIFT);
        };
        const auto shadowedText = [&](ImFont* font, ImVec2 at, ImU32 color, float alpha, const char* text) {
            drawList->AddText(font, font->FontSize, ImVec2(at.x + 1.0f * k, at.y + 1.0f * k), IM_COL32(0, 0, 0, static_cast<int>(150 * alpha)), text);
            drawList->AddText(font, font->FontSize, at, withAlpha(color, alpha), text);
        };

        // the line icons, about 14 px across at 1080p, in white
        const auto icon = [&](const IndicatorRow& row, ImVec2 c, float alpha) {
            const ImU32 ink = IM_COL32(245, 247, 250, static_cast<int>(240 * alpha));
            const float s = 6.5f * k, w = 1.7f * k;
            const auto line = [&](float x0, float y0, float x1, float y1) {
                drawList->AddLine(ImVec2(c.x + x0 * s, c.y + y0 * s), ImVec2(c.x + x1 * s, c.y + y1 * s), ink, w);
            };
            const std::string id = row.id;
            if (row.glyph[0] && fonts.weaponIcons) {
                ImFont* glyphs = fonts.weaponIcons;
                const float size = 17.0f * k;
                const ImVec2 extent = glyphs->CalcTextSizeA(size, FLT_MAX, 0.0f, row.glyph);
                drawList->AddText(glyphs, size, ImVec2(std::floor(c.x - extent.x * 0.5f), std::floor(c.y - extent.y * 0.5f)), ink, row.glyph);
            }
            else if (id == "lby") { // clock
                drawList->AddCircle(c, s, ink, 24, w);
                line(0.0f, 0.0f, 0.0f, -0.65f);
                line(0.0f, 0.0f, 0.45f, 0.3f);
            }
            else if (id == "lc") { // bolt
                const ImVec2 bolt[] = { ImVec2(c.x + 0.35f * s, c.y - 1.05f * s), ImVec2(c.x - 0.45f * s, c.y + 0.15f * s),
                                        ImVec2(c.x + 0.05f * s, c.y + 0.15f * s), ImVec2(c.x - 0.35f * s, c.y + 1.05f * s),
                                        ImVec2(c.x + 0.45f * s, c.y - 0.15f * s), ImVec2(c.x - 0.05f * s, c.y - 0.15f * s) };
                drawList->AddPolyline(bolt, 6, ink, ImDrawFlags_Closed, w);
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
            else if (id == "dt") { // two chevrons
                line(-0.95f, -0.75f, -0.2f, 0.0f); line(-0.2f, 0.0f, -0.95f, 0.75f);
                line(0.1f, -0.75f, 0.85f, 0.0f); line(0.85f, 0.0f, 0.1f, 0.75f);
            }
            else if (id == "baim") { // body
                drawList->AddCircleFilled(ImVec2(c.x, c.y - 0.7f * s), 0.3f * s, ink, 16);
                line(0.0f, -0.35f, 0.0f, 0.4f);
                line(-0.6f, -0.1f, 0.6f, -0.1f);
                line(0.0f, 0.4f, -0.45f, 1.05f); line(0.0f, 0.4f, 0.45f, 1.05f);
            }
            else if (id == "lean") { // a figure tilted over
                drawList->AddCircleFilled(ImVec2(c.x + 0.55f * s, c.y - 0.65f * s), 0.3f * s, ink, 16);
                line(0.35f, -0.3f, -0.4f, 1.05f);
                line(0.0f, 0.3f, 0.6f, 0.35f);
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
            const float titleWidth = titleFont->CalcTextSizeA(titleFont->FontSize, FLT_MAX, 0.0f, row.title).x;
            const float valueWidth = state.text.empty() ? 0.0f
                : (valueFont->CalcTextSizeA(valueFont->FontSize, FLT_MAX, 0.0f, state.text.c_str()).x + 9.0f * k) * state.value;
            const float width = std::floor(h + 8.0f * k + titleWidth + valueWidth + 16.0f * k);
            const ImVec2 p0(left, y), p1(left + width, y + h);

            // soft shadow under the glass
            for (int ring = 4; ring >= 1; --ring)
            {
                const float grow = ring * 1.5f * k;
                drawList->AddRectFilled(ImVec2(p0.x - grow, p0.y - grow + 2.0f * k), ImVec2(p1.x + grow, p1.y + grow + 2.0f * k),
                                        IM_COL32(0, 0, 0, static_cast<int>(16 * eased)), r + grow);
            }

            // dark glass of its own (no copy of the game frame), a faint wash of the state colour from the left, rim and top light
            drawList->AddRectFilled(p0, p1, IM_COL32(12, 14, 20, static_cast<int>(205 * eased)), r);
            drawList->AddRectFilledMultiColor(ImVec2(p0.x + r, p0.y + 1.0f), ImVec2(p0.x + r + h * 1.6f, p1.y - 1.0f),
                withAlpha(row.color, 0.10f * eased), withAlpha(row.color, 0.0f), withAlpha(row.color, 0.0f), withAlpha(row.color, 0.10f * eased));
            drawList->AddRect(p0, p1, IM_COL32(255, 255, 255, static_cast<int>(26 * eased)), r, 0, 1.0f);
            drawList->AddLine(ImVec2(p0.x + r, p0.y + 1.0f), ImVec2(p1.x - r, p0.y + 1.0f), IM_COL32(255, 255, 255, static_cast<int>(20 * eased)), 1.0f);

            // the icon well: a glow in the state colour fading out, a tinted disc with a lit ring, the icon on top
            const ImVec2 c(left + r, y + r);
            for (int ring = 6; ring >= 1; --ring)
                drawList->AddCircleFilled(c, r - 6.0f * k + ring * 1.6f * k, withAlpha(row.color, 0.035f * eased), 32);
            drawList->AddCircleFilled(c, r - 6.0f * k, withAlpha(row.color, 0.30f * eased), 32);
            drawList->AddCircle(c, r - 6.0f * k, withAlpha(row.color, 0.85f * eased), 32, 1.4f * k);
            icon(row, c, eased);

            const float textX = left + h + 8.0f * k;
            shadowedText(titleFont, ImVec2(std::floor(textX), std::floor(y + (h - titleFont->FontSize) * 0.5f)), row.color, eased, row.title);
            if (state.value > 0.0f && !state.text.empty())
                shadowedText(valueFont, ImVec2(std::floor(textX + titleWidth + 9.0f * k), std::floor(y + (h - valueFont->FontSize) * 0.5f + 1.0f * k)),
                             row.valueColor, eased * state.value, state.text.c_str());

            y += (h + 8.0f * k) * eased;
        }
    }
}
