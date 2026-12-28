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
            KeysPageModel::Analysis analysis;   // clash count and the lines of the Clash column
            std::string         wheelFooter;    // "" when nothing to say
            std::vector<std::string> takeoverFooters;   // one line per mod with a full takeover mode
            bool                holdsBack = true;
            std::vector<size_t> shown;     // rows that pass the search and the toggle
            int                 clashRows = 0;

            uint64_t stamp     = 0;
            bool     built     = false;
            bool     dirty     = true;     // rows must be rebuilt
            bool     refilter  = true;     // `shown` must be rebuilt
            SortBy   sortBy    = SortBy::Key;
            bool     ascending = true;
            char     query[128] = {};
            bool     withNotes = false;
        };

        State        s;
        const Input* s_preview = nullptr;

        void Rebuild(const Input& in)
        {
            s.rows = KeysPageModel::BuildRows(in.registrations, in.settings, in.declared, in.modes);
            KeysPageModel::SortRows(s.rows, s.sortBy, s.ascending);
            s.holdsBack = in.holdsBack;
            s.analysis  = KeysPageModel::Analyze(s.rows, in.holdsBack, in.shared);
            s.takeoverFooters = KeysPageModel::FullTakeoverFooters(in.modes, in.holdsBack);
            s.wheelFooter = KeysPageModel::WheelFooter(KeysPageModel::WheelSilentMods(in.wheelOwners, in.declared));
            s.dirty     = false;
            s.refilter  = true;
        }

        void Refilter()
        {
            s.shown.clear();
            for (size_t i : KeysPageModel::FilterRows(s.rows, s.query))
                if (!s.withNotes || !s.analysis.notes[i].empty())
                    s.shown.push_back(i);
            s.refilter = false;
        }
    }

    void SetPreviewInput(const Input* input) { s_preview = input; s.dirty = true; }
    const Input* GetPreviewInput() { return s_preview; }

    void SetPreviewFilter(const char* query, bool clashesOnly)
    {
        strncpy_s(s.query, query ? query : "", _TRUNCATE);
        s.withNotes   = clashesOnly;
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
        ImGui::Text("%d keys, %d in a clash", static_cast<int>(s.rows.size()), s.analysis.clashRows);
        ImGui::SameLine();
        ImGui::TextDisabled("(?)");
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("A clash is two or more keys on the same combination that can be on at the same time, such as F7 and F7.\n"
                              "F7 and Ctrl+F7 are different combinations and do not clash.\n"
                              "%s\n"
                              "Mods can also declare keys the loader cannot see, such as mouse wheel combinations.",
                              s.holdsBack ? "A key that is held back while another mod's mode is on, or shared on purpose, is not a clash."
                                          : "A key that only works in one mode, such as the camera editor, is not a clash with a key that always works; it gets a note.");

        if (!s.holdsBack)
            ImGui::TextDisabled("Hold keys back is off (Settings tab): every mod gets its keys at all times.");

        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::InputTextWithHint("##keys_search", "Search by key, mod, description or when", s.query, sizeof(s.query)))
            s.refilter = true;
        if (ImGui::Checkbox("With notes", &s.withNotes))
            s.refilter = true;
        if (s.refilter)
            Refilter();

        const ImGuiTableFlags flags = ImGuiTableFlags_Sortable | ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY |
                                      ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_PadOuterX |
                                      ImGuiTableFlags_SizingStretchProp;
        // Leave one line under the table for the wheel footer, when there is one.
        const int footerLines = static_cast<int>(s.takeoverFooters.size()) + (s.wheelFooter.empty() ? 0 : 1);
        const float footerHeight = footerLines * ImGui::GetTextLineHeightWithSpacing();
        if (!ImGui::BeginTable("##keys_table", 6, flags, ImVec2(0.0f, -footerHeight)))
            return;

        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Key", ImGuiTableColumnFlags_DefaultSort | ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("Mod", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("What it does", ImGuiTableColumnFlags_WidthStretch | ImGuiTableColumnFlags_NoSort, 2.0f);
        ImGui::TableSetupColumn("When", ImGuiTableColumnFlags_WidthStretch | ImGuiTableColumnFlags_NoSort, 2.0f);
        ImGui::TableSetupColumn("Clash", ImGuiTableColumnFlags_WidthStretch | ImGuiTableColumnFlags_NoSort, 3.0f);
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
            const bool canRebind = row.fromSetting && !row.loaderOwned && row.source == Source::Registered;

            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(row.combo.c_str());
            if (!canRebind && ImGui::IsItemHovered())
            {
                if (row.loaderOwned)
                    ImGui::SetTooltip("Set in the loader's own settings.");
                else if (row.source == Source::Declared)
                    ImGui::SetTooltip("Declared by the mod; change it in the mod's own settings.");
                else if (row.noClash)
                    ImGui::SetTooltip("Reacts to the mouse wheel. Which combinations it uses is not listed unless the mod declares them.");
                else
                    ImGui::SetTooltip("The mod sets this key in code; there is no setting to change.");
            }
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
            ImGui::AlignTextToFramePadding();
            if (row.modes.empty())
                ImGui::TextDisabled("Always");
            else
            {
                const std::string heldNow = KeysPageModel::HeldBackNowText(row, s.rows, s.holdsBack);
                for (size_t m = 0; m < row.modes.size(); ++m)
                {
                    if (m > 0)
                    {
                        ImGui::SameLine();
                        ImGui::TextDisabled("/");
                        ImGui::SameLine();
                    }
                    if (row.modes[m].on)
                        ImGui::Bullet();
                    ImGui::TextUnformatted(row.modes[m].label.c_str());
                    if (ImGui::IsItemHovered())
                    {
                        std::string tip = row.modes[m].path != row.modes[m].label ? row.modes[m].path : std::string();
                        if (!heldNow.empty())
                            tip += (tip.empty() ? "" : "\n") + heldNow;
                        if (!tip.empty())
                            ImGui::SetTooltip("%s", tip.c_str());
                    }
                }
            }

            ImGui::TableNextColumn();
            for (const KeysPageModel::RowNote& note : s.analysis.notes[index])
            {
                if (note.clash)
                    ImGui::PushStyleColor(ImGuiCol_Text, kClashColor);
                else
                    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                ImGui::TextWrapped("%s", note.text.c_str());
                ImGui::PopStyleColor();
            }

            ImGui::TableNextColumn();
            if (canRebind && ImGui::SmallButton("Rebind"))
                rebind(row);
            ImGui::PopID();
        }
        ImGui::EndTable();
        for (const std::string& line : s.takeoverFooters)
            ImGui::TextDisabled("%s", line.c_str());
        if (!s.wheelFooter.empty())
            ImGui::TextDisabled("%s", s.wheelFooter.c_str());
    }
}

#endif // MODLOADER_CLIENT_BUILD
