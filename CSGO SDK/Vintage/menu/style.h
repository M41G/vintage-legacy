#pragma once
#include "imgui.h"

/*
 * The design-token header for the whole menu, plus the declarations of the
 * shared drawing layer every control sits on.
 *
 * Owns: the palette transcribed from the HTML reference (OUTLINE through
 * ARROW), Layout and the design-pixel convention, the three corner radii
 * panelRadius, cardRadius and buttonRadius, the mutable globals layout,
 * accent and activeRing, and the signatures of FramedRect, TintWash,
 * TintWashDiagonal, Sheen, CarveCorners, Tinted and both VerticalGradient
 * overloads.
 *
 * Deliberately not here: no widget draws itself in this file (the controls
 * call these primitives), no layout, no hit testing, no font metrics (see
 * LoadFonts), and no general colour library, so there is no HSV and no
 * lighten/darken. Turning a ColorValue into an ImU32 is ResolveColor, and
 * persisting the accent belongs to config. Apply and SetAccent are declared
 * here and implemented in style.cpp.
 *
 * If you are arriving from Java or JavaScript: a .h file is the published
 * interface and the matching .cpp is the body that implements it. There is no
 * import statement anywhere in C++. The #include above tells the preprocessor
 * to paste the entire contents of imgui.h into this file before the compiler
 * sees a single line, and every .cpp that includes style.h gets this whole
 * file pasted in the same way. The namespace below is the rough equivalent of
 * a package: from outside, these names are written theme::PANEL_BG and
 * theme::Scaled.
 */
namespace menu::theme
{
    /**
     * Packs 0xRRGGBB plus an optional alpha into IM_COL32 byte order.
     *
     * The point is that a colour can be pasted straight out of the reference
     * CSS and still be readable here. What comes back is an ImU32: a plain
     * unsigned 32-bit integer with the four channels packed into its bytes,
     * not an object. Copying one costs nothing and there is nothing to free.
     *
     * `constexpr` means the compiler evaluates this while building, so every
     * constant below ends up as a literal in the finished binary rather than
     * a call made at startup. It is the closest thing C++ has to Java's
     * `static final`.
     *
     * The shuffle assumes the default IM_COL32_R_SHIFT of 0. Building with
     * the reversed shift define swaps red and blue in all eighty-odd
     * constants below at once, and nothing in this file would flag it.
     *
     * @param rgb   the colour as 0xRRGGBB, exactly as the CSS writes it
     * @param alpha 0 for fully transparent through 255 for fully opaque
     */
    constexpr ImU32 Hex(unsigned rgb, unsigned alpha = 255)
    {
        return (alpha << 24) | ((rgb & 0xFFu) << 16) | (((rgb >> 8) & 0xFFu) << 8) |
               ((rgb >> 16) & 0xFFu);
    }

    /* Surfaces */
    inline ImU32 OUTLINE      = Hex(0x2A3342);
    inline ImU32 PANEL_BG        = Hex(0x0F1116);
    inline ImU32 CONTENT_BG      = Hex(0x0F1116);
    inline ImU32 CARD_BG         = Hex(0x181B23);
    inline ImU32 SIDEBAR_BG      = Hex(0x11141A);
    inline ImU32 RULE         = Hex(0x232A36);
    /*
     * The transparent end of a rule gradient, and deliberately the same RGB as
     * RULE with only the alpha at zero. ImDrawList interpolates straight, not
     * premultiplied, vertex colours, so fading to a transparent black instead
     * drags the middle of the ramp toward black and the rule reads as a dirty
     * smear rather than a clean fade.
     */
    inline ImU32 RULE_FADE     = Hex(0x26262E, 0);
    inline ImU32 CARD_RING     = Hex(0x262C38);
    inline ImU32 HEADER_TOP      = Hex(0x161A23);
    inline ImU32 HEADER_BOTTOM   = Hex(0x151921);
    inline ImU32 GROUP_HEADER_TOP = Hex(0x171B23);
    inline ImU32 GROUP_HEADER_BOTTOM = Hex(0x171B23);
    inline ImU32 FOOTER_TOP      = Hex(0x101319);
    inline ImU32 FOOTER_BOTTOM   = Hex(0x0F1217);
    inline ImU32 SUNKEN_BG       = Hex(0x11151C);
    inline ImU32 SUNKEN_RING   = Hex(0x3A4456);
    inline ImU32 INPUT_RING    = Hex(0x2A3342);
    inline ImU32 SELECTED_BG     = Hex(0x1D2330);
    inline ImU32 POPUP_BG        = Hex(0x161A23);
    inline ImU32 POPUP_RING    = Hex(0x2A3342);   /* dialogs and popups */
    inline ImU32 PANEL_RING    = Hex(0x2A3342);   /* the main panel shell */
    inline ImU32 HOVER_BG        = Hex(0x1B2029);
    inline ImU32 MODAL_BODY_BG    = Hex(0x13161D);   /* dialog body */
    /* Dialog list column, and the profile stat cards. */
    inline ImU32 LIST_WELL_BG     = Hex(0x0F1218);
    inline ImU32 ROW_RULE      = Hex(0x232935);   /* list row separator */
    inline ImU32 DETAIL_RULE   = Hex(0x232A36);   /* detail-pane rule */

    /* Buttons */
    inline ImU32 BUTTON_FACE      = Hex(0x1B2029);
    inline ImU32 BUTTON_FACE_HOVER   = Hex(0x232A36);
    inline ImU32 BUTTON_RING      = Hex(0x2A3342);
    constexpr ImU32 BUTTON_TEXT      = Hex(0xF2F4F8);
    constexpr ImU32 TEXT_ON_ACCENT     = Hex(0xFFFFFF);
    constexpr ImU32 DANGER_TEXT   = Hex(0xFF7F90);
    constexpr ImU32 DANGER_FACE   = Hex(0x1D1416);
    constexpr ImU32 DANGER_RING   = Hex(0x3A2A2E);

    /* Text */
    constexpr ImU32 TEXT_TITLE    = Hex(0xF2F4F8);
    constexpr ImU32 TEXT_STRONG   = Hex(0xE6EAF2);
    constexpr ImU32 TEXT_ON       = Hex(0xE9ECF2);
    constexpr ImU32 TEXT_OFF      = Hex(0xC3C9D5);
    constexpr ImU32 TEXT_LABEL    = Hex(0xE9ECF2);
    constexpr ImU32 TEXT_GROUP    = Hex(0xF2F4F8);
    constexpr ImU32 TEXT_CARD_TITLE = Hex(0x7D879A);   /* section title above a card */
    constexpr ImU32 TEXT_TAB_ACTIVE    = Hex(0xF2F4F8);
    constexpr ImU32 TEXT_TAB_INACTIVE   = Hex(0xB9C1D0);
    constexpr ImU32 TEXT_DIM      = Hex(0x7A8496);
    /* List metadata and stat captions. */
    constexpr ImU32 TEXT_META     = Hex(0x8D97AA);
    constexpr ImU32 TEXT_CATEGORY = Hex(0x5E6879);
    constexpr ImU32 TEXT_FAINT    = Hex(0x3A4456);
    constexpr ImU32 TEXT_ROW_SELECTED    = Hex(0xEEEEF4);   /* selected list rows */
    constexpr ImU32 TEXT_DIALOG_TITLE   = Hex(0xB4B4C0);   /* modal titles */
    constexpr ImU32 TEXT_PICKER_TITLE = Hex(0xB0B0BC);   /* colour picker title */
    constexpr ImU32 TEXT_KEY      = Hex(0x6A6A75);   /* key/value rows, key side */
    constexpr ImU32 TEXT_VALUE    = Hex(0xD6D6DE);   /* key/value rows, value side */
    constexpr ImU32 TEXT_ROW_META  = Hex(0x4F4F5A);   /* list row metadata */
    constexpr ImU32 TEXT_SCRIPT_NAME   = Hex(0x8A8A95);   /* selected script name */
    constexpr ImU32 TEXT_STAT     = Hex(0xE2E2EA);   /* profile stat figures */
    constexpr ImU32 TEXT_CLOSE    = Hex(0x7B7B86);   /* modal close glyph */
    constexpr ImU32 TEXT_TAB_HOVER = Hex(0xE0E5EE);   /* sidebar tab hover */
    constexpr ImU32 KNOB         = Hex(0xF2F4F8);
    constexpr ImU32 ARROW        = Hex(0x9AA4B8);

    /**
     * The reference's layout numbers, in design pixels, plus the factor that
     * turns them into device pixels.
     *
     * The unit convention for the whole component: only the constants declared
     * in this header (these fields, the three corner radii, and literals
     * written to match the reference) are design pixels and need Scaled().
     * Everything that comes back from ImGui (GetCursorScreenPos,
     * GetItemRectMax, GetWindowPos) is already in device pixels and must never
     * be passed through Scaled(). At 100% DPI that mistake is invisible, so it
     * ships and then throws the rect clean off the panel on the first high-DPI
     * display.
     *
     * Every field carries its own default, so writing Layout{} produces a
     * fully populated struct with no constructor to call and nothing to new.
     * A struct like this is a value: assigning one copies all of it, and a
     * local one dies at the closing brace of the block that declared it.
     */
    struct Layout
    {
        float scale        = 1.0f;
        float windowWidth     = 720.0f;
        float windowHeight     = 600.0f;
        float sidebarWidth    = 150.0f;
        float headerHeight     = 60.0f;
        float footerHeight     = 54.0f;
        /** Content padding, and the gap between two cards. */
        float padding      = 12.0f;
        float groupHeaderHeight = 26.0f;
        float groupPadding    = 15.0f;
        float controlGap     = 6.0f;
        float rowHeight        = 30.0f;
        /**
         * The toggle switch's track height. Named for a tick box the control
         * has not been for some time, and not to be confused with
         * `trackHeight` below, which is the slider's and is a different number.
         */
        float checkboxSize   = 15.0f;
        float trackHeight      = 5.0f;
        float knobWidth       = 13.0f;
    };

    /**
     * The one Layout instance, and the only place `scale` lives.
     *
     * `inline` on a variable in a header means every .cpp that includes this
     * file shares the single object, instead of each getting a private copy.
     * Java would write this as a public static field on a class.
     *
     * Apply opens by assigning a fresh Layout{}, so every field is discarded
     * on each call. A tweak written before Init, or an adjustment made at
     * runtime and then followed by a re-apply, silently reverts and the panel
     * snaps back to the reference 672x552.
     */
    inline Layout       layout;

    /**
     * Converts a design pixel into a real screen pixel.
     *
     * Every size in this header is written the way the design reference wrote
     * it, at 100% Windows scaling. On a 150% display each of those numbers has
     * to be multiplied by 1.5 before it reaches a draw call, and this is the
     * one place that multiply happens. Skip it anywhere and that single
     * element stays at its 100% size while the panel around it grows. Apply it
     * twice, or apply it to a coordinate ImGui handed back, and the element
     * lands somewhere off the panel entirely.
     *
     * This is the Scaled(...) that appears on nearly every line of drawing
     * code in the project, so it is worth reading the rule in Layout above
     * before touching any of it.
     *
     * @param designPixels a size taken from the design, at 100% scaling
     * @return the same size in real pixels for this monitor
     */
    inline float Scaled(float designPixels) { return designPixels * layout.scale; }

    /**
     * The accent for this frame, republished by SetAccent and read by Tinted
     * and by the washes. Not persisted here: that is config.
     */
    inline ImU32         accent      = Hex(0x4C8DFF);

    /**
     * A fixed grey, despite the name. SetAccent does not touch it and nothing
     * derives it from `accent`, so the checkbox ring will never follow the
     * colour picker however much the name suggests it should.
     */
    inline ImU32         activeRing = Hex(0x3A3A44);

    /**
     * Resets Layout and the whole ImGuiStyle, configures both in design
     * pixels, then DPI-scales the style in one pass.
     *
     * Call once at startup and again on a DPI change; the two resets are what
     * make that second call safe.
     *
     * @param dpiScale 1.0 at 100% Windows scaling, 1.5 at 150%, and so on
     */
    void Apply(float dpiScale);

    /**
     * Publishes the resolved accent for the frame.
     *
     * Must run before anything that tints: Panel::Draw calls it before pushing
     * a font or drawing a single pixel, because a surface drawn earlier would
     * use the previous frame's accent and the panel visibly tears into two
     * colours while the picker is being dragged.
     */
    void SetAccent(ImU32 accentColor);

    /**
     * Re-derives every surface colour from the theme colour: each shipped
     * surface keeps its brightness and takes the theme's hue, with its
     * saturation scaled by how saturated the theme is next to the shipped
     * blue. `surfaceAlpha` is the panel's opacity over the blurred backdrop;
     * cards sit lighter still. Cheap no-op when nothing changed.
     */
    void SetTheme(ImU32 themeColor, float surfaceAlpha);

    /**
     * Blends two packed colours channel by channel.
     *
     * @param from     the colour at fraction 0
     * @param to       the colour at fraction 1
     * @param fraction clamped to 0..1 by the caller, not here
     */
    ImU32 Mix(ImU32 from, ImU32 to, float fraction);

    /**
     * How hovered an item is, from 0 to 1, eased and remembered across frames.
     *
     * Hover used to be a bare bool, so every highlight in the menu appeared and
     * vanished on a single frame. Sweeping the pointer down a list of rows made
     * the whole column flash. This gives each item its own ramp, so the fill
     * arrives over about a tenth of a second and leaves slightly slower.
     *
     * Call it once per item per frame, straight after submitting that item,
     * with the id ImGui gave it. State is keyed on that id and reclaimed a few
     * frames after an item stops asking, so a menu that changes shape does not
     * leak slots. If every slot is taken the value falls back to a hard 0 or 1,
     * which is the behaviour this replaced: degraded, never wrong.
     *
     * @param id      ImGui::GetItemID() for the item just submitted
     * @param hovered whether it is hovered this frame
     * @return        0 to 1, already smoothed, ready to feed straight to Mix
     */
    float HoverFade(ImGuiID id, bool hovered);

    /*
     * Corner radii, in design pixels: pass these through Scaled() everywhere
     * except when handing them to ImGuiStyle inside Apply, where ScaleAllSizes
     * does the multiply afterwards and Scaled() would double it.
     *
     * The reference uses 3 for the panel; 6 is a deliberate departure, asked
     * for because the tighter radius reads as square at this size. Cards and
     * buttons stay on the reference values, where `button{border-radius:1px}`
     * is a global rule so every button is 1px however large it is.
     */
    constexpr float PANEL_RADIUS  = 14.0f;   /* panel, modals, picker popup, avatar */
    constexpr float CARD_RADIUS   = 10.0f;   /* cards, inputs, tracks, popups, chips */
    constexpr float BUTTON_RADIUS = 8.0f;   /* every <button>, and the slider knob */

    /*
     * The radii actually drawn with, seeded from the constants above and then
     * owned by the Style tab.
     *
     * Variables rather than constants because the menu can restyle itself while
     * it is running: the constants stay as the shipped defaults and the values
     * below are what every draw call reads. Panel::Draw republishes them from
     * Settings once per frame, before anything is measured, for the same reason
     * the accent is republished there: a radius that changed halfway through a
     * frame would round the header to one value and the footer to another.
     *
     * Still design pixels, so they still go through Scaled() at the point of
     * use, exactly like the constants they replace.
     */
    inline float panelRadius  = PANEL_RADIUS;
    inline float cardRadius   = CARD_RADIUS;
    inline float buttonRadius = BUTTON_RADIUS;

    /*
     * The sidebar's live values, likewise seeded and then owned by the Style
     * tab, and documented here for the same reason the radii above are: these
     * are what the draw calls read, and the numbers they are seeded from are
     * the look the menu ships with.
     *
     * The two opacities are fractions, not percentages. A slider's slot is an
     * int, so Settings stores whole percents and Panel::Draw divides by 100
     * when it republishes here, once per frame and before anything is
     * measured. `tabPillRadius` is a design pixel like every other size in
     * this header, so it still goes through Scaled() at the point of use;
     * skip that and the pill keeps its 100% size while the sidebar around it
     * grows on a high-DPI display.
     */
    inline float tabPillOpacity = 0.30f;
    inline float tabPillRadius  = 8.0f;   /* design pixels */
    inline float iconOpacity    = 1.0f;

    /*
     * The drop shadow, likewise seeded and then owned by the Style tab.
     *
     * `shadowSpread` is how far the cast reaches beyond the panel, in design
     * pixels. `shadowStrength` scales the peak alpha of the stack: 0.6 is the
     * shipped weight, and 1.0 is the nominal full weight the Style tab's
     * percentage is taken against, which is why the shipped slider reads 60.
     * Reseeding this to 1.0 to make the two agree would darken the shadow for
     * every existing user, which the defaults block in vars.h promises will
     * not happen.
     *
     * `shadowColor`'s alpha is not ignored. DropShadow folds it into the peak
     * instead of carrying it onto each layer, because the stack already builds
     * its falloff out of that peak and a per-layer alpha would be composited
     * in a second time. The trap is that the picker's alpha slider therefore
     * fades the whole cast, and dragging it to zero removes the shadow
     * outright: the user then goes looking for the strength slider to explain
     * a shadow the colour picker turned off.
     */
    inline float shadowSpread   = 30.0f;
    inline float shadowStrength = 0.6f;
    inline ImU32 shadowColor    = Hex(0x000000);

    /**
     * The accent wash the reference layers over its grey surfaces.
     *
     * The CSS being reproduced stacks two backgrounds, a tinted fade over a
     * grey ramp:
     *     background: linear-gradient(180deg, tint, rgba(0,0,0,0)),
     *                 linear-gradient(180deg, #1f1f26, #121216)
     * The first background is on top, so this is a tinted fade composited over
     * the grey. Without it every surface reads as flat neutral grey.
     *
     * The ImDrawList* is a borrowed pointer. ImGui owns that list, hands it
     * out for the current frame, and reuses it on the next one, so nothing
     * here stores it and nothing here frees it. C++ has no garbage collector:
     * a pointer is an address, and keeping one alive past the thing it points
     * at is the caller's mistake to avoid.
     *
     * @param drawList    the frame's draw list, borrowed for the call only
     * @param topLeft     the rect's upper-left corner, in device pixels
     * @param bottomRight the rect's lower-right corner, in device pixels
     * @param amount      accent alpha at the lit end, 0.11 for a header
     * @param fadeEnd     the fraction of the height at which the fade reaches
     *                    zero, matching CSS stops like "rgba(0,0,0,0) 55%".
     *                    Zero or less is read as 1.0, so a caller that
     *                    computes it and lands on zero gets a full-height wash
     *                    at full strength rather than nothing at all.
     * @param fromBottom  true for the footer's 0deg, which runs upward
     * @param cornerFlags which corners `rounding` caps. It only caps when the
     *                    flag family matches the direction: fromBottom pairs
     *                    with ImDrawFlags_RoundCornersBottom, the default
     *                    direction with RoundCornersTop. A mismatch is not an
     *                    error, it just skips the cap and leaves two bright
     *                    accent nibs poking outside the panel radius.
     */
    void TintWash(ImDrawList* drawList, ImVec2 topLeft, ImVec2 bottomRight, float amount,
                  float fadeEnd = 1.0f, bool fromBottom = false, float rounding = 0.0f,
                  ImDrawFlags cornerFlags = ImDrawFlags_None);

    /**
     * The card wash: the same accent-over-grey model as TintWash, but running
     * top-left to bottom-right instead of straight down.
     *
     * The angle is fixed at 170deg in the body and there is no parameter for
     * it; every call site passes the same 0.045 / 0.60 pair the reference uses
     * for cards. Because the alpha is evaluated per corner and clamped, the
     * interior is an approximation of the CSS gradient rather than a
     * reproduction of it.
     */
    void TintWashDiagonal(ImDrawList* drawList, ImVec2 topLeft, ImVec2 bottomRight,
                          float amount, float fadeEnd);

    /**
     * The panel-wide overlay sitting above everything at z-index 60.
     *
     * White .035 fading out by 22%, then transparent until 70%, then black .12
     * at the bottom. It is what stops the panel looking uniformly lit.
     *
     * Written for the panel and nothing else: it assumes a rect tall enough
     * that 22% of the height clears `rounding` and 70% still leaves room below
     * it. On a short rect the top band inverts and ImGui draws a back-facing
     * quad, so the highlight either vanishes or lands upside down.
     */
    void Sheen(ImDrawList* drawList, ImVec2 topLeft, ImVec2 bottomRight,
               float rounding = 0.0f);

    /**
     * Paints the sliver between a square corner and a rounded one, giving a
     * gradient the rounded corners it cannot be drawn with.
     *
     * AddRectFilledMultiColor takes four corner colours but no rounding, so
     * every gradient here is square. The reference rounds several of them by
     * clipping (`overflow:hidden` on the panel, `1px 1px 0 0` on card heads),
     * and ImDrawList has no rounded clip. Painting the corner back out in the
     * surrounding colour is the equivalent.
     *
     * Filled as horizontal strips rather than one polygon: the shape is
     * concave, and ImDrawList's convex fill would lay its anti-aliased fringe
     * on the wrong side of the arc. The strips are hard-edged, but the rounded
     * outline stroked over the top covers the stepping.
     *
     * Ordering is fixed. It paints opaque, so it must come after every fill,
     * gradient and wash that covers the rect, and the rounded outline has to
     * be stroked after it: an outline stroked before is erased at the four
     * arcs and the card looks notched.
     *
     * @param radius       the corner radius, already through Scaled()
     * @param outsideColor what actually lies beyond the arc, and only usable
     *                     where such a colour exists: CONTENT_BG behind a
     *                     card, SUNKEN_BG behind a hotkey chip. Over a modal
     *                     dim or over live panel content there is none, and
     *                     the carve draws four bright notches at the corners;
     *                     use the rounded VerticalGradient overload there.
     * @param carveTop     carve the two upper corners
     * @param carveBottom  carve the two lower corners
     */
    void CarveCorners(ImDrawList* drawList, ImVec2 topLeft, ImVec2 bottomRight, float radius,
                      ImU32 outsideColor, bool carveTop = true, bool carveBottom = true);

    /**
     * Blends the live accent into `base` at `amount`.
     *
     * The reference tints several surfaces this way rather than using flat
     * greys, which is what stops the panel reading as a dead grey slab:
     *     ring .16   group head .11   panel .055   card .045
     * Because it reads the current accent, retinting follows the colour
     * picker, and it is only correct after SetAccent has run for this frame.
     *
     * Only RGB is blended; `base`'s alpha survives untouched. Tinting a colour
     * that was deliberately transparent, RULE_FADE for one, gives a
     * differently-coloured but still invisible result, so the call looks like
     * it did nothing.
     *
     * @return a new packed colour; `base` itself is a copy and is unchanged
     */
    ImU32 Tinted(ImU32 base, float amount);

    /**
     * The signature bevel every surface in the reference wears: a fill, a ring
     * one pixel outside the rect, then the 1px black border on the rect.
     *
     * The ring living outside means callers have to leave a pixel of margin,
     * or two adjacent frames overlap rings into a doubled line.
     *
     * @param fillColor a zero ImU32 means "skip the fill layer"
     * @param ringColor a zero ImU32 means "skip the ring layer"
     * @param rounding  a negative value means "the card radius, scaled". A
     *                  default argument in C++ has to be a compile-time
     *                  constant, and the radii are design pixels that need the
     *                  DPI multiply like every other measurement, so the real
     *                  default is resolved in the body. C++ default arguments
     *                  are also why there is one function here where Java
     *                  would need two overloads.
     */
    void FramedRect(ImDrawList* drawList, ImVec2 topLeft, ImVec2 bottomRight, ImU32 fillColor,
                    ImU32 ringColor, float rounding = -1.0f);

    /**
     * A square two-stop vertical ramp, corners included.
     *
     * Everything drawn with AddRectFilledMultiColor is square by construction,
     * so any rounding on a gradient has to be faked afterwards by CarveCorners
     * or by the overload below.
     */
    void VerticalGradient(ImDrawList* drawList, ImVec2 topLeft, ImVec2 bottomRight,
                          ImU32 topColor, ImU32 bottomColor);

    /**
     * Vertical gradient with rounded corners on one end.
     *
     * For surfaces the reference clips round where CarveCorners cannot help,
     * because what lies outside the arc is not a flat known colour: the modal
     * headers sit over a translucent dim, the picker header over arbitrary
     * panel content. The `rounding` rows at whichever end the flags name are
     * stamped as a rounded solid, and the ramp is shortened to meet them at
     * the value it has reached there, so the cap is flat where the reference
     * still ramps. Over a few pixels of a 30px ramp that is under 1/255.
     *
     * Two functions share the name VerticalGradient and the compiler picks by
     * argument list, exactly as Java overloads do.
     *
     * @param cornerFlags one end only. ImDrawFlags_RoundCornersTop is tested
     *                    first and wins outright, so passing both families (or
     *                    RoundCornersAll) caps the top and squares the bottom
     *                    without complaint, which on a footer shows as a pair
     *                    of dark wedges where the panel radius should be.
     */
    void VerticalGradient(ImDrawList* drawList, ImVec2 topLeft, ImVec2 bottomRight,
                          ImU32 topColor, ImU32 bottomColor, float rounding,
                          ImDrawFlags cornerFlags);
}
