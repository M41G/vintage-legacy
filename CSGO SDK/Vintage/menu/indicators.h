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
}
