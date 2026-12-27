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
        bool             developerOnly = false; // drawn only while the plugin's gate is on
    };

    // The Boolean entry a plugin names as the switch for its developer-only
    // rows. Both empty when the plugin named none.
    struct Gate
    {
        std::string section;
        std::string key;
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

    // ---- developer-only rows ----

    // Whether a stored Boolean value reads as on. The same spellings the
    // config page's toggle accepts.
    inline bool GateOn(const char* value)
    {
        if (!value) return false;
        std::string v(value);
        for (char& c : v)
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        return v == "1" || v == "true" || v == "yes";
    }

    // Whether a row is drawn. A developer-only flag only counts while the gate
    // resolves to a Boolean entry of the plugin; with no usable gate every row
    // is drawn, so a broken gate can never hide rows for good.
    inline bool RowVisible(bool developerOnly, bool gateResolved, bool gateOn)
    {
        return !developerOnly || !gateResolved || gateOn;
    }

    // Whether a section is drawn, given how many of its rows are drawn and how
    // many the developer-only flag held back. A section the flag never touched
    // is drawn as always; one it emptied has no header and no Saved state row.
    inline bool SectionVisible(int rowsDrawn, int rowsSuppressed)
    {
        return rowsSuppressed == 0 || rowsDrawn > 0;
    }
}
