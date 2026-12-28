#pragma once

#ifdef MODLOADER_CLIENT_BUILD

// ---------------------------------------------------------------------------
// Keys tab of the mod loader window: every key the loader knows about, one row
// per key or combination, with the mod it belongs to, what it does and whether
// another key uses the same combination.
//
// This file only draws the table. What goes into it is gathered by the window
// (modloader_window.cpp), and what a Rebind click does is the window's too, so
// the existing key picker is reused as it is. The data is passed in as plain
// vectors (Input), which also lets the UI preview show made-up keys.
// ---------------------------------------------------------------------------

#include "keys_page_model.h"

#include <cstdint>
#include <string>
#include <vector>

namespace UI::KeysTab
{
    struct Input
    {
        std::vector<KeysPageModel::Registration> registrations;
        std::vector<KeysPageModel::SettingRow>   settings;
        std::vector<KeysPageModel::Declared>     declared;
        KeysPageModel::ModeTable                 modes;        // a copy of the loader's key modes
        std::vector<std::string>                 wheelOwners;  // the mod that owns each wheel handler
        std::vector<KeysPageModel::SharedKey>    shared;       // keys two mods share on purpose
        bool                                     holdsBack = true;   // the "Hold keys back" setting
    };

    // Fills `out` with what is registered now. Called only when `stamp` (below)
    // has changed since the last call.
    using GatherFn = void (*)(Input& out);

    // Called when the player clicks Rebind on a row that has a Keybind setting.
    using RebindFn = void (*)(const KeysPageModel::KeyRow& row);

    // Draws the tab at the cursor. `stamp` changes whenever the data may have
    // changed (a config value, the number of registrations); the rows are
    // rebuilt then, when the tab is first shown, and when the search or the
    // sort changes, never every frame.
    void Render(uint64_t stamp, GatherFn gather, RebindFn rebind);

    // For the UI preview: show this data instead of calling the gather
    // function, and start with this search text and "Clashes only" state.
    void SetPreviewInput(const Input* input);
    const Input* GetPreviewInput();
    void SetPreviewFilter(const char* query, bool clashesOnly);
}

#endif // MODLOADER_CLIENT_BUILD
