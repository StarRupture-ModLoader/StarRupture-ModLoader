#pragma once

// The pure side of the Integer preset row on the F2 config page: what a plugin
// declared for one entry (GetPluginConfigDisplay), cleaned up once at load, and
// the two small decisions the row makes each frame. No ImGui, no game, no
// Windows; Tests/ConfigPresetsTests covers it.

#include <string>
#include <vector>

namespace ConfigPresets
{
    // The most preset buttons one entry shows. Same value as
    // PLUGIN_CONFIG_PRESETS_MAX in plugin_interface.h.
    constexpr int kMaxPresets = 8;

    // What a plugin declared for one config entry, copied at load (the
    // plugin's own list dies with its DLL).
    struct Display
    {
        std::string      section;
        std::string      key;
        std::string      label;     // shown in place of the key; empty keeps the key
        std::vector<int> presets;   // already cleaned by Sanitize
    };

    // v pulled into lo..hi. A range with hi <= lo is "no range" (the entry's
    // own rule), and leaves v alone.
    inline int Clamp(int v, int lo, int hi)
    {
        if (hi <= lo) return v;
        return v < lo ? lo : (v > hi ? hi : v);
    }

    // Index of the preset equal to value, or -1 when none is (a stored value
    // that is no preset shows in the box with nothing selected).
    inline int SelectedIndex(const std::vector<int>& presets, int value)
    {
        for (size_t i = 0; i < presets.size(); ++i)
            if (presets[i] == value) return static_cast<int>(i);
        return -1;
    }

    // The presets a plugin gave, kept in order: those outside lo..hi (when the
    // entry has a range) and repeats are dropped, and at most kMaxPresets stay.
    inline std::vector<int> Sanitize(const int* raw, int count, int lo, int hi)
    {
        std::vector<int> out;
        if (!raw) return out;
        for (int i = 0; i < count && static_cast<int>(out.size()) < kMaxPresets; ++i)
        {
            const int v = raw[i];
            if (hi > lo && (v < lo || v > hi)) continue;
            if (SelectedIndex(out, v) >= 0) continue;
            out.push_back(v);
        }
        return out;
    }
}
