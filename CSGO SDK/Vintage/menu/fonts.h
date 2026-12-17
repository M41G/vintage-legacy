#pragma once
#include "imgui.h"

/*
 * The font set the design needs, and the one call that builds it.
 *
 * It owns the naming of the five roles and nothing else: no font data is
 * embedded, no path lives here, and the sizes and tracking values are decided
 * in fonts.cpp. There is no unload, no per-face reload and no glyph range
 * control, so the atlas is default Latin only and a Cyrillic or CJK player
 * name draws as boxes.
 *
 * Panel holds one Fonts by value and hands it out through Panel::GetFonts;
 * controls reach for the monospace face through there for numeric readouts.
 */
namespace menu
{
    /**
     * The five faces the design uses, as ImGui font handles.
     *
     * The reference uses Tahoma for UI text and Courier New for numeric
     * readouts. Both ship with Windows, so no font is embedded.
     *
     * Every member is a borrowed pointer. The ImFont objects live in ImGui's
     * font atlas, which owns and frees them; this struct is five addresses and
     * nothing more, which is why copying it is free and why a rebuild of the
     * atlas leaves every copy of it pointing at freed memory.
     */
    struct Fonts
    {
        /** Tahoma. The default face for any text drawn without a PushFont. */
        ImFont* body        = nullptr;

        /** Courier New. Numeric readouts, where digits must not shift width. */
        ImFont* monospace   = nullptr;

        /** Tahoma Bold, small. Caps-style headers above a group of controls. */
        ImFont* groupHeader = nullptr;

        /** Tahoma Bold. Sidebar entries and tab labels. */
        ImFont* tabLabel    = nullptr;

        /** Tahoma Bold, largest. The widest letter tracking in the UI. */
        ImFont* title       = nullptr;

        /** Calibri Bold and Calibri. The watermark, drawn like the cheat's indicator panels. */
        ImFont* brand       = nullptr;
        ImFont* brandLine   = nullptr;

        /** Calibri, screen-scaled: the indicator pills' bold title and the value under it. */
        ImFont* indicator      = nullptr;
        ImFont* indicatorValue = nullptr;

        /** The cheat's embedded CS:GO weapon icon font (the ESP's); 'W' is the AK-47. */
        ImFont* weaponIcons = nullptr;

        /** Smallest Pixel-7, the ESP's own face, from the game's vintage_fonts folder (the launcher puts it there):
            the Players preview's ESP text. The monospace face when the file isn't there. */
        ImFont* pixel = nullptr;
    };

    /**
     * Clears and rebuilds the whole ImGui font atlas at the given DPI scale.
     *
     * A REBUILD, not an add: it frees every ImFont handed out by a previous
     * call. Nothing in the tree calls it twice, and a second call is not
     * simply supported. It invalidates the pointers Panel::fonts and the DX11
     * backend still hold, so a caller reacting to a DPI change also has to
     * call ImGui_ImplDX11_InvalidateDeviceObjects and store the new result
     * back into Panel::fonts, or the next PushFont draws garbage or crashes.
     *
     * Must be called outside a frame. The atlas is locked between
     * ImGui::NewFrame and ImGui::Render, so calling this from inside
     * Panel::Draw trips the "Cannot modify a locked ImFontAtlas" assert.
     *
     * @param dpiScale  1.0 at 96 DPI, 1.5 on a 150% display. Multiplies both
     *                  the pixel sizes and the tracking of every face.
     * @return          the five handles, by value. The struct is a copy, but
     *                  the fonts it points at are not: they belong to the
     *                  atlas this call just rebuilt.
     */
    Fonts LoadFonts(float dpiScale);
}
