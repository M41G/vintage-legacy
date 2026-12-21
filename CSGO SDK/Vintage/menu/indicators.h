#pragma once

// The cheat's status pills (LC, LBY, tick shift, bomb...), handed to the menu's HUD each frame and drawn there,
// where ImGui gives them anti-aliased shapes and the blurred backdrop. No ImGui here: the cheat side includes it.
namespace menu
{
    struct IndicatorRow
    {
        char     id[16]    = "";
        char     title[48] = "";
        char     value[48] = "";      // short text after the title, "" for none
        char     glyph[8]  = "";      // a weapon-icon glyph drawn instead of a line icon, "" for none
        unsigned color      = 0;      // state colour, packed like IM_COL32 (0xAABBGGRR)
        unsigned valueColor = 0;
        bool     enabled    = false;  // off rows still fade out
        float    progress   = -1.0f;  // 0..1 drawn as a ring around the icon, below 0 for none
        unsigned titleColor = 0;      // the title's own colour, 0 to draw it in the state colour
    };

    void SetIndicators(const IndicatorRow* rows, int count);

    /**
     * The two arrows round the crosshair: where the real and the fake point, in degrees from the camera's view
     * (0 = the way we look, positive = to our left, as yaw runs). `shown` false hides them.
     */
    void SetArrows(float realFromView, float fakeFromView, bool shown);

    // the net info bar along the bottom: ping, fps, server frame-time variance (ms), speed; `shown` false hides it
    struct NetInfoValues
    {
        int      ping = 0, fps = 0, speed = 0;
        float    variance = 0.0f;
        unsigned color = 0; // the numbers' colour, packed like IM_COL32
        bool     shown = false;
    };

    void SetNetInfo(const NetInfoValues& values);

    // the nade helper's tags in the world: a stand spot's (grenade icon, names) or an aim point's (dot, title, sub line)
    struct NadeTag
    {
        float    x = 0.0f, y = 0.0f; // game screen pixels: a spot tag's bottom centre, an aim tag's dot
        char     glyph[4] = "";      // a weapon-icon glyph for a spot tag, "" for an aim tag (a dot)
        unsigned color = 0;          // the icon's or the dot's colour, packed like IM_COL32
        unsigned accent = 0;         // the divider and the dot's glow, 0 for the HUD's accent (or the dot's own colour)
        char     lines[8][96] = {};  // a spot's names, or an aim tag's title
        int      lineCount = 0;
        char     sub[96] = "";       // an aim tag's smaller, dimmer line, "" for none
        float    alpha = 1.0f;
    };

    // this frame's tags; screen size is the game's, which WorldToScreen worked in
    void SetNadeTags(const NadeTag* tags, int count, float screenWidth, float screenHeight);
}
