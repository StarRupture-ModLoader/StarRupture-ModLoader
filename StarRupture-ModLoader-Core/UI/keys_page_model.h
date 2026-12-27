#pragma once

// What the loader's Keys page lists, with no ImGui, no Windows and no registry
// types, so joining, clash grouping, sorting and searching can be unit tested.
// The page feeds it plain data: the registered keys, the plugins' Keybind
// settings and the keys plugins declared in words.
//
// Combinations are compared through NormalizeCombo, which mirrors how the
// registry reads a combination string (hooks/input/keybind_registry.cpp,
// ParseComboString): case-insensitive, tokens split on '+' and trimmed of
// spaces, "ctrl" / "control" / "shift" / "alt" set modifiers, the last other
// token is the key. Differences:
//   - The registry ignores a token that is not in its key table; the model has
//     no key table and keeps it as the key. Registered combinations come from
//     the registry already spelled out, so this only shows for declared text,
//     which is checked with UsesKnownWords before it is kept.
//   - The model also knows the wheel and mouse-click words the registry does
//     not (declared text can mention them): "wheel" and "mousewheel" are
//     "wheel"; "click" and "leftclick" are "leftmousebutton"; "rightclick" and
//     "middleclick" are "rightmousebutton" and "middlemousebutton". The
//     registry's own button names ("RightMouseButton" and so on) are kept.
//   - Modifiers always come out in the order Ctrl, Shift, Alt.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace UI::KeysPageModel
{
    // What the Mod column says for the loader's own keys and for a callback in
    // no loaded plugin.
    inline constexpr const char* kLoaderModName  = "ModLoader";
    inline constexpr const char* kUnknownModName = "Unknown";

    enum class Source { Registered, Declared };
    enum class SortBy { Key, Mod };

    // --- Input ---

    // One registered key. `owner` is the plugin's name, "" for the loader
    // itself and "unknown" when no plugin matched. `id` tells registrations
    // apart (the callback's address); 0 means unknown, and then each one
    // counts as its own. `description` is shown when no Keybind setting
    // supplies one. `noClash` keeps the entry out of clash grouping, for a
    // line that stands for a handler and not for one key.
    struct Registration
    {
        std::string combo;
        std::string owner;
        std::string description;
        bool        onRelease = false;
        bool        blocking  = false;
        bool        noClash   = false;
        uint64_t    id        = 0;
    };

    // A plugin's Keybind setting: its current value and its description.
    struct SettingRow
    {
        std::string mod;
        std::string section;
        std::string key;
        std::string value;
        std::string description;
    };

    // A key a plugin says it uses, in words ("Alt+Wheel").
    struct Declared
    {
        std::string mod;
        std::string combo;
        std::string description;
    };

    // --- Output ---

    struct KeyRow
    {
        std::string combo;        // as shown
        std::string normalized;   // NormalizeCombo(combo)
        std::string mod;
        std::string description;  // empty when nothing declares one
        bool        fromSetting  = false;
        bool        loaderOwned  = false;
        bool        blocksGame   = false;
        std::string settingSection;
        std::string settingKey;
        Source      source       = Source::Registered;
        bool        onRelease    = false;
        bool        noClash      = false;
        uint64_t    regId        = 0;
    };

    namespace Detail
    {
        constexpr unsigned kCtrl  = 1;
        constexpr unsigned kShift = 2;
        constexpr unsigned kAlt   = 4;

        inline char Lower(char c)
        {
            return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
        }

        inline bool EqualNoCase(std::string_view a, std::string_view b)
        {
            if (a.size() != b.size())
                return false;
            for (size_t i = 0; i < a.size(); ++i)
                if (Lower(a[i]) != Lower(b[i]))
                    return false;
            return true;
        }

        inline int CompareNoCase(std::string_view a, std::string_view b)
        {
            const size_t n = a.size() < b.size() ? a.size() : b.size();
            for (size_t i = 0; i < n; ++i)
            {
                const char ca = Lower(a[i]);
                const char cb = Lower(b[i]);
                if (ca != cb)
                    return ca < cb ? -1 : 1;
            }
            if (a.size() == b.size())
                return 0;
            return a.size() < b.size() ? -1 : 1;
        }

        inline bool ContainsNoCase(std::string_view hay, std::string_view needle)
        {
            if (needle.empty())
                return true;
            if (needle.size() > hay.size())
                return false;
            for (size_t i = 0; i + needle.size() <= hay.size(); ++i)
                if (EqualNoCase(hay.substr(i, needle.size()), needle))
                    return true;
            return false;
        }

        inline std::string_view TrimSpaces(std::string_view s)
        {
            while (!s.empty() && s.front() == ' ') s.remove_prefix(1);
            while (!s.empty() && s.back() == ' ')  s.remove_suffix(1);
            return s;
        }

        // The modifier mask and key of a normalized combination.
        inline void SplitNormalized(std::string_view n, unsigned& mods, std::string_view& base)
        {
            mods = 0;
            base = std::string_view();
            while (!n.empty())
            {
                const size_t plus = n.find('+');
                const std::string_view tok = n.substr(0, plus);
                n = plus == std::string_view::npos ? std::string_view() : n.substr(plus + 1);
                if (tok == "ctrl")       mods |= kCtrl;
                else if (tok == "shift") mods |= kShift;
                else if (tok == "alt")   mods |= kAlt;
                else                     base = tok;
            }
        }

        // Where a key sorts: F-keys by number, then letters, then everything else by name.
        struct SortInfo
        {
            int              group  = 2;
            int              number = 0;
            unsigned         mods   = 0;
            std::string_view base;
            std::string_view mod;
            size_t           index  = 0;
        };

        inline SortInfo MakeSortInfo(const KeyRow& row, size_t index)
        {
            SortInfo info;
            info.index = index;
            info.mod   = row.mod;
            SplitNormalized(row.normalized, info.mods, info.base);

            const std::string_view b = info.base;
            if (b.size() >= 2 && b.size() <= 3 && b[0] == 'f')
            {
                int number = 0;
                bool digits = true;
                for (size_t i = 1; i < b.size(); ++i)
                {
                    if (b[i] < '0' || b[i] > '9') { digits = false; break; }
                    number = number * 10 + (b[i] - '0');
                }
                if (digits)
                {
                    info.group  = 0;
                    info.number = number;
                }
            }
            if (info.group != 0 && b.size() == 1 && b[0] >= 'a' && b[0] <= 'z')
                info.group = 1;
            return info;
        }

        // Key order: group, F-key number, key name, modifier set.
        inline int CompareKeys(const SortInfo& a, const SortInfo& b)
        {
            if (a.group != b.group)   return a.group < b.group ? -1 : 1;
            if (a.number != b.number) return a.number < b.number ? -1 : 1;
            const int byName = a.base.compare(b.base);
            if (byName != 0)          return byName < 0 ? -1 : 1;
            if (a.mods != b.mods)     return a.mods < b.mods ? -1 : 1;
            return 0;
        }

        inline int CompareRows(const SortInfo& a, const SortInfo& b, SortBy by)
        {
            if (by == SortBy::Mod)
            {
                const int byMod = CompareNoCase(a.mod, b.mod);
                if (byMod != 0)
                    return byMod;
                return CompareKeys(a, b);
            }
            const int byKey = CompareKeys(a, b);
            if (byKey != 0)
                return byKey;
            return CompareNoCase(a.mod, b.mod);
        }

        inline std::string DisplayMod(const std::string& owner, bool& loaderOwned)
        {
            loaderOwned = owner.empty();
            if (owner.empty())
                return kLoaderModName;
            if (owner == "unknown")
                return kUnknownModName;
            return owner;
        }

        inline bool SameSlot(const KeyRow& a, const KeyRow& b)
        {
            return !a.noClash && !b.noClash && !a.normalized.empty() &&
                   a.normalized == b.normalized && a.onRelease == b.onRelease;
        }
    }

    // The key a wheel or mouse-click word stands for, "" for any other word.
    // `t` is lower case.
    inline std::string_view PointerWord(std::string_view t)
    {
        if (t == "wheel" || t == "mousewheel") return "wheel";
        if (t == "click" || t == "leftclick")  return "leftmousebutton";
        if (t == "rightclick")                 return "rightmousebutton";
        if (t == "middleclick")                return "middlemousebutton";
        return std::string_view();
    }

    // "ctrl+shift+f5": lower case, modifiers in the order Ctrl, Shift, Alt, the
    // key last. "Shift+Ctrl+F5", "ctrl + shift + F5" and "CTRL+SHIFT+f5" all give
    // the same text. Empty in, or nothing but separators, gives "".
    inline std::string NormalizeCombo(std::string_view combo)
    {
        unsigned    mods = 0;
        std::string base;

        while (!combo.empty())
        {
            const size_t plus = combo.find('+');
            std::string_view tok = Detail::TrimSpaces(combo.substr(0, plus));
            combo = plus == std::string_view::npos ? std::string_view() : combo.substr(plus + 1);
            if (tok.empty())
                continue;

            std::string t(tok);
            for (char& c : t)
                c = Detail::Lower(c);

            if (t == "ctrl" || t == "control")      mods |= Detail::kCtrl;
            else if (t == "shift")                  mods |= Detail::kShift;
            else if (t == "alt")                    mods |= Detail::kAlt;
            else if (const std::string_view pointer = PointerWord(t); !pointer.empty())
                base = pointer;
            else
                base = std::move(t);
        }

        std::string out;
        if (mods & Detail::kCtrl)  out += "ctrl";
        if (mods & Detail::kShift) out += out.empty() ? "shift" : "+shift";
        if (mods & Detail::kAlt)   out += out.empty() ? "alt" : "+alt";
        if (!base.empty())
        {
            if (!out.empty())
                out += '+';
            out += base;
        }
        return out;
    }

    // True when every word of `combo` is a modifier, a wheel or click word, or a
    // key name `isKeyName(const std::string&)` accepts, and at least one word is
    // not a modifier. The model has no key table: the caller passes the
    // registry's own lookup, so "Esc" or "Space" (the registry says "Escape" and
    // "SpaceBar") and a lone "Ctrl" are not taken for keys.
    template <class IsKeyName>
    inline bool UsesKnownWords(std::string_view combo, IsKeyName isKeyName)
    {
        bool hasKey = false;
        while (!combo.empty())
        {
            const size_t plus = combo.find('+');
            const std::string_view tok = Detail::TrimSpaces(combo.substr(0, plus));
            combo = plus == std::string_view::npos ? std::string_view() : combo.substr(plus + 1);
            if (tok.empty())
                continue;

            std::string lower(tok);
            for (char& c : lower)
                c = Detail::Lower(c);
            if (lower == "ctrl" || lower == "control" || lower == "shift" || lower == "alt")
                continue;
            if (PointerWord(lower).empty() && !isKeyName(std::string(tok)))
                return false;
            hasKey = true;
        }
        return hasKey;
    }

    // One row per registered key, then one per declared key that no registered
    // key of the same mod already covers.
    //  - A registration joins the Keybind setting of the same mod whose value
    //    normalizes to the same combination; description and setting name come
    //    from the setting. A setting no other registration has taken is
    //    preferred, so two keys of one mod on one combination get their own.
    //  - The same callback listed again for the same combination (press and
    //    release) is one row.
    //  - A declared key attaches its description to the registered rows of the
    //    same mod and combination that have none, else it is a row of its own
    //    (Source::Declared, no setting). Declared twice by one mod is one row.
    inline std::vector<KeyRow> BuildRows(const std::vector<Registration>& registrations,
                                         const std::vector<SettingRow>&   settings,
                                         const std::vector<Declared>&     declared)
    {
        std::vector<KeyRow> rows;
        rows.reserve(registrations.size() + declared.size());

        std::vector<std::string> settingNorm;
        settingNorm.reserve(settings.size());
        for (const SettingRow& s : settings)
            settingNorm.push_back(NormalizeCombo(s.value));
        std::vector<char> taken(settings.size(), 0);

        for (const Registration& r : registrations)
        {
            std::string norm = NormalizeCombo(r.combo);
            if (norm.empty())
                continue;

            bool merged = false;
            if (r.id != 0)
            {
                for (KeyRow& existing : rows)
                {
                    if (existing.regId == r.id && existing.normalized == norm)
                    {
                        existing.blocksGame = existing.blocksGame || r.blocking;
                        merged = true;
                        break;
                    }
                }
            }
            if (merged)
                continue;

            KeyRow row;
            row.combo      = r.combo;
            row.normalized = std::move(norm);
            row.mod        = Detail::DisplayMod(r.owner, row.loaderOwned);
            row.blocksGame = r.blocking;
            row.onRelease  = r.onRelease;
            row.noClash    = r.noClash;
            row.description = r.description;
            row.regId      = r.id;

            if (!row.loaderOwned)
            {
                size_t pick = settings.size();
                for (size_t i = 0; i < settings.size(); ++i)
                {
                    if (settingNorm[i] != row.normalized || !Detail::EqualNoCase(settings[i].mod, row.mod))
                        continue;
                    if (!taken[i]) { pick = i; break; }
                    if (pick == settings.size())
                        pick = i;
                }
                if (pick != settings.size())
                {
                    taken[pick]         = 1;
                    row.fromSetting     = true;
                    row.description     = settings[pick].description;
                    row.settingSection  = settings[pick].section;
                    row.settingKey      = settings[pick].key;
                }
            }
            rows.push_back(std::move(row));
        }

        for (const Declared& d : declared)
        {
            std::string norm = NormalizeCombo(d.combo);
            if (norm.empty())
                continue;

            bool loaderOwned = false;
            const std::string mod = Detail::DisplayMod(d.mod, loaderOwned);

            bool joined = false;
            for (KeyRow& row : rows)
            {
                if (row.normalized != norm || !Detail::EqualNoCase(row.mod, mod))
                    continue;
                joined = true;
                if (row.description.empty())
                    row.description = d.description;
            }
            if (joined)
                continue;

            KeyRow row;
            row.combo       = std::string(Detail::TrimSpaces(d.combo));
            row.normalized  = std::move(norm);
            row.mod         = mod;
            row.description = d.description;
            row.loaderOwned = loaderOwned;
            row.source      = Source::Declared;
            rows.push_back(std::move(row));
        }
        return rows;
    }

    // For each row, a clash group number from 1 or 0 for none. Two or more
    // distinct keys on one normalized combination (and the same press or
    // release) are a clash, whatever mods they belong to, declared ones
    // included. A plain key and the same key with modifiers are different
    // combinations. Rows with the same non-zero regId are one key. Quadratic,
    // which is fine for the few hundred rows a page holds.
    inline std::vector<int> MarkClashes(const std::vector<KeyRow>& rows)
    {
        const size_t n = rows.size();
        std::vector<int>    group(n, 0);
        std::vector<size_t> leader(n);
        for (size_t i = 0; i < n; ++i)
        {
            leader[i] = i;
            for (size_t j = 0; j < i; ++j)
            {
                if (Detail::SameSlot(rows[j], rows[i]))
                {
                    leader[i] = leader[j];
                    break;
                }
            }
        }

        int nextGroup = 0;
        for (size_t lead = 0; lead < n; ++lead)
        {
            if (leader[lead] != lead || rows[lead].normalized.empty())
                continue;

            size_t distinct = 0;
            for (size_t m = lead; m < n; ++m)
            {
                if (leader[m] != lead)
                    continue;
                bool seen = false;
                if (rows[m].regId != 0)
                {
                    for (size_t k = lead; k < m; ++k)
                        if (leader[k] == lead && rows[k].regId == rows[m].regId) { seen = true; break; }
                }
                if (!seen)
                    ++distinct;
            }
            if (distinct < 2)
                continue;

            ++nextGroup;
            for (size_t m = lead; m < n; ++m)
                if (leader[m] == lead)
                    group[m] = nextGroup;
        }
        return group;
    }

    // Stable. By key: F-keys by number (F1, F2, ... F10), then single letters,
    // then every other key by name, with the plain key before the same key with
    // modifiers (Ctrl, then Shift, then Alt) and the mod name as the last
    // tie-break. By mod: mod name (case-insensitive), then key order.
    // Descending is the exact reverse comparison; equal rows keep their order.
    inline void SortRows(std::vector<KeyRow>& rows, SortBy by, bool ascending)
    {
        std::vector<Detail::SortInfo> infos;
        infos.reserve(rows.size());
        for (size_t i = 0; i < rows.size(); ++i)
            infos.push_back(Detail::MakeSortInfo(rows[i], i));

        std::stable_sort(infos.begin(), infos.end(),
            [by, ascending](const Detail::SortInfo& a, const Detail::SortInfo& b)
            {
                return ascending ? Detail::CompareRows(a, b, by) < 0
                                 : Detail::CompareRows(b, a, by) < 0;
            });

        // The views in `infos` point into `rows`; read the order out before moving them.
        std::vector<KeyRow> sorted;
        sorted.reserve(rows.size());
        for (const Detail::SortInfo& info : infos)
            sorted.push_back(std::move(rows[info.index]));
        rows = std::move(sorted);
    }

    // The positions of the rows whose combo, mod or description contain the
    // query, ignoring case. An empty query (or only spaces) matches every row.
    inline std::vector<size_t> FilterRows(const std::vector<KeyRow>& rows, std::string_view query)
    {
        query = Detail::TrimSpaces(query);
        std::vector<size_t> hits;
        for (size_t i = 0; i < rows.size(); ++i)
        {
            const KeyRow& r = rows[i];
            if (Detail::ContainsNoCase(r.combo, query) ||
                Detail::ContainsNoCase(r.mod, query) ||
                Detail::ContainsNoCase(r.description, query))
                hits.push_back(i);
        }
        return hits;
    }
}
