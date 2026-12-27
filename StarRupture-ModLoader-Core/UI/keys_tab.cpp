#include "pch.h"
#include "keys_tab.h"

#ifdef MODLOADER_CLIENT_BUILD

#include "imgui/imgui.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>

namespace UI::KeysTab
{
    namespace
    {
        using KeysPageModel::KeyRow;
        using KeysPageModel::SortBy;
        using KeysPageModel::Source;

        // The amber the Plugins tab uses for "needs attention".
        constexpr ImVec4 kClashColor(1.0f, 0.5f, 0.1f, 1.0f);

        struct State
        {
            std::vector<KeyRow> rows;      // sorted
            std::vector<int>    groups;    // per row: clash group, 0 for none
            std::vector<size_t> shown;     // rows that pass the search and the toggle
            int                 clashRows = 0;

            uint64_t stamp     = 0;
            bool     built     = false;
            bool     dirty     = true;     // rows must be rebuilt
            bool     refilter  = true;     // `shown` must be rebuilt
            SortBy   sortBy    = SortBy::Key;
            bool     ascending = true;
            char     query[128] = {};
            bool     clashesOnly = false;
        };

        State        s;
        const Input* s_preview = nullptr;

        // "ModB" or "ModB, ModC": the other mods in this row's clash group.
        std::string ClashWith(size_t index)
        {
            std::string out;
            for (size_t i = 0; i < s.rows.size(); ++i)
            {
                if (i == index || s.groups[i] != s.groups[index])
                    continue;
                const std::string& mod = s.rows[i].mod;
                if (mod == s.rows[index].mod || out.find(mod) != std::string::npos)
                    continue;
                if (!out.empty())
                    out += ", ";
                out += mod;
            }
            return out;
        }

        void Rebuild(const Input& in)
        {
            s.rows = KeysPageModel::BuildRows(in.registrations, in.settings, in.declared);
            KeysPageModel::SortRows(s.rows, s.sortBy, s.ascending);
            s.groups    = KeysPageModel::MarkClashes(s.rows);
            s.clashRows = static_cast<int>(std::count_if(s.groups.begin(), s.groups.end(), [](int g) { return g != 0; }));
            s.dirty     = false;
            s.refilter  = true;
        }

        void Refilter()
        {
            s.shown.clear();
            for (size_t i : KeysPageModel::FilterRows(s.rows, s.query))
                if (!s.clashesOnly || s.groups[i] != 0)
                    s.shown.push_back(i);
            s.refilter = false;
        }
    }

    void SetPreviewInput(const Input* input) { s_preview = input; s.dirty = true; }
    const Input* GetPreviewInput() { return s_preview; }

    void SetPreviewFilter(const char* query, bool clashesOnly)
    {
        strncpy_s(s.query, query ? query : "", _TRUNCATE);
        s.clashesOnly = clashesOnly;
        s.refilter    = true;
    }

    void Render(uint64_t stamp, GatherFn gather, RebindFn rebind)
    {
        if (!s.built || s.stamp != stamp)
            s.dirty = true;
        if (s.dirty)
        {
            if (s_preview)
                Rebuild(*s_preview);
            else
            {
                Input in;
                gather(in);
                Rebuild(in);
            }
            s.built = true;
            s.stamp = stamp;
        }

        ImGui::Spacing();
        ImGui::Text("%d keys, %d in a clash", static_cast<int>(s.rows.size()), s.clashRows);
        ImGui::SameLine();
        ImGui::TextDisabled("(?)");
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("A clash is two or more keys on the same combination, such as F7 and F7.\n"
                              "F7 and Ctrl+F7 are different combinations and do not clash.\n"
                              "Mods can also declare keys the loader cannot see, such as mouse wheel combinations.");

        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::InputTextWithHint("##keys_search", "Search by key, mod or description", s.query, sizeof(s.query)))
            s.refilter = true;
        if (ImGui::Checkbox("Clashes only", &s.clashesOnly))
            s.refilter = true;
        if (s.refilter)
            Refilter();

        const ImGuiTableFlags flags = ImGuiTableFlags_Sortable | ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY |
                                      ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV |
                                      ImGuiTableFlags_SizingStretchProp;
        if (!ImGui::BeginTable("##keys_table", 5, flags))
            return;

        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Key", ImGuiTableColumnFlags_DefaultSort | ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("Mod", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("What it does", ImGuiTableColumnFlags_WidthStretch | ImGuiTableColumnFlags_NoSort, 3.0f);
        ImGui::TableSetupColumn("Clash", ImGuiTableColumnFlags_WidthStretch | ImGuiTableColumnFlags_NoSort, 1.0f);
        ImGui::TableSetupColumn("##action", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoSort | ImGuiTableColumnFlags_NoHeaderLabel);
        ImGui::TableHeadersRow();

        if (ImGuiTableSortSpecs* specs = ImGui::TableGetSortSpecs())
        {
            if (specs->SpecsDirty && specs->SpecsCount > 0)
            {
                const ImGuiTableColumnSortSpecs& spec = specs->Specs[0];
                const SortBy by  = spec.ColumnIndex == 1 ? SortBy::Mod : SortBy::Key;
                const bool   asc = spec.SortDirection != ImGuiSortDirection_Descending;
                if (by != s.sortBy || asc != s.ascending)
                {
                    s.sortBy    = by;
                    s.ascending = asc;
                    s.dirty     = true; // rebuilt (and re-sorted) next frame
                }
                specs->SpecsDirty = false;
            }
        }

        for (size_t index : s.shown)
        {
            const KeyRow& row = s.rows[index];
            ImGui::TableNextRow();
            ImGui::PushID(static_cast<int>(index));

            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(row.combo.c_str());
            if (row.blocksGame)
            {
                ImGui::SameLine();
                ImGui::TextDisabled("Blocks game");
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("The game does not see this key while it is pressed.");
            }

            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(row.mod.c_str());

            ImGui::TableNextColumn();
            if (row.description.empty())
                ImGui::TextDisabled("No description declared");
            else
                ImGui::TextWrapped("%s", row.description.c_str());

            ImGui::TableNextColumn();
            if (s.groups[index] != 0)
            {
                const std::string with = ClashWith(index);
                ImGui::PushStyleColor(ImGuiCol_Text, kClashColor);
                if (with.empty())
                    ImGui::TextWrapped("Clash");
                else
                    ImGui::TextWrapped("Clash with %s", with.c_str());
                ImGui::PopStyleColor();
            }

            ImGui::TableNextColumn();
            const bool canRebind = row.fromSetting && !row.loaderOwned && row.source == Source::Registered;
            if (canRebind)
            {
                if (ImGui::SmallButton("Rebind"))
                    rebind(row);
            }
            else
            {
                ImGui::BeginDisabled();
                ImGui::SmallButton("Rebind");
                ImGui::EndDisabled();
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                {
                    if (row.loaderOwned)
                        ImGui::SetTooltip("The loader's own keys are set in modloader.ini.");
                    else if (row.source == Source::Declared)
                        ImGui::SetTooltip("The mod only describes this key. It is not a setting the loader can change.");
                    else
                        ImGui::SetTooltip("This key is registered in the mod's code, not in a setting, so it cannot be changed here.");
                }
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
}

#endif // MODLOADER_CLIENT_BUILD
