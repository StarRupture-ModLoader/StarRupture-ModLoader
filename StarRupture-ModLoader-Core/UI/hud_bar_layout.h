#pragma once

// Where the loader's bottom-left bar sits on screen. Pure arithmetic, no ImGui,
// so the clamping and the resolution-independent storage can be unit tested.
//
// A bar position is its bottom-left corner. It is stored as a fraction of the
// display (0..1 on each axis) so it lands in the same relative spot after a
// resolution change, and clamped against the bar's real size every time it is
// drawn so the whole bar always stays on screen.

namespace UI::HudBarLayout
{
    struct Point
    {
        float x = 0.0f;
        float y = 0.0f;
    };

    // Distance from the screen edges of the bar's default spot.
    constexpr float kEdgePad = 10.0f;

    inline Point DefaultPos(Point display)
    {
        return { kEdgePad, display.y - kEdgePad };
    }

    // Keep a stored fraction inside 0..1. A NaN (hand-edited ini) comes back 0.
    inline float ClampFraction(float f)
    {
        if (!(f >= 0.0f)) return 0.0f;
        if (f > 1.0f)     return 1.0f;
        return f;
    }

    inline Point ToFraction(Point bottomLeft, Point display)
    {
        if (display.x <= 0.0f || display.y <= 0.0f)
            return { 0.0f, 1.0f };
        return { ClampFraction(bottomLeft.x / display.x),
                 ClampFraction(bottomLeft.y / display.y) };
    }

    inline Point FromFraction(float fx, float fy, Point display)
    {
        return { ClampFraction(fx) * display.x, ClampFraction(fy) * display.y };
    }

    // Move a bottom-left corner so a bar of the given size fits inside the
    // display. A bar larger than the display pins to the top-left.
    inline Point Clamp(Point bottomLeft, Point size, Point display)
    {
        float maxX = display.x - size.x;
        if (maxX < 0.0f) maxX = 0.0f;
        float x = bottomLeft.x;
        if (x > maxX) x = maxX;
        if (x < 0.0f) x = 0.0f;

        float minY = size.y < display.y ? size.y : display.y;
        float y = bottomLeft.y;
        if (y > display.y) y = display.y;
        if (y < minY)      y = minY;
        return { x, y };
    }
}
