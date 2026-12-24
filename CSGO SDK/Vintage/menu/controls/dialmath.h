#pragma once
#include <cmath>
#include <cstdlib>

/*
 * The dial's angle maths, without ImGui so it can be tested on its own. Angles
 * are degrees against straight ahead: 0 at the top, right positive, left negative.
 */
namespace menu
{
    constexpr int   DIRECTION_COUNT    = 8;
    constexpr float DIRECTION_STEP     = 45.0f;
    constexpr float DEGREES_PER_RADIAN = 57.29577951f;

    /** The direction in words; each covers the 45 degrees around it. */
    inline const char* DirectionName(float degrees)
    {
        static const char* const NAMES[DIRECTION_COUNT] = {
            "Forward", "Right diagonal", "Right side", "Behind, right",
            "Behind", "Behind, left", "Left side", "Left diagonal",
        };
        // the mask wraps the negative (left) steps round to the end of the list
        return NAMES[std::lround(degrees / DIRECTION_STEP) & (DIRECTION_COUNT - 1)];
    }

    /**
     * The angle, -179..180 in whole degrees, of a mouse this far right of and
     * below the dial's centre. `snap` pulls it onto a direction within 4 degrees.
     */
    inline float DialAngle(float right, float down, bool snap)
    {
        constexpr int SNAP_DEGREES = 4;
        // 0 - down, not -down: a click on the very centre is then Forward, where -0 would make it Behind
        int degrees = static_cast<int>(std::lround(std::atan2(right, 0.0f - down) * DEGREES_PER_RADIAN));
        const int nearest = static_cast<int>(std::lround(degrees / DIRECTION_STEP) * DIRECTION_STEP);
        if (snap && std::abs(degrees - nearest) <= SNAP_DEGREES)
            degrees = nearest;
        return static_cast<float>(degrees == -180 ? 180 : degrees); // straight behind has one spelling
    }
}
