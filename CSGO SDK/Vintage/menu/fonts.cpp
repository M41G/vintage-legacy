#include "../../Renderer/Textures/weaponicons.h"
#include "fonts.h"

#include <windows.h>
#include <cmath>
#include <algorithm>
#include <cstring>
#include <string>

/*
 * Builds the ImGui font atlas from five faces read off the live Windows font
 * directory, with both pixel size and letter tracking pre-multiplied by the
 * DPI scale.
 *
 * It owns the path construction, the Clear/Build pair that makes this a full
 * rebuild, the rasteriser settings, the px sizes and tracking constants, and
 * the fallback chain. It does no GPU work: the atlas texture is created lazily
 * by ImGui_ImplDX11_NewFrame the first time it sees a null sampler, so this
 * file finishes with pixels in system memory only, and it never invalidates
 * the backend's existing texture, which is precisely what a second call would
 * need.
 *
 * Called once, from Panel::Init. See the rebuild and locked-atlas warnings on
 * LoadFonts in fonts.h before calling it again.
 */
namespace menu
{
    /*
     * Unnamed namespace: Load is private to this file, the way a helper a
     * JavaScript module never exports cannot be reached from outside it.
     */
    namespace
    {
        /**
         * Resolves a face inside the Windows fonts directory and adds it to
         * the atlas with the design's tracking and oversampling.
         *
         * Both numbers arrive already in device pixels. GlyphExtraSpacing.x is
         * absolute pixels per glyph and does not follow the font size, so a
         * tracking value that lost its DPI multiply stays frozen at 100% while
         * the glyphs grow: at 200% the title's spacing is visually half what
         * the design asks and the tab labels stop lining up with the sidebar
         * rules.
         *
         * @param fileName   file name only, such as "tahoma.ttf"
         * @param pixelSize  em size in device pixels
         * @param tracking   extra pixels between glyphs, in device pixels
         * @param playerNames  true for a face that draws player names: Greek
         *                     and Cyrillic too, about five times the glyphs
         * @return           the new face, or null if the file is missing, in
         *                   which case the caller picks a fallback
         */
        ImFont* Load(ImFontAtlas* atlas, const char* fileName, float pixelSize, float tracking,
                     bool playerNames = false)
        {
            /*
             * A fixed-size buffer of MAX_PATH WIDE characters living on the
             * stack. It is not a String and it does not grow: nothing
             * bounds-checks it for us, and it ceases to exist at the closing
             * brace of this function, which is why the path is consumed below
             * rather than stored anywhere.
             *
             * The W form, not the A form. The A forms of these calls convert
             * through the process code page, so a path holding a character that
             * code page cannot spell comes back mangled and the font silently
             * does not load. This particular directory is C:\Windows on every
             * machine anyone has met, so the fix is insurance rather than a
             * repair; the path layer is wide end to end so that no later reader
             * has to work out which of these calls was the safe one.
             *
             * GetWindowsDirectoryW returns the path with NO trailing backslash,
             * and on overflow returns the size it wanted rather than a length,
             * which is why the guard tests the result against MAX_PATH and the
             * join below opens with a backslash. Drop that backslash and every
             * path becomes C:\WindowsFonts\..., every face fails, and the menu
             * falls back to ProggyClean with nothing on screen to explain it.
             */
            WCHAR      path[MAX_PATH];
            const UINT directoryLength = GetWindowsDirectoryW(path, MAX_PATH);
            if (directoryLength == 0 || directoryLength >= MAX_PATH)
                return nullptr;

            /*
             * Only the system directory is searched. The per-user font folder
             * under %LOCALAPPDATA% is never consulted, so a user-installed
             * copy of Tahoma is invisible here and falls through to the
             * fallback.
             *
             * Joined by hand rather than with a wide printf, because `%s` to a
             * wide printf means a NARROW string under conformance mode and a
             * wide one without it: the same line would read fileName as two
             * different types depending on a compiler switch. L"\\Fonts\\" is
             * seven wide characters and carries no terminator of its own; the
             * one that ends the path comes from the conversion after it, so at
             * least one character has to be left for it.
             */
            const UINT room = MAX_PATH - directoryLength;
            if (room < 8)
                return nullptr;
            std::memcpy(path + directoryLength, L"\\Fonts\\", 7 * sizeof(WCHAR));
            if (MultiByteToWideChar(CP_UTF8, 0, fileName, -1, path + directoryLength + 7,
                                    static_cast<int>(room - 7)) <= 0)
                return nullptr;

            /*
             * Back to narrow, and specifically to UTF-8, because that is what
             * ImGui's file API expects: AddFontFromFileTTF hands the name to
             * ImFileOpen, which widens it with MultiByteToWideChar(CP_UTF8)
             * and calls _wfopen. So a path is not simply narrow here, it is
             * narrow in one particular encoding, and the A form fed it code
             * page bytes that ImGui then read as UTF-8. Identical for the
             * ASCII this build asks for and wrong for anything else, which is
             * the shape of bug that survives every test anyone runs.
             *
             * Three bytes per wide character is the true bound. A character in
             * the basic plane costs at most three UTF-8 bytes, and one above it
             * costs four but arrives as a surrogate PAIR, so two wide
             * characters, which is under the bound rather than over it.
             */
            char utf8Path[MAX_PATH * 3];
            if (WideCharToMultiByte(CP_UTF8, 0, path, -1, utf8Path,
                                    static_cast<int>(sizeof(utf8Path)), nullptr, nullptr) == 0)
                return nullptr;

            ImFontConfig config;
            config.GlyphExtraSpacing.x = tracking;
            config.OversampleH         = 2;
            config.OversampleV         = 1;
            config.PixelSnapH          = true;
            // both with the arrow in nade lineup titles ("From \u2192 To"); names add Latin Extended, Greek and
            // Cyrillic with their punctuation
            static const ImWchar latin[] = { 0x0020, 0x00FF, 0x2192, 0x2192, 0 };
            static const ImWchar names[] = { 0x0020, 0x024F, 0x0370, 0x052F, 0x2010, 0x205E, 0x2192, 0x2192, 0 };
            config.GlyphRanges         = playerNames ? names : latin;
            return atlas->AddFontFromFileTTF(utf8Path, pixelSize, &config);
        }
    }

    Fonts LoadFonts(float dpiScale)
    {
        /*
         * Clear, not append. Every ImFont a previous call returned dies here,
         * including the five Panel::fonts is still holding.
         */
        ImFontAtlas* atlas = ImGui::GetIO().Fonts;
        atlas->Clear();

        /*
         * body goes first on purpose: the first font added becomes ImGui's
         * default face for anything drawn without an explicit PushFont. Put
         * monospace or title first and every un-pushed string in the program,
         * tooltips and asserts included, renders in Courier New or in
         * wide-tracked bold.
         */
        const float scale = dpiScale;
        Fonts fonts;
        // names: the player list and the spectators (body), the event log and nade tags (indicatorValue)
        fonts.body        = Load(atlas, "segoeui.ttf",  15.0f * scale, 0.0f, true);
        fonts.monospace   = Load(atlas, "segoeui.ttf",  14.0f * scale, 0.0f);
        fonts.groupHeader = Load(atlas, "segoeuib.ttf", 12.5f * scale, 2.0f * scale);
        fonts.tabLabel    = Load(atlas, "segoeui.ttf",  15.5f * scale, 0.0f);
        fonts.title       = Load(atlas, "segoeuib.ttf", 19.0f * scale, 1.7f * scale);
        /* the watermark sizes with the screen, like the cheat's indicator panels, not with the menu scale */
        const float displayHeight = ImGui::GetIO().DisplaySize.y > 0.0f ? ImGui::GetIO().DisplaySize.y
                                                                        : static_cast<float>(GetSystemMetrics(SM_CYSCREEN));
        const float screenScale = std::fmax(displayHeight / 1080.0f, 1.0f);
        fonts.brand       = Load(atlas, "calibrib.ttf", 32.0f * screenScale, 0.0f);
        fonts.brandLine   = Load(atlas, "calibri.ttf",  16.0f * screenScale, 0.0f);
        fonts.indicator      = Load(atlas, "calibrib.ttf", 27.5f * screenScale, 0.0f);
        fonts.indicatorValue = Load(atlas, "calibri.ttf",  16.5f * screenScale, 0.0f, true);

        /*
         * A missing system font collapses onto body, and a missing body onto
         * ImGui's built-in bitmap face, so the menu still renders on a
         * stripped install. Only in a build with asserts compiled out, though:
         * AddFontFromFileTTF fires IM_ASSERT_USER_ERROR("Could not load font
         * file!") before it returns null, so a Debug build stops at the assert
         * dialog instead of reaching any of this.
         */
        /* The atlas only borrows the bytes: they live in the DLL for its whole life. */
        ImFontConfig weaponConfig;
        weaponConfig.FontDataOwnedByAtlas = false;
        fonts.weaponIcons = atlas->AddFontFromMemoryTTF(weaponicons, static_cast<int>(sizeof(weaponicons)),
                                                        18.0f * scale, &weaponConfig);

        // the ESP's pixel face sits beside the game: only loaded when the file is there (a missing file asserts in Debug).
        // Drawn at whole multiples of its 10 px design size, unsmoothed, so it stays crisp
        {
            WCHAR path[MAX_PATH];
            const DWORD length = GetModuleFileNameW(nullptr, path, MAX_PATH);
            std::wstring file(path, length);
            file = file.substr(0, file.find_last_of(L"\\/") + 1) + L"vintage_fonts\\smallest_pixel-7.ttf";
            char utf8Path[MAX_PATH * 3];
            if (GetFileAttributesW(file.c_str()) != INVALID_FILE_ATTRIBUTES
                && WideCharToMultiByte(CP_UTF8, 0, file.c_str(), -1, utf8Path, static_cast<int>(sizeof(utf8Path)), nullptr, nullptr) != 0)
            {
                ImFontConfig pixelConfig;
                pixelConfig.OversampleH = 1;
                pixelConfig.OversampleV = 1;
                pixelConfig.PixelSnapH  = true;
                fonts.pixel = atlas->AddFontFromFileTTF(utf8Path, 10.0f * (std::max)(1.0f, std::round(scale)), &pixelConfig);
            }
        }

        ImFont* fallback = atlas->AddFontDefault();
        if (!fonts.body)        fonts.body        = fallback;
        if (!fonts.monospace)   fonts.monospace   = fonts.body;
        if (!fonts.groupHeader) fonts.groupHeader = fonts.body;
        if (!fonts.tabLabel)    fonts.tabLabel    = fonts.body;
        if (!fonts.title)       fonts.title       = fonts.body;
        if (!fonts.brand)       fonts.brand       = fonts.title;
        if (!fonts.brandLine)   fonts.brandLine   = fonts.body;
        if (!fonts.indicator)      fonts.indicator      = fonts.title;
        if (!fonts.indicatorValue) fonts.indicatorValue = fonts.body;
        if (!fonts.weaponIcons) fonts.weaponIcons = fonts.body;
        if (!fonts.pixel)       fonts.pixel       = fonts.monospace;

        /*
         * Rasterises into system memory only. The upload happens later, on the
         * first ImGui_ImplDX11_NewFrame, which is why Panel::Init may run this
         * before a single frame has been drawn.
         *
         * The local struct itself dies at this closing brace, so the return
         * copies its five pointers out to the caller. That is safe only
         * because the ImFont objects they name belong to the atlas, not to
         * this frame.
         */
        atlas->Build();
        return fonts;
    }
}
