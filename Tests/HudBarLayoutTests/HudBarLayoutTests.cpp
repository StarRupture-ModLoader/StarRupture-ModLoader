// HudBarLayoutTests: where the loader's bottom-left bar sits, with no game and
// no ImGui. See Tests/README.md.

#include "hud_bar_layout.h"

#include <cmath>
#include <cstdio>
#include <limits>

using namespace UI::HudBarLayout;

namespace
{
    int g_failures = 0;

    void Check(bool ok, const char* what)
    {
        std::printf("  %s  %s\n", ok ? "ok  " : "FAIL", what);
        if (!ok)
            ++g_failures;
    }

    bool Near(float a, float b) { return std::fabs(a - b) < 0.01f; }
    bool Same(Point a, Point b) { return Near(a.x, b.x) && Near(a.y, b.y); }
}

int main()
{
    const Point hd{ 1920.0f, 1080.0f };
    const Point small{ 1280.0f, 720.0f };
    const Point bar{ 400.0f, 24.0f };

    std::printf("default position\n");
    Check(Same(DefaultPos(hd), { 10.0f, 1070.0f }), "bottom-left, 10 px from each edge");
    Check(Same(Clamp(DefaultPos(hd), bar, hd), { 10.0f, 1070.0f }), "the default spot needs no clamping");

    std::printf("clamping\n");
    Check(Same(Clamp({ 1900.0f, 500.0f }, bar, hd), { 1520.0f, 500.0f }), "pushed in from the right edge by the bar width");
    Check(Same(Clamp({ -50.0f, 500.0f }, bar, hd), { 0.0f, 500.0f }), "pushed in from the left edge");
    Check(Same(Clamp({ 100.0f, 1200.0f }, bar, hd), { 100.0f, 1080.0f }), "pushed up from below the bottom edge");
    Check(Same(Clamp({ 100.0f, 5.0f }, bar, hd), { 100.0f, 24.0f }), "pushed down so the top of the bar is on screen");
    Check(Same(Clamp({ 100.0f, 500.0f }, bar, hd), { 100.0f, 500.0f }), "a spot already on screen is untouched");
    Check(Same(Clamp({ 300.0f, 300.0f }, { 3000.0f, 24.0f }, hd), { 0.0f, 300.0f }), "a bar wider than the screen pins to the left edge");
    Check(Same(Clamp({ 300.0f, 300.0f }, { 400.0f, 2000.0f }, hd), { 300.0f, 1080.0f }), "a bar taller than the screen pins to the bottom");

    std::printf("fractions\n");
    const Point f = ToFraction({ 960.0f, 540.0f }, hd);
    Check(Near(f.x, 0.5f) && Near(f.y, 0.5f), "centre of the display is 0.5, 0.5");
    Check(Same(FromFraction(f.x, f.y, hd), { 960.0f, 540.0f }), "fraction round trip on the same display");
    Check(Same(FromFraction(f.x, f.y, small), { 640.0f, 360.0f }), "the same fraction lands mid-screen on a smaller display");
    Check(Near(ToFraction({ 5000.0f, -9.0f }, hd).x, 1.0f) && Near(ToFraction({ 5000.0f, -9.0f }, hd).y, 0.0f), "off-screen input is stored inside 0..1");
    Check(Near(ClampFraction(std::numeric_limits<float>::quiet_NaN()), 0.0f), "a NaN in the ini reads as 0");
    Check(Near(ClampFraction(7.0f), 1.0f) && Near(ClampFraction(-3.0f), 0.0f), "out-of-range ini values are pulled into 0..1");
    Check(Same(ToFraction({ 10.0f, 10.0f }, { 0.0f, 0.0f }), { 0.0f, 1.0f }), "a zero-size display does not divide by zero");

    std::printf("resolution change\n");
    // Bar parked at the bottom-right of a 4K display, then the game starts at 1280x720.
    const Point fr = ToFraction(Clamp({ 3800.0f, 2150.0f }, bar, { 3840.0f, 2160.0f }), { 3840.0f, 2160.0f });
    const Point onSmall = Clamp(FromFraction(fr.x, fr.y, small), bar, small);
    Check(onSmall.x >= 0.0f && onSmall.x + bar.x <= small.x + 0.01f, "bar is fully inside horizontally after the change");
    Check(onSmall.y - bar.y >= -0.01f && onSmall.y <= small.y + 0.01f, "bar is fully inside vertically after the change");

    std::printf("%s (%d failure%s)\n", g_failures == 0 ? "PASS" : "FAIL", g_failures, g_failures == 1 ? "" : "s");
    return g_failures == 0 ? 0 : 1;
}
