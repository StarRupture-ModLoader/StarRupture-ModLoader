#include "pch.h"
#include "declared_keys.h"
#include "keybind_registry.h"
#include "UI/keys_page_model.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>
#include <set>

namespace Hooks::Input::DeclaredKeys
{
	static std::mutex            s_mutex;
	static std::vector<Entry>    s_entries;
	static std::set<HMODULE>     s_warned;   // plugins already told that a declaration was refused
	static std::atomic<uint32_t> s_revision{0};

	static Result Reject(HMODULE owner)
	{
		return s_warned.insert(owner).second ? Result::RejectedFirst : Result::Rejected;
	}

	Result Declare(HMODULE owner, const char* combo, const char* description)
	{
		std::lock_guard<std::mutex> lock(s_mutex);

		if (!owner || !combo || !description || !*combo || !*description)
			return Reject(owner);
		const size_t comboLen = strnlen(combo, kMaxComboLength + 1);
		const size_t descLen  = strnlen(description, kMaxDescriptionLength + 1);
		if (comboLen > kMaxComboLength || descLen > kMaxDescriptionLength)
			return Reject(owner);

		// Words the registry would not know never match a registered key, so the
		// page would show no clash where there is one: refuse them up front.
		const auto isKeyName = [](const std::string& name) { return NameToModKey(name.c_str()) != EModKey::Unknown; };
		if (!UI::KeysPageModel::UsesKnownWords(combo, isKeyName))
			return Reject(owner);
		const std::string normalized = UI::KeysPageModel::NormalizeCombo(combo);

		size_t owned = 0;
		for (Entry& e : s_entries)
		{
			if (e.owner != owner)
				continue;
			++owned;
			if (UI::KeysPageModel::NormalizeCombo(e.combo) == normalized)
			{
				e.combo       = combo;
				e.description = description;
				++s_revision;
				return Result::Replaced;
			}
		}
		if (owned >= kMaxPerPlugin)
			return Reject(owner);

		s_entries.push_back({owner, combo, description});
		++s_revision;
		return Result::Added;
	}

	void Clear(HMODULE owner)
	{
		std::lock_guard<std::mutex> lock(s_mutex);
		const size_t before = s_entries.size();
		s_entries.erase(std::remove_if(s_entries.begin(), s_entries.end(),
			[owner](const Entry& e) { return e.owner == owner; }), s_entries.end());
		if (s_entries.size() != before)
			++s_revision;
	}

	void ForgetModule(HMODULE module)
	{
		Clear(module);
		std::lock_guard<std::mutex> lock(s_mutex);
		s_warned.erase(module);
	}

	std::vector<Entry> Snapshot()
	{
		std::lock_guard<std::mutex> lock(s_mutex);
		return s_entries;
	}

	uint32_t Revision()
	{
		return s_revision.load();
	}
}
