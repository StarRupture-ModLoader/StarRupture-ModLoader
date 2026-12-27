// KeysPageModelTests: how the Keys page normalizes, joins, groups, sorts and
// filters its rows, with no game and no ImGui. See Tests/README.md.

#include "keys_page_model.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace UI::KeysPageModel;

namespace
{
    int g_failures = 0;

    void Check(bool ok, const char* what)
    {
        std::printf("  %s  %s\n", ok ? "ok  " : "FAIL", what);
        if (!ok)
            ++g_failures;
    }

    Registration Reg(const char* combo, const char* owner, uint64_t id)
    {
        Registration r;
        r.combo = combo;
        r.owner = owner;
        r.id    = id;
        return r;
    }

    SettingRow Setting(const char* mod, const char* section, const char* key, const char* value, const char* description)
    {
        return { mod, section, key, value, description };
    }

    KeyRow Row(const char* combo, const char* mod, uint64_t id = 0)
    {
        KeyRow r;
        r.combo      = combo;
        r.normalized = NormalizeCombo(combo);
        r.mod        = mod;
        r.regId      = id;
        return r;
    }

    bool Order(const std::vector<KeyRow>& rows, std::initializer_list<const char*> combos)
    {
        if (rows.size() != combos.size())
            return false;
        size_t i = 0;
        for (const char* c : combos)
            if (rows[i++].combo != c)
                return false;
        return true;
    }
}

int main()
{
    std::printf("normalize\n");
    Check(NormalizeCombo("F7") == "f7", "a plain key is lower case");
    Check(NormalizeCombo("ctrl+shift+f5") == NormalizeCombo("Shift+Ctrl+F5"), "ctrl+shift+f5 and Shift+Ctrl+F5 are the same");
    Check(NormalizeCombo("Alt+Shift+Ctrl+F5") == "ctrl+shift+alt+f5", "modifiers come out Ctrl, Shift, Alt");
    Check(NormalizeCombo("  Ctrl +  F5 ") == "ctrl+f5", "spaces around tokens are dropped");
    Check(NormalizeCombo("Control+F5") == "ctrl+f5", "control is ctrl");
    Check(NormalizeCombo("Ctrl++F5") == "ctrl+f5", "an empty token is skipped");
    Check(NormalizeCombo("Ctrl+Shift") == "ctrl+shift", "modifiers alone stay");
    Check(NormalizeCombo("") == "" && NormalizeCombo(" + ") == "", "nothing gives nothing");
    Check(NormalizeCombo("F7") != NormalizeCombo("Ctrl+F7"), "a plain key is not the same key with a modifier");
    Check(NormalizeCombo("alt+wheel") == NormalizeCombo("Alt+Wheel"), "wheel is case-insensitive");
    Check(NormalizeCombo("Alt+MouseWheel") == "alt+wheel", "mousewheel is wheel");
    Check(NormalizeCombo("Ctrl+Alt+Wheel") != NormalizeCombo("Ctrl+Wheel"), "Ctrl+Alt+Wheel is not Ctrl+Wheel");
    Check(NormalizeCombo("Ctrl+Click") == NormalizeCombo("Ctrl+LeftMouseButton"), "click is the left mouse button");
    Check(NormalizeCombo("LeftClick") == NormalizeCombo("Click"), "leftclick is click");
    Check(NormalizeCombo("Ctrl+RightClick") == NormalizeCombo("ctrl+RightMouseButton"), "rightclick is the right mouse button");
    Check(NormalizeCombo("MiddleClick") == NormalizeCombo("MiddleMouseButton"), "middleclick is the middle mouse button");

    std::printf("build rows\n");
    {
        const std::vector<Registration> regs = {
            Reg("F7", "PluginA", 1), Reg("Ctrl+F9", "PluginB", 2), Reg("F2", "", 3), Reg("F5", "unknown", 4), Reg("F6", "PluginB", 5) };
        const std::vector<SettingRow> settings = {
            Setting("PluginA", "Keybinds", "ToggleEditor", "f7", "Opens the editor"),
            Setting("PluginB", "Keybinds", "Other", "F9", "Not the same key") };
        const std::vector<KeyRow> rows = BuildRows(regs, settings, {});
        Check(rows.size() == 5, "one row per registration");
        Check(rows[0].fromSetting && rows[0].description == "Opens the editor", "joins a setting of the same mod and combination (case-insensitive value)");
        Check(rows[0].settingSection == "Keybinds" && rows[0].settingKey == "ToggleEditor", "the row names its setting");
        Check(rows[0].source == Source::Registered && rows[0].mod == "PluginA" && rows[0].normalized == "f7", "mod and normalized text");
        Check(!rows[1].fromSetting && rows[1].description.empty(), "Ctrl+F9 does not join a setting on plain F9");
        Check(rows[2].loaderOwned && rows[2].mod == kLoaderModName && !rows[2].fromSetting, "an empty owner is the loader");
        Check(!rows[3].loaderOwned && rows[3].mod == kUnknownModName, "unknown owner is shown as Unknown");
        Check(!rows[4].fromSetting && rows[4].description.empty(), "a registration with no setting has no description");
    }
    {
        Registration other = Reg("F7", "PluginB", 9);
        const std::vector<SettingRow> settings = { Setting("PluginA", "S", "K", "F7", "A's key") };
        const std::vector<KeyRow> rows = BuildRows({ other }, settings, {});
        Check(rows.size() == 1 && !rows[0].fromSetting, "a setting of another mod is not joined");
    }
    {
        Registration press = Reg("F7", "PluginA", 7);
        Registration release = Reg("F7", "PluginA", 7);
        release.onRelease = true;
        release.blocking  = true;
        const std::vector<KeyRow> rows = BuildRows({ press, release }, {}, {});
        Check(rows.size() == 1 && rows[0].blocksGame, "the same callback on the same key is one row");
    }
    {
        const std::vector<SettingRow> settings = {
            Setting("PluginA", "S", "First", "F7", "first"), Setting("PluginA", "S", "Second", "F7", "second") };
        const std::vector<KeyRow> rows = BuildRows({ Reg("F7", "PluginA", 1), Reg("F7", "PluginA", 2) }, settings, {});
        Check(rows.size() == 2 && rows[0].description == "first" && rows[1].description == "second", "two keys of one mod on one combination take a setting each");
    }

    std::printf("declared rows\n");
    {
        const std::vector<Registration> regs = { Reg("Alt+LeftMouseButton", "PluginA", 1) };
        const std::vector<Declared> decl = { { "PluginA", "alt+click", "Marks the spot" } };
        const std::vector<KeyRow> rows = BuildRows(regs, {}, decl);
        Check(rows.size() == 1 && rows[0].description == "Marks the spot" && rows[0].source == Source::Registered, "declared and registered of one mod merge into one row");
    }
    {
        const std::vector<SettingRow> settings = { Setting("PluginA", "S", "K", "F7", "from the setting") };
        const std::vector<Declared> decl = { { "PluginA", "F7", "declared text" } };
        const std::vector<KeyRow> rows = BuildRows({ Reg("F7", "PluginA", 1) }, settings, decl);
        Check(rows.size() == 1 && rows[0].description == "from the setting", "a setting's description is kept");
    }
    {
        const std::vector<Declared> decl = { { "PluginA", "Alt+Wheel", "Zoom" }, { "PluginA", "alt + wheel", "again" } };
        const std::vector<KeyRow> rows = BuildRows({}, {}, decl);
        Check(rows.size() == 1 && rows[0].source == Source::Declared && !rows[0].fromSetting && rows[0].description == "Zoom", "a declared key with no registration is its own declared row, once");
        Check(rows[0].combo == "Alt+Wheel" && rows[0].mod == "PluginA" && !rows[0].loaderOwned, "its text and mod are as declared");
    }
    {
        const std::vector<Declared> decl = { { "PluginB", "Alt+Wheel", "x" } };
        const std::vector<KeyRow> rows = BuildRows({ Reg("F7", "PluginA", 1) }, {}, decl);
        Check(rows.size() == 2 && rows[1].source == Source::Declared, "a declared key of another mod does not merge");
    }

    std::printf("known words\n");
    {
        const auto isKey = [](const std::string& n) { return n == "F7" || n == "R" || n == "Escape" || n == "SpaceBar"; };
        Check(UsesKnownWords("F7", isKey) && UsesKnownWords("ctrl + F7", isKey) && UsesKnownWords("Shift+Alt+R", isKey), "key names and modifiers are known");
        Check(UsesKnownWords("Alt+Wheel", isKey) && UsesKnownWords("Ctrl+MouseWheel", isKey) && UsesKnownWords("Ctrl+Click", isKey) && UsesKnownWords("RightClick", isKey), "wheel and click words are known");
        Check(!UsesKnownWords("Esc", isKey) && !UsesKnownWords("Space", isKey) && !UsesKnownWords("1", isKey), "names the registry does not know are not");
        Check(!UsesKnownWords("Ctrl+Alt+Whel", isKey) && !UsesKnownWords("Foo+F7", isKey), "one unknown word spoils the combination");
        Check(!UsesKnownWords("", isKey) && !UsesKnownWords(" + ", isKey) && !UsesKnownWords("Ctrl", isKey) && !UsesKnownWords("Shift+Alt", isKey), "no key at all is not a combination");
    }

    std::printf("clashes\n");
    {
        const std::vector<KeyRow> rows = { Row("F7", "PluginA", 1), Row("F7", "PluginB", 2) };
        const std::vector<int> g = MarkClashes(rows);
        Check(g[0] != 0 && g[0] == g[1], "two mods on F7 clash");
    }
    {
        const std::vector<KeyRow> rows = { Row("F7", "PluginA", 1), Row("Ctrl+F7", "PluginB", 2) };
        const std::vector<int> g = MarkClashes(rows);
        Check(g[0] == 0 && g[1] == 0, "plain F7 and Ctrl+F7 do not clash");
    }
    {
        const std::vector<KeyRow> rows = { Row("F8", "PluginA", 5), Row("F8", "PluginA", 5) };
        const std::vector<int> g = MarkClashes(rows);
        Check(g[0] == 0 && g[1] == 0, "the same registration listed twice does not clash");
    }
    {
        const std::vector<KeyRow> rows = { Row("F9", "PluginA", 1), Row("F8", "PluginB", 2), Row("shift+f9", "PluginC", 3), Row("f9", "PluginD", 4), Row("F10", "PluginE", 5) };
        const std::vector<int> g = MarkClashes(rows);
        Check(g[0] != 0 && g[0] == g[3] && g[1] == 0 && g[2] == 0 && g[4] == 0, "one clash among five rows, the rest clear");
    }
    {
        const std::vector<KeyRow> rows = { Row("F7", "PluginA", 1), Row("F7", "PluginA", 2) };
        const std::vector<int> g = MarkClashes(rows);
        Check(g[0] != 0 && g[0] == g[1], "two keys of the same mod on one combination clash");
    }
    {
        const std::vector<KeyRow> rows = { Row("F7", "PluginA", 1), Row("F7", "PluginB", 2), Row("F9", "PluginA", 3), Row("F9", "PluginB", 4) };
        const std::vector<int> g = MarkClashes(rows);
        Check(g[0] != 0 && g[2] != 0 && g[0] != g[2] && g[0] == g[1] && g[2] == g[3], "two clashes get two group numbers");
    }
    {
        KeyRow press = Row("F7", "PluginA", 1);
        KeyRow release = Row("F7", "PluginA", 2);
        release.onRelease = true;
        const std::vector<int> g = MarkClashes({ press, release });
        Check(g[0] == 0 && g[1] == 0, "a press and a release on one key do not clash");
    }
    {
        const std::vector<Declared> decl = { { "PluginA", "Alt+Wheel", "a" }, { "PluginB", "alt+wheel", "b" } };
        const std::vector<int> g = MarkClashes(BuildRows({}, {}, decl));
        Check(g[0] != 0 && g[0] == g[1], "declared against declared of different mods clash");
    }
    {
        const std::vector<Declared> decl = { { "PluginA", "Ctrl+Wheel", "a" }, { "PluginB", "Ctrl+Alt+Wheel", "b" }, { "PluginC", "Alt+Wheel", "c" }, { "PluginD", "Wheel", "d" } };
        const std::vector<int> g = MarkClashes(BuildRows({}, {}, decl));
        Check(g[0] == 0 && g[1] == 0 && g[2] == 0 && g[3] == 0, "wheel combinations with different modifier sets do not clash");
    }
    {
        const std::vector<Declared> decl = { { "PluginB", "Wheel", "b" } };
        const std::vector<int> g = MarkClashes(BuildRows({ Reg("F7", "PluginA", 1) }, {}, decl));
        Check(g[0] == 0 && g[1] == 0, "a wheel row and a plain key do not clash");
    }
    {
        Registration release = Reg("F7", "PluginA", 1);
        release.onRelease = true;
        const std::vector<Declared> decl = { { "PluginB", "F7", "b" } };
        const std::vector<int> g = MarkClashes(BuildRows({ release }, {}, decl));
        Check(g.size() == 2 && g[0] == 0 && g[1] == 0, "a registered release and another mod's declared key on one combination do not clash");
    }
    {
        const std::vector<Declared> decl = { { "PluginA", "Alt+Wheel", "b" } };
        const std::vector<int> g = MarkClashes(BuildRows({ Reg("Alt+Wheel", "PluginA", 1) }, {}, decl));
        Check(g.size() == 1 && g[0] == 0, "a registered row and a declared row of the same mod are one row, no clash");
    }
    {
        const std::vector<Declared> decl = { { "PluginB", "Alt+Wheel", "b" } };
        std::vector<Registration> regs = { Reg("Alt+LeftMouseButton", "PluginA", 1) };
        std::vector<KeyRow> rows = BuildRows(regs, {}, decl);
        rows.push_back(Row("Alt+Wheel", "PluginA", 2));
        const std::vector<int> g = MarkClashes(rows);
        Check(g.size() == 3 && g[1] != 0 && g[1] == g[2], "a declared row clashes with a registered row of another mod");
    }

    {
        Registration wa = Reg("Wheel handler", "PluginA", 0);
        Registration wb = Reg("Wheel handler", "PluginB", 0);
        wa.noClash = wb.noClash = true;
        wa.description = "Reacts to the mouse wheel";
        const std::vector<KeyRow> rows = BuildRows({ wa, wb }, {}, {});
        const std::vector<int> g = MarkClashes(rows);
        Check(rows.size() == 2 && g[0] == 0 && g[1] == 0, "handler lines of two mods are not a clash");
        Check(rows[0].description == "Reacts to the mouse wheel" && rows[1].description.empty(), "a registration's own description is kept");
    }

    std::printf("sort\n");
    {
        std::vector<KeyRow> rows = { Row("F10", "B"), Row("Delete", "A"), Row("F2", "C"), Row("Ctrl+F2", "A"), Row("X", "B"), Row("A", "C") };
        SortRows(rows, SortBy::Key, true);
        Check(Order(rows, { "F2", "Ctrl+F2", "F10", "A", "X", "Delete" }), "by key: F-keys by number, then letters, then others, plain before modified");
        SortRows(rows, SortBy::Key, false);
        Check(Order(rows, { "Delete", "X", "A", "F10", "Ctrl+F2", "F2" }), "by key descending is the reverse");
    }
    {
        std::vector<KeyRow> rows = { Row("F3", "beta"), Row("F2", "Alpha"), Row("F1", "beta"), Row("F9", "Alpha") };
        SortRows(rows, SortBy::Mod, true);
        Check(Order(rows, { "F2", "F9", "F1", "F3" }), "by mod: name ignoring case, then key");
        SortRows(rows, SortBy::Mod, false);
        Check(Order(rows, { "F3", "F1", "F9", "F2" }), "by mod descending is the reverse");
    }
    {
        std::vector<KeyRow> rows = { Row("F5", "A", 1), Row("F5", "A", 2), Row("F5", "A", 3) };
        SortRows(rows, SortBy::Key, true);
        Check(rows[0].regId == 1 && rows[1].regId == 2 && rows[2].regId == 3, "equal rows keep their order");
        SortRows(rows, SortBy::Key, false);
        Check(rows[0].regId == 1 && rows[1].regId == 2 && rows[2].regId == 3, "equal rows keep their order when descending too");
    }

    std::printf("filter\n");
    {
        std::vector<KeyRow> rows = { Row("F7", "PluginA"), Row("Ctrl+F9", "PluginB"), Row("N", "PluginC") };
        rows[1].description = "Shows the Overlay";
        Check(FilterRows(rows, "").size() == 3, "an empty query matches every row");
        Check(FilterRows(rows, "   ").size() == 3, "a query of spaces matches every row");
        const std::vector<size_t> byKey = FilterRows(rows, "f7");
        Check(byKey.size() == 1 && byKey[0] == 0, "matches the key, ignoring case");
        const std::vector<size_t> byMod = FilterRows(rows, "PLUGINB");
        Check(byMod.size() == 1 && byMod[0] == 1, "matches the mod, ignoring case");
        const std::vector<size_t> byText = FilterRows(rows, "overlay");
        Check(byText.size() == 1 && byText[0] == 1, "matches the description, ignoring case");
        Check(FilterRows(rows, "zzz").empty(), "no match gives nothing");
        Check(FilterRows(rows, "ctrl+f").size() == 1, "matches across the key text");
    }
    {
        std::vector<KeyRow> rows = { Row("F7", "PluginA") };
        Check(FilterRows(rows, "desc").empty() && FilterRows(rows, "").size() == 1, "a row with no description is matched by key and mod only");
    }

    std::printf("%s (%d failure%s)\n", g_failures == 0 ? "PASS" : "FAIL", g_failures, g_failures == 1 ? "" : "s");
    return g_failures == 0 ? 0 : 1;
}
