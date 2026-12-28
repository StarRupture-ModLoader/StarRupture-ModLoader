#include "pch.h"
#include "key_hold.h"
#include "declared_keys.h"
#include "key_modes.h"
#include "keybind_registry.h"
#include "UI/global_settings.h"
#include "logging/logger.h"
#include "plugins/plugin_guard.h"
#include "plugins/plugin_manager.h"

#include <algorithm>
#include <atomic>
#include <functional>
#include <mutex>
#include <set>
#include <tuple>

#ifdef MODLOADER_CLIENT_BUILD

namespace Hooks::Input::KeyHold
{
	static std::atomic<std::shared_ptr<const View>> s_view;

	// What the published view was built from. Game thread only.
	struct Built
	{
		bool     valid   = false;
		bool     enabled = false;
		uint32_t modes   = 0;
		uint32_t keys    = 0;
		uint32_t guard   = 0;
		unsigned plugins = 0;
	};
	static Built s_built;

	std::shared_ptr<const View> Current()
	{
		return s_view.load();
	}

	void Publish(std::shared_ptr<const View> view)
	{
		s_view.store(std::move(view));
	}

	Verdict JudgeFor(const View* view, HMODULE owner, uint32_t comboId)
	{
		if (!view || !owner || !UI::GlobalSettings::GetHoldKeysBack())
			return {};
		return Judge(*view, IdOf(owner), comboId);
	}

	Verdict JudgeWheelFor(const View* view, HMODULE owner, uint32_t sidedMods, bool horizontal)
	{
		if (!view || !owner || !UI::GlobalSettings::GetHoldKeysBack())
			return {};
		return JudgeWheel(*view, IdOf(owner), WheelComboId(static_cast<EModKeyModifiers>(FoldWheelMods(sidedMods))), horizontal);
	}

	static int ModeIndex(const std::vector<Mode>& modes, const std::string& name)
	{
		for (size_t i = 0; i < modes.size(); ++i)
			if (modes[i].name == name)
				return static_cast<int>(i);
		return -1;
	}

	void Refresh()
	{
		const bool     enabled = UI::GlobalSettings::GetHoldKeysBack();
		// Read before the tables are copied: a change in between is seen again next tick.
		const uint32_t modes   = KeyModes::Revision();
		const uint32_t keys    = DeclaredKeys::Revision();
		const uint32_t guard   = PluginGuard::Revision();
		const unsigned plugins = PluginManager::GetPluginGeneration();
		if (s_built.valid && s_built.enabled == enabled && s_built.modes == modes &&
		    s_built.keys == keys && s_built.guard == guard && s_built.plugins == plugins)
			return;

		auto view = std::make_shared<View>();
		view->enabled = enabled;

		const std::vector<PluginModuleName> list = GetPluginModuleNames();
		for (const PluginModuleName& p : list)
		{
			const uint64_t id = IdOf(p.module);
			view->tracked.push_back(id);
			view->names.push_back(p.name);
			if (PluginGuard::IsDeniedName(p.name))
				view->denied.push_back(id);
		}

		for (const KeyModes::ModeInfo& m : KeyModes::Snapshot())
		{
			Mode mode;
			mode.name  = m.name;
			mode.owner = IdOf(m.owner);
			mode.on    = m.on;
			mode.known = m.known;
			mode.full  = m.full;
			view->modes.push_back(std::move(mode));
		}
		for (size_t i = 0; i < view->modes.size(); ++i)
			if (view->modes[i].full && view->modes[i].on)
				view->fullOn.push_back(static_cast<int>(i));

		for (const DeclaredKeys::Entry& e : DeclaredKeys::Snapshot())
		{
			const uint32_t combo = ComboId(e.combo.c_str());
			if (!combo)
				continue;
			view->uses.push_back({ IdOf(e.owner), combo, e.mode.empty() ? -1 : ModeIndex(view->modes, e.mode) });
		}
		std::stable_sort(view->uses.begin(), view->uses.end(),
		                 [](const Use& a, const Use& b) { return a.comboId < b.comboId; });

		for (const DeclaredKeys::Shared& s : DeclaredKeys::SnapshotShared())
		{
			const uint32_t combo = ComboId(s.combo.c_str());
			const uint64_t other = IdOfName(*view, s.otherMod);
			if (combo && other)
				view->shared.push_back({ IdOf(s.owner), other, combo });
		}

		s_built = { true, enabled, modes, keys, guard, plugins };
		Publish(std::move(view));
	}

	// Each line is logged once: (owner, combo, mode, reason, mode's owner) as integers.
	static std::mutex s_logMutex;
	static std::set<std::tuple<uint64_t, uint32_t, size_t, int, uint64_t>> s_logged;

	static std::string NameOf(const View& v, uint64_t id)
	{
		for (size_t i = 0; i < v.tracked.size() && i < v.names.size(); ++i)
			if (v.tracked[i] == id)
				return v.names[i];
		return "the loader";
	}

	void NoteHeld(const View& view, HMODULE owner, uint32_t comboId, const char* comboText, const Verdict& verdict)
	{
		if (!verdict.held || verdict.mode < 0 || static_cast<size_t>(verdict.mode) >= view.modes.size())
			return;

		const Mode& mode = view.modes[static_cast<size_t>(verdict.mode)];
		const auto  key  = std::make_tuple(IdOf(owner), comboId, std::hash<std::string>{}(mode.name),
		                                   static_cast<int>(verdict.reason), mode.owner);
		{
			std::lock_guard<std::mutex> lock(s_logMutex);
			if (!s_logged.insert(key).second)
				return;
		}

		const std::string who = NameOf(view, IdOf(owner));
		if (verdict.reason == Reason::OwnModeOff)
			ModLoaderLogger::LogInfo(L"[KeyModes] %S held back from %S: its own mode %S is off",
			                         comboText ? comboText : "?", who.c_str(), mode.name.c_str());
		else
			ModLoaderLogger::LogInfo(L"[KeyModes] %S held back from %S: takeover by %S (%S)",
			                         comboText ? comboText : "?", who.c_str(), mode.name.c_str(),
			                         NameOf(view, mode.owner).c_str());
	}

	void ForgetModule(HMODULE module)
	{
		const uint64_t id = IdOf(module);
		std::lock_guard<std::mutex> lock(s_logMutex);
		for (auto it = s_logged.begin(); it != s_logged.end();)
			it = (std::get<0>(*it) == id || std::get<4>(*it) == id) ? s_logged.erase(it) : std::next(it);
	}

	size_t LoggedCount()
	{
		std::lock_guard<std::mutex> lock(s_logMutex);
		return s_logged.size();
	}
}

#endif // MODLOADER_CLIENT_BUILD
