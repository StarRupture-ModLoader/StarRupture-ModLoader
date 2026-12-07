// ConfigPresetsTests: the clamp, the selected-preset match and the preset
// cleanup behind the F2 page's Integer preset row, with no game and no ImGui.
// See Tests/README.md.

#include "config_presets.h"

#include <cstdio>
#include <vector>

using namespace ConfigPresets;

namespace
{
    int g_failures = 0;

    void Check(bool ok, const char* what)
    {
        std::printf("  %s  %s\n", ok ? "ok  " : "FAIL", what);
        if (!ok)
            ++g_failures;
    }

    bool Same(const std::vector<int>& a, const std::vector<int>& b) { return a == b; }
}

int main()
{
    std::printf("clamp\n");
    Check(Clamp(60, 20, 240) == 60, "a value inside the range is unchanged");
    Check(Clamp(5, 20, 240) == 20, "a value under the range goes to the minimum");
    Check(Clamp(9999, 20, 240) == 240, "a value over the range goes to the maximum");
    Check(Clamp(-7, 20, 240) == 20, "a negative value goes to the minimum");
    Check(Clamp(20, 20, 240) == 20 && Clamp(240, 20, 240) == 240, "both ends are allowed");
    Check(Clamp(9999, 0, 0) == 9999 && Clamp(-5, 10, 10) == -5, "no range (max <= min) leaves the value alone");

    std::printf("selected preset\n");
    const std::vector<int> fps = { 30, 45, 60, 90, 120, 144 };
    Check(SelectedIndex(fps, 60) == 2, "the preset equal to the value is selected");
    Check(SelectedIndex(fps, 30) == 0 && SelectedIndex(fps, 144) == 5, "first and last presets match");
    Check(SelectedIndex(fps, 75) == -1, "a stored value that is no preset selects nothing");
    Check(SelectedIndex({}, 60) == -1, "no presets selects nothing");

    std::printf("preset cleanup\n");
    const int raw[] = { 30, 45, 60, 60, 500, 5, 90, 120, 144 };
    Check(Same(Sanitize(raw, 9, 20, 240), { 30, 45, 60, 90, 120, 144 }), "out-of-range values and repeats are dropped, order kept");
    Check(Same(Sanitize(raw, 9, 0, 0), { 30, 45, 60, 500, 5, 90, 120, 144 }), "with no range only repeats are dropped");
    const int many[] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10 };
    Check(static_cast<int>(Sanitize(many, 10, 0, 0).size()) == kMaxPresets, "no more than the maximum stay");
    Check(Sanitize(nullptr, 3, 0, 0).empty() && Sanitize(raw, 0, 0, 0).empty(), "no list, or a count of 0, gives none");

    std::printf("developer-only rows\n");
    Check(GateOn("1") && GateOn("true") && GateOn("True") && GateOn("YES"), "a gate value of 1, true or yes is on");
    Check(!GateOn("0") && !GateOn("false") && !GateOn("") && !GateOn(nullptr), "any other gate value is off");
    Check(RowVisible(false, true, false) && RowVisible(false, false, false), "a row without the flag is always drawn");
    Check(!RowVisible(true, true, false), "a flagged row is held back while the gate is off");
    Check(RowVisible(true, true, true), "a flagged row is drawn while the gate is on");
    Check(RowVisible(true, false, false) && RowVisible(true, false, true), "with no usable gate the flag is ignored and every row is drawn");
    Check(!SectionVisible(0, 3), "a section the flag emptied is not drawn");
    Check(SectionVisible(1, 3), "a section with a drawn row is drawn");
    Check(SectionVisible(0, 0), "a section the flag never touched is drawn, even without rows");
    Check(SectionVisible(4, 0), "a section with no flagged rows is drawn");

    std::printf("%s (%d failure%s)\n", g_failures == 0 ? "PASS" : "FAIL", g_failures, g_failures == 1 ? "" : "s");
    return g_failures == 0 ? 0 : 1;
}
