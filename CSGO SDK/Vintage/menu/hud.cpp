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
         * What a row says about its bind, in the right-hand column.
         *
         * Sentence case, matching the labels beside it. Control labels are
         * spelled once in defs.cpp and drawn exactly as written, so nothing
         * here transforms them and nothing can disagree with the panel about
         * what a feature is called.
         */
        const char* StateWord(bool isToggle) { return isToggle ? "Toggled" : "Held"; }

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

    void Keybinds(const Fonts& fonts, ImU32 accentColor, float topY, bool movable)
    {
        // dragged position, top-left in screen pixels; x < 0 means the default spot under the watermark
        static ImVec2 placed(-1.0f, -1.0f);
        static bool   loaded = false, dragging = false;
        static ImVec2 grab;
        constexpr const char* POSITION_FILE = "vintage_keybinds.txt";
        if (!loaded)
        {
            loaded = true;
            if (FILE* file = std::fopen(POSITION_FILE, "r"))
            {
                if (std::fscanf(file, "%f %f", &placed.x, &placed.y) != 2)
                    placed = ImVec2(-1.0f, -1.0f);
                std::fclose(file);
            }
        }

        /*
         * The same regular-weight face the watermark uses. The caps-header font
         * this tried first is Tahoma BOLD, which is right over a card inside
         * the panel and too heavy out here: the HUD is read at a glance against
         * a moving background, and bold capitals at that size read as shouting
         * rather than as a label. The capitals are kept, the weight is not.
         */
        ImFont* font = fonts.body;
        if (!font)
            return;

        /*
         * Gathered before anything is measured, because the widest row decides
         * the strip's width and an empty list draws nothing at all.
         *
         * Engaged, not merely bound. A Hotkey exists from the moment a key is
         * assigned; `engaged` is true only while a Toggle is latched on or a
         * Hold's key is down. This is the one predicate to change if the list
         * should instead show everything configured.
         */
        const Control* active[MAX_ROWS] = {};
        bool           isToggle[MAX_ROWS] = {};
        int            activeCount = 0;

        for (int i = 0; i < hotkeys::Count() && activeCount < MAX_ROWS; ++i)
        {
            const Hotkey* hotkey = hotkeys::At(i);
            if (!hotkey || !hotkey->control || !hotkey->engaged)
                continue;
            active[activeCount]   = hotkey->control;
            isToggle[activeCount] = (hotkey->mode == HotkeyMode::Toggle);
            ++activeCount;
        }

        // with the menu open the header shows even with no binds engaged, so it can be grabbed
        if (activeCount == 0 && !movable)
            return;

        const float barHeight = std::floor(Scaled(BAR_HEIGHT));
        const float rowHeight = RowHeight(font);
        const float sidePad   = Scaled(12.0f);

        /*
         * The least gap between the two columns, and the main thing setting how
         * wide the panel sits. A row is the feature name pushed left and its
         * state pushed right, so without a floor here the longest name would
         * touch its own state word and the columns stop reading as columns.
         * Generous on purpose: the two columns want daylight between them, and
         * the panel looks better wider than the longest name strictly needs.
         */
        const float columnGap = Scaled(46.0f);

        /*
         * Two different width demands, and the strip takes the larger.
         *
         * The header is a centred word and wants only the watermark's padding
         * around it. A row wants its name, the gap and its state to fit.
         * Sizing to either alone clips the other: to the header and a long
         * feature name runs into the state beside it, to the rows and a
         * one-row list ends up narrower than the word naming it.
         */
        const float headerWidth =
            font->CalcTextSizeA(font->FontSize, FLT_MAX, 0.0f, "Keybinds").x;

        float widestRow = 0.0f;
        for (int i = 0; i < activeCount; ++i)
        {
            const float nameWidth =
                font->CalcTextSizeA(font->FontSize, FLT_MAX, 0.0f, active[i]->label).x;
            const float stateWidth =
                font->CalcTextSizeA(font->FontSize, FLT_MAX, 0.0f, StateWord(isToggle[i])).x;
            const float rowWidth = nameWidth + columnGap + stateWidth;
            if (rowWidth > widestRow)
                widestRow = rowWidth;
        }

        const float rowsWidth   = sidePad * 2.0f + widestRow;
        const float headerNeeds = headerWidth + Scaled(PADDING);
        const float width       = std::floor(rowsWidth > headerNeeds ? rowsWidth : headerNeeds);
        const float bodyHeight =
            std::floor(rowHeight * static_cast<float>(activeCount + 1));

        const float  screenWidth = ImGui::GetIO().DisplaySize.x;
        const ImGuiIO& io = ImGui::GetIO();
        ImVec2 topLeft = placed.x >= 0.0f
            ? placed
            : ImVec2(std::floor(screenWidth - Scaled(MARGIN) - width), std::floor(topY));

        // drag by the header row while the menu is open; saved on release
        const float headerBottom = topLeft.y + barHeight + rowHeight;
        const bool  overHeader = io.MousePos.x >= topLeft.x && io.MousePos.x <= topLeft.x + width &&
                                 io.MousePos.y >= topLeft.y && io.MousePos.y <= headerBottom;
        if (movable && !dragging && overHeader && ImGui::IsMouseClicked(0))
        {
            dragging = true;
            grab = ImVec2(io.MousePos.x - topLeft.x, io.MousePos.y - topLeft.y);
        }
        if (dragging)
        {
            if (movable && io.MouseDown[0])
            {
                topLeft.x = std::floor(std::fmax(0.0f, std::fmin(io.MousePos.x - grab.x, io.DisplaySize.x - width)));
                topLeft.y = std::floor(std::fmax(0.0f, std::fmin(io.MousePos.y - grab.y, io.DisplaySize.y - barHeight - rowHeight)));
                placed = topLeft;
            }
            else
            {
                dragging = false;
                if (FILE* file = std::fopen(POSITION_FILE, "w"))
                {
                    std::fprintf(file, "%.0f %.0f\n", placed.x, placed.y);
                    std::fclose(file);
                }
            }
        }
        const float  right     = topLeft.x + width;
        const float  barBottom = topLeft.y + barHeight;
        const float  bottom    = barBottom + bodyHeight;

        ImDrawList* drawList = ImGui::GetForegroundDrawList();
        Chrome(drawList, topLeft, right, bottom, barHeight, accentColor, rowHeight, LIST_BG);

        /* The header is the watermark's bar and nothing else: one word, centred. */
        const float headerTop = barBottom;
        ShadowedText(drawList, font,
                     ImVec2(std::floor(topLeft.x + (width - headerWidth) * 0.5f),
                            headerTop + (rowHeight - font->FontSize) * 0.5f),
                     "Keybinds");

        /*
         * One row per engaged bind: the feature pushed against the left inset
         * and its state against the right one, so the two form columns however
         * uneven the names are. The state is measured again here rather than
         * cached from the width pass above, which costs one call per row and
         * saves carrying a parallel array that could fall out of step with the
         * list it describes.
         */
        for (int i = 0; i < activeCount; ++i)
        {
            const float rowTop  = headerTop + rowHeight * static_cast<float>(i + 1);
            const float textY   = rowTop + (rowHeight - font->FontSize) * 0.5f;

            ShadowedText(drawList, font, ImVec2(topLeft.x + sidePad, textY), active[i]->label);

            const char* state      = StateWord(isToggle[i]);
            const float stateWidth = font->CalcTextSizeA(font->FontSize, FLT_MAX, 0.0f, state).x;
            ShadowedText(drawList, font,
                         ImVec2(std::floor(right - sidePad - stateWidth), textY), state);
        }
    }
}
