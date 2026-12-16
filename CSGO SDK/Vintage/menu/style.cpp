#include "style.h"

#include <cmath>

/*
 * The one-time ImGuiStyle configuration, and the seven hand-rolled ImDrawList
 * primitives that reproduce CSS effects Dear ImGui has no equivalent for:
 * gradients with rounded corners, accent washes over grey, the panel sheen, and
 * the fill plus ring plus black outline bevel every surface in the reference
 * wears.
 *
 * Owns: Apply's reset-then-configure sequence and its design-pixels-before-
 * ScaleAllSizes contract, the file-local AccentAlpha, and the geometry of each
 * primitive declared in style.h.
 *
 * Not here: the panel drop shadow and tinted rim are drawn inline by
 * Panel::Draw; the accent's lifetime belongs to Panel::Draw calling SetAccent
 * with ResolveColor; clipping and channel splitting are the caller's job (see
 * controls::EndCard around its CarveCorners call). Nothing in this file holds
 * per-frame state, so nothing here needs resetting between frames.
 *
 * This .cpp is the body for the declarations in style.h. The header is pasted
 * in by the #include above, which is how the compiler knows what these
 * functions are supposed to look like; the signatures have to agree exactly or
 * the linker reports a missing symbol rather than a mismatch.
 */
namespace menu::theme
{
    void Apply(float dpiScale)
    {
        /*
         * Both resets are load-bearing, not tidiness. Apply runs again on a
         * DPI change, and without them the second call compounds padding and
         * rounding on top of the already-scaled values, so the panel grows
         * every time the display changes.
         */
        layout = Layout{};
        layout.scale = dpiScale;

        /*
         * The ampersand makes `style` a reference: another name for ImGui's
         * own style struct, not a copy of it. Every assignment below writes
         * straight into ImGui, and there is no step at the end that hands the
         * result back. Java gives you this for free on objects; in C++ it has
         * to be asked for, because plain `ImGuiStyle style = ...` really would
         * copy the whole struct and quietly throw the edits away.
         */
        ImGuiStyle& style = ImGui::GetStyle();
        style = ImGuiStyle{};

        /*
         * Every number assigned below is a raw design pixel, never wrapped in
         * Scaled(). ScaleAllSizes at the end of the function performs that
         * multiply for all of them at once, so a Scaled() here double-scales
         * exactly one field: at 150% a 7px gap becomes 15px, and it reads as a
         * single misaligned row rather than an obviously broken scale.
         *
         * The radii are derived from the same constants our own caps use
         * rather than written as literals. ImGui paints the window background
         * itself, so if WindowRounding disagrees with the header and footer
         * caps, the darker window fill shows past them as a wedge in each
         * corner.
         *
         * They only agree at integer scales, though: ScaleAllSizes wraps every
         * field in ImTrunc and Scaled() does not. At 125%, WindowRounding is
         * trunc(6*1.25)=7 while the cap we stamp uses 7.5, so the wedge this is
         * guarding against comes back as a sub-pixel sliver.
         */
        style.WindowRounding    = panelRadius;
        style.ChildRounding     = cardRadius;
        style.FrameRounding     = cardRadius;
        style.PopupRounding     = cardRadius;
        style.ScrollbarRounding = 12.0f;   /* a pill, like the toggles */
        style.ScrollbarSize     = 5.0f;
        style.WindowBorderSize  = 0.0f;   /* borders are drawn by hand */
        style.ChildBorderSize   = 0.0f;
        style.PopupBorderSize   = 0.0f;
        style.FrameBorderSize   = 0.0f;
        style.WindowPadding     = ImVec2(0.0f, 0.0f);
        style.FramePadding      = ImVec2(8.0f, 4.0f);
        style.ItemSpacing       = ImVec2(layout.padding, layout.controlGap);
        style.ItemInnerSpacing  = ImVec2(8.0f, 4.0f);

        ImVec4* colors = style.Colors;
        /* clear: header, sidebar, content and footer fill the whole panel, so the blurred backdrop shows through them */
        colors[ImGuiCol_WindowBg]       = ImVec4(0, 0, 0, 0);
        colors[ImGuiCol_ChildBg]        = ImVec4(0, 0, 0, 0);
        colors[ImGuiCol_PopupBg]        = ImGui::ColorConvertU32ToFloat4(POPUP_BG);
        colors[ImGuiCol_Text]           = ImGui::ColorConvertU32ToFloat4(TEXT_LABEL);
        colors[ImGuiCol_TextDisabled]   = ImGui::ColorConvertU32ToFloat4(TEXT_DIM);
        colors[ImGuiCol_Button]         = ImGui::ColorConvertU32ToFloat4(BUTTON_FACE);
        colors[ImGuiCol_ButtonHovered]  = ImGui::ColorConvertU32ToFloat4(BUTTON_FACE_HOVER);
        colors[ImGuiCol_ButtonActive]   = ImGui::ColorConvertU32ToFloat4(HOVER_BG);
        colors[ImGuiCol_FrameBg]        = ImGui::ColorConvertU32ToFloat4(SUNKEN_BG);
        colors[ImGuiCol_FrameBgHovered] = ImGui::ColorConvertU32ToFloat4(HOVER_BG);
        colors[ImGuiCol_FrameBgActive]  = ImGui::ColorConvertU32ToFloat4(HOVER_BG);
        colors[ImGuiCol_Header]         = ImGui::ColorConvertU32ToFloat4(SELECTED_BG);
        colors[ImGuiCol_HeaderHovered]  = ImGui::ColorConvertU32ToFloat4(HOVER_BG);
        colors[ImGuiCol_HeaderActive]   = ImGui::ColorConvertU32ToFloat4(HOVER_BG);
        colors[ImGuiCol_ScrollbarBg]    = ImVec4(0, 0, 0, 0);
        /*
         * The webkit thumb is linear-gradient(90deg,#3a3a46,#25252e); ImGui
         * fills it flat, so this takes the left stop. #33333D was the Firefox
         * scrollbar-color fallback, which is not what the design shows.
         */
        colors[ImGuiCol_ScrollbarGrab]  = ImGui::ColorConvertU32ToFloat4(Hex(0x2A3342));
        colors[ImGuiCol_ScrollbarGrabHovered] = ImGui::ColorConvertU32ToFloat4(Hex(0x3A4456));
        colors[ImGuiCol_ScrollbarGrabActive]  = ImGui::ColorConvertU32ToFloat4(Hex(0x4C8DFF));
        colors[ImGuiCol_ModalWindowDimBg]     = ImVec4(0.016f, 0.016f, 0.024f, 0.78f);

        style.ScaleAllSizes(dpiScale);
    }

    ImU32 Mix(ImU32 from, ImU32 to, float fraction)
    {
        const float keep = 1.0f - fraction;
        const auto  lerp = [&](int shift) {
            return static_cast<unsigned>(static_cast<float>((from >> shift) & 0xFFu) * keep +
                                         static_cast<float>((to >> shift) & 0xFFu) * fraction);
        };
        return (lerp(24) << 24) | (lerp(16) << 16) | (lerp(8) << 8) | lerp(0);
    }

    /*
     * The hover ramps, one slot per item that asks.
     *
     * A plain array rather than a map: it is scanned once per item per frame,
     * 128 comparisons against an int, which is nothing next to the draw call
     * the caller is about to make. A map would allocate, and this file
     * allocates nothing.
     */
    namespace
    {
        struct HoverSlot
        {
            ImGuiID id     = 0;
            float   amount = 0.0f;
            int     frame  = 0;
        };

        constexpr int   HOVER_SLOTS    = 128;
        constexpr float HOVER_RATE_IN  = 14.0f;   /* per second, toward hovered */
        constexpr float HOVER_RATE_OUT = 9.0f;    /* slower leaving than arriving */

        HoverSlot hoverSlots[HOVER_SLOTS];
    }

    float HoverFade(ImGuiID id, bool hovered)
    {
        const int  frame = ImGui::GetFrameCount();
        HoverSlot* slot  = nullptr;
        HoverSlot* spare = nullptr;

        for (HoverSlot& candidate : hoverSlots)
        {
            if (candidate.id == id)
            {
                slot = &candidate;
                break;
            }
            /*
             * Reclaimable on the frame test ALONE: never used, or not asked
             * about for a couple of frames. An item that has not asked is not
             * on screen, so its ramp is not visible and there is nothing left
             * to preserve.
             *
             * Requiring the ramp to have reached zero as well, which is what
             * this did first, leaks a slot every time a hovered item disappears
             * on the frame it is clicked, and that is the common case rather
             * than a corner: a dropdown option closes its own popup, a modal
             * close button removes the modal, and a button whose label doubles
             * as its id changes id the moment it is pressed. Nothing advances
             * an abandoned ramp, so it sits above zero forever. After 128 of
             * them the table is full, every new id takes the instant fallback,
             * and the whole menu silently reverts to unfaded hover for the rest
             * of the session.
             */
            if (!spare && (candidate.id == 0 || candidate.frame < frame - 2))
                spare = &candidate;
        }

        if (!slot)
        {
            if (!spare)
                return hovered ? 1.0f : 0.0f;
            slot         = spare;
            slot->id     = id;
            slot->amount = 0.0f;
        }

        slot->frame = frame;

        const float target = hovered ? 1.0f : 0.0f;
        const float rate   = hovered ? HOVER_RATE_IN : HOVER_RATE_OUT;
        float       step   = ImGui::GetIO().DeltaTime * rate;
        step = step < 0.0f ? 0.0f : (step > 1.0f ? 1.0f : step);
        slot->amount += (target - slot->amount) * step;

        /*
         * Snapped to a hard zero once it is close enough to invisible, because
         * an exponential approach never actually arrives and a slot that never
         * reaches zero can never be reclaimed.
         */
        if (!hovered && slot->amount < 0.004f)
            slot->amount = 0.0f;

        const float amount = slot->amount < 0.0f ? 0.0f : (slot->amount > 1.0f ? 1.0f : slot->amount);
        return amount * amount * (3.0f - 2.0f * amount);
    }

    void SetAccent(ImU32 accentColor)
    {
        accent = accentColor;
    }

    void SetTheme(ImU32 themeColor, float surfaceAlpha)
    {
        // every frame, since Apply rebuilds the whole ImGuiStyle on a rescale
        ImVec4* colors = ImGui::GetStyle().Colors;
        colors[ImGuiCol_ScrollbarGrab]        = ImGui::ColorConvertU32ToFloat4(OUTLINE);
        colors[ImGuiCol_ScrollbarGrabHovered] = ImGui::ColorConvertU32ToFloat4(SUNKEN_RING);
        colors[ImGuiCol_ScrollbarGrabActive]  = ImGui::ColorConvertU32ToFloat4(themeColor);

        static ImU32 lastTheme = 0;
        static float lastAlpha = -1.0f;
        if (themeColor == lastTheme && surfaceAlpha == lastAlpha)
            return;
        lastTheme = themeColor;
        lastAlpha = surfaceAlpha;

        enum Glass { SOLID, PANEL, CARD };
        struct Surface { ImU32* colour; ImU32 shipped; Glass glass; };
        // built on the first call, so `shipped` holds the values the header initialised
        static Surface surfaces[] = {
            { &OUTLINE, OUTLINE, SOLID }, { &PANEL_BG, PANEL_BG, PANEL }, { &CONTENT_BG, CONTENT_BG, PANEL },
            { &CARD_BG, CARD_BG, CARD }, { &SIDEBAR_BG, SIDEBAR_BG, PANEL }, { &RULE, RULE, SOLID },
            { &RULE_FADE, RULE_FADE, SOLID }, { &CARD_RING, CARD_RING, SOLID },
            { &HEADER_TOP, HEADER_TOP, PANEL }, { &HEADER_BOTTOM, HEADER_BOTTOM, PANEL },
            { &GROUP_HEADER_TOP, GROUP_HEADER_TOP, CARD }, { &GROUP_HEADER_BOTTOM, GROUP_HEADER_BOTTOM, CARD },
            { &FOOTER_TOP, FOOTER_TOP, PANEL }, { &FOOTER_BOTTOM, FOOTER_BOTTOM, PANEL },
            { &SUNKEN_BG, SUNKEN_BG, SOLID }, { &SUNKEN_RING, SUNKEN_RING, SOLID },
            { &INPUT_RING, INPUT_RING, SOLID }, { &SELECTED_BG, SELECTED_BG, SOLID },
            { &POPUP_BG, POPUP_BG, SOLID }, { &POPUP_RING, POPUP_RING, SOLID },
            { &PANEL_RING, PANEL_RING, SOLID }, { &HOVER_BG, HOVER_BG, SOLID },
            { &MODAL_BODY_BG, MODAL_BODY_BG, SOLID }, { &LIST_WELL_BG, LIST_WELL_BG, SOLID },
            { &ROW_RULE, ROW_RULE, SOLID }, { &DETAIL_RULE, DETAIL_RULE, SOLID },
            { &BUTTON_FACE, BUTTON_FACE, SOLID }, { &BUTTON_FACE_HOVER, BUTTON_FACE_HOVER, SOLID },
            { &BUTTON_RING, BUTTON_RING, SOLID },
        };

        float shippedHue, shippedSat, shippedVal, themeHue, themeSat, themeVal;
        const ImVec4 shippedTheme = ImGui::ColorConvertU32ToFloat4(Hex(0x4C8DFF));
        const ImVec4 theme = ImGui::ColorConvertU32ToFloat4(themeColor);
        ImGui::ColorConvertRGBtoHSV(shippedTheme.x, shippedTheme.y, shippedTheme.z, shippedHue, shippedSat, shippedVal);
        ImGui::ColorConvertRGBtoHSV(theme.x, theme.y, theme.z, themeHue, themeSat, themeVal);
        const float hueShift = themeHue - shippedHue;
        const float satScale = themeSat / shippedSat;

        for (Surface& surface : surfaces)
        {
            const ImVec4 base = ImGui::ColorConvertU32ToFloat4(surface.shipped);
            float hue, sat, val;
            ImGui::ColorConvertRGBtoHSV(base.x, base.y, base.z, hue, sat, val);
            hue = std::fmod(hue + hueShift + 1.0f, 1.0f);
            sat = std::fmin(sat * satScale, 1.0f);
            ImVec4 out(0, 0, 0, base.w);
            ImGui::ColorConvertHSVtoRGB(hue, sat, val, out.x, out.y, out.z);
            if (surface.glass == PANEL)
                out.w *= surfaceAlpha;
            else if (surface.glass == CARD)
                out.w *= surfaceAlpha * 0.75f;  // cards let a little more of the blur through than the panel
            *surface.colour = ImGui::ColorConvertFloat4ToU32(out);
        }
    }

    /*
     * A namespace with no name makes everything inside it private to this one
     * file, the way a top-level binding that a JS module never exports stays
     * private to that module. Nothing outside style.cpp can call AccentAlpha,
     * and no other file can accidentally declare a clashing one.
     */
    namespace
    {
        /**
         * The accent at a given alpha, which is literally what tint(a) returns
         * in the reference: rgba(accentR, accentG, accentB, a).
         *
         * AccentAlpha(0.0f) rather than a plain 0 is what every wash below
         * fades to. ImDrawList interpolates straight, non-premultiplied vertex
         * colours, so a transparent black at one end drags the midpoint of the
         * ramp toward black and the wash reads as a dirty grey smear across the
         * header instead of a clean accent fade.
         *
         * Reads the mutable `accent`, so like Tinted it is only right once
         * SetAccent has run for this frame.
         */
        ImU32 AccentAlpha(float amount)
        {
            const ImVec4 accentFloat = ImGui::ColorConvertU32ToFloat4(accent);
            return ImGui::ColorConvertFloat4ToU32(
                ImVec4(accentFloat.x, accentFloat.y, accentFloat.z, amount));
        }
    }

    void TintWash(ImDrawList* drawList, ImVec2 topLeft, ImVec2 bottomRight, float amount,
                  float fadeEnd, bool fromBottom, float rounding, ImDrawFlags cornerFlags)
    {
        /*
         * A fadeEnd of zero means the full height, not zero height. A caller
         * computing it from a layout and landing on zero therefore gets a
         * full-height wash at full strength, the loudest possible result for a
         * deliberately subtle effect.
         */
        const float height =
            (bottomRight.y - topLeft.y) * (fadeEnd <= 0.0f ? 1.0f : fadeEnd);
        const ImU32 washColor  = AccentAlpha(amount);
        const ImU32 clearColor = AccentAlpha(0.0f);

        /*
         * Past fadeEnd the CSS stop has already reached zero, so nothing is
         * drawn there rather than a fade continuing to the far edge.
         */
        ImVec2 rampTopLeft = fromBottom ? ImVec2(topLeft.x, bottomRight.y - height) : topLeft;
        ImVec2 rampBottomRight =
            fromBottom ? bottomRight : ImVec2(bottomRight.x, topLeft.y + height);

        /*
         * The lit end is the one that meets the rounded edge, so that is the
         * end that gets stamped as a rounded solid before the ramp starts.
         *
         * The cap only happens when the flag family matches the direction, and
         * a mismatch is silently ignored rather than diagnosed: the wash then
         * paints a square accent block over a rounded header and two bright
         * nibs poke out past the panel radius.
         *
         * The ramp restarts at full `washColor` after the cap, so it is
         * compressed into the height that is left. The rounded VerticalGradient
         * does the opposite and computes the colour the ramp had actually
         * reached. The two conventions are deliberately different: a 6px flat
         * cap at alpha 0.11 is invisible, a seam mid-panel is not. Editing one
         * to match the other changes the slope of every tinted header at once.
         */
        if (rounding > 0.0f && (rampBottomRight.y - rampTopLeft.y) > rounding)
        {
            if (fromBottom && (cornerFlags & ImDrawFlags_RoundCornersBottom))
            {
                drawList->AddRectFilled(ImVec2(rampTopLeft.x, rampBottomRight.y - rounding),
                                        rampBottomRight, washColor, rounding, cornerFlags);
                rampBottomRight.y -= rounding;
            }
            else if (!fromBottom && (cornerFlags & ImDrawFlags_RoundCornersTop))
            {
                drawList->AddRectFilled(rampTopLeft,
                                        ImVec2(rampBottomRight.x, rampTopLeft.y + rounding),
                                        washColor, rounding, cornerFlags);
                rampTopLeft.y += rounding;
            }
        }

        if (fromBottom)
            drawList->AddRectFilledMultiColor(rampTopLeft, rampBottomRight, clearColor,
                                              clearColor, washColor, washColor);
        else
            drawList->AddRectFilledMultiColor(rampTopLeft, rampBottomRight, washColor,
                                              washColor, clearColor, clearColor);
    }

    void TintWashDiagonal(ImDrawList* drawList, ImVec2 topLeft, ImVec2 bottomRight,
                          float amount, float fadeEnd)
    {
        /*
         * linear-gradient(170deg, tint, transparent <fadeEnd>), evaluated
         * rather than guessed. 170deg points down and slightly right, so with y
         * running down the screen the unit direction is (sin 170, -cos 170) and
         * the gradient line spans dirX*width + dirY*height. Each corner gets
         * the alpha at its own projection onto that line, clamped at the stop.
         *
         * The angle is baked in here, not a parameter: there is one wash, and
         * every call site asks for the same card treatment.
         */
        constexpr float dirX = 0.1736f;
        constexpr float dirY = 0.9848f;

        const float width  = bottomRight.x - topLeft.x;
        const float height = bottomRight.y - topLeft.y;
        const float stopDistance = fadeEnd * (dirX * width + dirY * height);

        /*
         * A lambda: an unnamed function written inline, the same idea as a JS
         * arrow function. The [&] means it reads the surrounding locals by
         * reference rather than copying them, which is cheap and safe here only
         * because it never outlives this call.
         */
        const auto alphaAt = [&](float fracX, float fracY) {
            if (stopDistance <= 0.0f)
                return AccentAlpha(0.0f);
            const float remaining =
                1.0f - (dirX * fracX * width + dirY * fracY * height) / stopDistance;
            return AccentAlpha(amount * (remaining < 0.0f ? 0.0f : remaining));
        };

        /*
         * Four corner colours is all a quad can carry, and ImGui splits that
         * quad into two Gouraud triangles along the top-left to bottom-right
         * diagonal. While nothing clamps, the two halves agree and the field is
         * linear. Once a corner clamps to zero the field is not linear any
         * more, the halves disagree, and the split shows as a faint crease
         * running corner to corner across the card. The 0.60 stop in use stays
         * clear of that; pushing fadeEnd much lower does not.
         */
        drawList->AddRectFilledMultiColor(topLeft, bottomRight, alphaAt(0.0f, 0.0f),
                                          alphaAt(1.0f, 0.0f), alphaAt(1.0f, 1.0f),
                                          alphaAt(0.0f, 1.0f));
    }

    void Sheen(ImDrawList* drawList, ImVec2 topLeft, ImVec2 bottomRight, float rounding)
    {
        const float height = bottomRight.y - topLeft.y;

        /*
         * Each band fades to its own colour at zero alpha, never to a shared
         * transparent value: white to transparent white, black to transparent
         * black. Straight interpolation would otherwise pull the top band's
         * midpoint toward black and grey out the highlight.
         */
        const ImU32 white            = IM_COL32(255, 255, 255, 9);    /* .035 */
        const ImU32 transparentWhite = IM_COL32(255, 255, 255, 0);
        const ImU32 shade            = IM_COL32(0, 0, 0, 31);         /* .12 */
        const ImU32 transparentBlack = IM_COL32(0, 0, 0, 0);

        ImVec2 topBandStart  = topLeft;
        ImVec2 bottomBandEnd = bottomRight;
        if (rounding > 0.0f)
        {
            /*
             * Both bands touch a rounded edge of the panel, so both need
             * capping or the overlay squares off the corners it sits on.
             */
            drawList->AddRectFilled(topLeft, ImVec2(bottomRight.x, topLeft.y + rounding), white,
                                    rounding, ImDrawFlags_RoundCornersTop);
            drawList->AddRectFilled(ImVec2(topLeft.x, bottomRight.y - rounding), bottomRight,
                                    shade, rounding, ImDrawFlags_RoundCornersBottom);
            topBandStart.y += rounding;
            bottomBandEnd.y -= rounding;
        }

        /*
         * Both bands assume panel proportions: 22% of the height has to clear
         * `rounding` and 70% has to leave room below it. On a short rect the
         * top band's rect inverts, ImGui emits a back-facing quad, and the
         * highlight either disappears or lands upside down.
         */
        drawList->AddRectFilledMultiColor(topBandStart,
                                          ImVec2(bottomRight.x, topLeft.y + height * 0.22f),
                                          white, white, transparentWhite, transparentWhite);
        drawList->AddRectFilledMultiColor(ImVec2(topLeft.x, topLeft.y + height * 0.70f),
                                          bottomBandEnd, transparentBlack, transparentBlack,
                                          shade, shade);
    }

    void CarveCorners(ImDrawList* drawList, ImVec2 topLeft, ImVec2 bottomRight, float radius,
                      ImU32 outsideColor, bool carveTop, bool carveBottom)
    {
        /*
         * The same ceiling ImDrawList::PathRect puts on its own rounding, and
         * matched to it deliberately: every other rounded shape in the tree is
         * stamped by AddRect or AddRectFilled and is therefore already clamped
         * to min(width, height) * 0.5 - 1, so this is the one rounding
         * primitive that would otherwise disagree with the rest.
         *
         * Unclamped, the Card corners slider at its top setting of 10 design
         * pixels carves deeper than the hotkey manager's 16px keycap is tall.
         * The strips then reach past the middle of the cap and paint opaque
         * `outsideColor` across a face they were only meant to trim, so the
         * cap reads as a bar of the surrounding colour rather than a key.
         */
        const float width     = bottomRight.x - topLeft.x;
        const float height    = bottomRight.y - topLeft.y;
        const float maxRadius = (width < height ? width : height) * 0.5f - 1.0f;
        if (radius > maxRadius)
            radius = maxRadius;

        if (radius <= 0.0f)
            return;

        /*
         * Every strip is an opaque fill of `outsideColor`, which is why the
         * call has to sit after the last gradient or wash covering the rect and
         * before the rounded outline. A gradient drawn afterwards repaints the
         * square corner and nothing was carved; an outline stroked beforehand
         * loses its four arcs and the card looks notched. See the CarveCorners
         * then AddRect pair in controls::EndCard.
         */

        /*
         * `radius` arrives already through Scaled(), but the strip count is
         * fixed, so strip height grows with DPI: sub-pixel up to about 150%, a
         * full pixel each at 200% with Scaled(panelRadius) at 12, where the
         * staircase starts showing through the 1px outline stroked over it as a
         * jagged corner.
         */
        constexpr int CARVE_STRIPS = 12;
        for (int stripIndex = 0; stripIndex < CARVE_STRIPS; ++stripIndex)
        {
            const float stripTop = radius * (static_cast<float>(stripIndex) / CARVE_STRIPS);
            const float stripBottom =
                radius * (static_cast<float>(stripIndex + 1) / CARVE_STRIPS);

            /*
             * Horizontal distance from the straight edge to the arc, measured
             * at the top of the strip: the widest point, so the strip covers
             * the whole sliver rather than leaving a sawtooth against the
             * curve.
             */
            const float verticalFromCentre = radius - stripTop;
            const float inset =
                radius - std::sqrt(radius * radius - verticalFromCentre * verticalFromCentre);

            if (carveTop)
            {
                drawList->AddRectFilled(ImVec2(topLeft.x, topLeft.y + stripTop),
                                        ImVec2(topLeft.x + inset, topLeft.y + stripBottom),
                                        outsideColor);
                drawList->AddRectFilled(ImVec2(bottomRight.x - inset, topLeft.y + stripTop),
                                        ImVec2(bottomRight.x, topLeft.y + stripBottom),
                                        outsideColor);
            }
            if (carveBottom)
            {
                drawList->AddRectFilled(ImVec2(topLeft.x, bottomRight.y - stripBottom),
                                        ImVec2(topLeft.x + inset, bottomRight.y - stripTop),
                                        outsideColor);
                drawList->AddRectFilled(
                    ImVec2(bottomRight.x - inset, bottomRight.y - stripBottom),
                    ImVec2(bottomRight.x, bottomRight.y - stripTop), outsideColor);
            }
        }
    }

    ImU32 Tinted(ImU32 base, float amount)
    {
        const ImVec4 baseFloat   = ImGui::ColorConvertU32ToFloat4(base);
        const ImVec4 accentFloat = ImGui::ColorConvertU32ToFloat4(accent);
        /*
         * RGB only: baseFloat.w goes through unchanged. Tinting an
         * intentionally transparent colour gives a different colour that is
         * still invisible, so the call reads as a no-op at the site.
         */
        return ImGui::ColorConvertFloat4ToU32(
            ImVec4(baseFloat.x + (accentFloat.x - baseFloat.x) * amount,
                   baseFloat.y + (accentFloat.y - baseFloat.y) * amount,
                   baseFloat.z + (accentFloat.z - baseFloat.z) * amount, baseFloat.w));
    }

    void FramedRect(ImDrawList* drawList, ImVec2 topLeft, ImVec2 bottomRight, ImU32 fillColor,
                    ImU32 ringColor, float rounding)
    {
        /*
         * Resolved here rather than as a default argument: a default has to be
         * a constant, and the card radius is a design pixel needing the DPI
         * multiply. Freezing it to a literal 2.0f makes every card noticeably
         * squarer than the panel around it on a high-DPI display.
         */
        if (rounding < 0.0f)
            rounding = Scaled(cardRadius);

        /*
         * Order is the bevel. The black outline must land last, because a fill
         * drawn after it lays its anti-aliased edge over the stroke and the
         * bevel disappears. The ring sits a pixel outside the rect, so adjacent
         * frames laid flush overlap rings into one doubled line.
         */
        if (fillColor)
            drawList->AddRectFilled(topLeft, bottomRight, fillColor, rounding);
        if (ringColor)
            drawList->AddRect(ImVec2(topLeft.x - 1, topLeft.y - 1),
                              ImVec2(bottomRight.x + 1, bottomRight.y + 1), ringColor, rounding);
        drawList->AddRect(topLeft, bottomRight, OUTLINE, rounding);
    }

    void VerticalGradient(ImDrawList* drawList, ImVec2 topLeft, ImVec2 bottomRight,
                          ImU32 topColor, ImU32 bottomColor)
    {
        /*
         * AddRectFilledMultiColor takes no rounding and no ImDrawFlags in ImGui
         * 1.90.9, and it early-outs when all four corner alphas are zero.
         * Adding a rounding argument in the hope it is honoured does nothing at
         * all: the corner stays square while the code reads as if it were
         * fixed.
         */
        drawList->AddRectFilledMultiColor(topLeft, bottomRight, topColor, topColor, bottomColor,
                                          bottomColor);
    }

    void VerticalGradient(ImDrawList* drawList, ImVec2 topLeft, ImVec2 bottomRight,
                          ImU32 topColor, ImU32 bottomColor, float rounding,
                          ImDrawFlags cornerFlags)
    {
        const float height = bottomRight.y - topLeft.y;
        if (rounding > 0.0f && height > rounding)
        {
            /*
             * Meet the flat cap at the value the ramp has actually reached
             * where the cap begins, so the join is a 1/255 step rather than a
             * visible seam.
             *
             * The two branches need opposite parameters: the top cap begins at
             * `rounding` from the start of the ramp, the bottom cap at
             * `rounding` from its end. Keyed on the Top flag because that
             * branch is tested first below and wins outright: pass both
             * families and the bottom silently squares off, which on the footer
             * is a visible pair of dark wedges.
             */
            const float  fraction    = (cornerFlags & ImDrawFlags_RoundCornersTop)
                                           ? rounding / height
                                           : (height - rounding) / height;
            const ImVec4 topFloat    = ImGui::ColorConvertU32ToFloat4(topColor);
            const ImVec4 bottomFloat = ImGui::ColorConvertU32ToFloat4(bottomColor);
            const ImU32  edgeColor   = ImGui::ColorConvertFloat4ToU32(ImVec4(
                topFloat.x + (bottomFloat.x - topFloat.x) * fraction,
                topFloat.y + (bottomFloat.y - topFloat.y) * fraction,
                topFloat.z + (bottomFloat.z - topFloat.z) * fraction,
                topFloat.w + (bottomFloat.w - topFloat.w) * fraction));

            if (cornerFlags & ImDrawFlags_RoundCornersTop)
            {
                drawList->AddRectFilled(topLeft, ImVec2(bottomRight.x, topLeft.y + rounding),
                                        topColor, rounding, cornerFlags);
                drawList->AddRectFilledMultiColor(ImVec2(topLeft.x, topLeft.y + rounding),
                                                  bottomRight, edgeColor, edgeColor, bottomColor,
                                                  bottomColor);
                return;
            }
            if (cornerFlags & ImDrawFlags_RoundCornersBottom)
            {
                drawList->AddRectFilled(ImVec2(topLeft.x, bottomRight.y - rounding), bottomRight,
                                        bottomColor, rounding, cornerFlags);
                drawList->AddRectFilledMultiColor(topLeft,
                                                  ImVec2(bottomRight.x, bottomRight.y - rounding),
                                                  topColor, topColor, edgeColor, edgeColor);
                return;
            }
        }
        drawList->AddRectFilledMultiColor(topLeft, bottomRight, topColor, topColor, bottomColor,
                                          bottomColor);
    }

}
