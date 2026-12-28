#include "pch.h"
#include "loader_keys.h"
#include "keybind_registry.h"
#include "logging/logger.h"

#include <windows.h>
#include <cstring>
#include <mutex>
#include <string>

// Client-only, like the registry it registers with.
#ifdef MODLOADER_CLIENT_BUILD

namespace Hooks::Input::LoaderKeys
{
	namespace
	{
		const Def kDefs[kCount] = {
			{ "UI",      "OpenKey", "F2",    "Opens and closes this window." },
			{ "Console", "OpenKey", "Tilde", "Opens and closes the console." },
		};

		struct Slot
		{
			std::string          current;     // canonical text of the key in use
			std::wstring         iniPath;
			PluginKeybindCallback callback = nullptr;
			ChangedFn            onChanged = nullptr;
			bool                 registered = false;
		};

		// Rebinds come from the render thread; reads come from there and from the
		// game thread (a key callback). The lock keeps the text whole. The registry has its own lock and
		// never calls back in here while holding it.
		std::mutex s_mutex;
		Slot       s_slots[kCount];

		std::wstring Widen(const char* text)
		{
			std::wstring out;
			for (; text && *text; ++text)
				out.push_back(static_cast<wchar_t>(static_cast<unsigned char>(*text)));
			return out;
		}

		// A value the registry can bind, in its canonical spelling; "" when `text`
		// names no key.
		std::string Canonical(const char* text)
		{
			EModKeyModifiers mods = EModKeyMod_None;
			const EModKey key = ParseComboKey(text, mods);
			if (key == EModKey::Unknown)
				return {};
			char buf[64] = {};
			FormatComboString(key, mods, buf, sizeof(buf));
			return buf;
		}

		// The key in the ini file; the default when the setting is missing or
		// empty, and the default with one warning when it is not a key.
		std::string ReadSetting(const Def& def, const wchar_t* iniPath)
		{
			if (!iniPath || !*iniPath)
				return def.defaultCombo;

			wchar_t wide[64] = {};
			GetPrivateProfileStringW(Widen(def.section).c_str(), Widen(def.key).c_str(), L"",
			                         wide, static_cast<DWORD>(sizeof(wide) / sizeof(wide[0])), iniPath);
			if (!wide[0])
				return def.defaultCombo;

			char text[64] = {};
			bool ascii = true;
			for (size_t i = 0; wide[i] && i < sizeof(text) - 1; ++i)
			{
				ascii = ascii && wide[i] < 0x80;
				text[i] = static_cast<char>(wide[i]);
			}
			std::string canonical = ascii ? Canonical(text) : std::string();
			if (canonical.empty())
			{
				ModLoaderLogger::LogWarn(L"[LoaderKeys] %S in [%S] is not a key; using %S instead.",
				                         def.key, def.section, def.defaultCombo);
				return def.defaultCombo;
			}
			return canonical;
		}
	}

	const Def& GetDef(Which which)
	{
		return kDefs[static_cast<int>(which)];
	}

	void Init(Which which, const wchar_t* iniPath, PluginKeybindCallback callback, ChangedFn onChanged)
	{
		const std::string text = ReadSetting(GetDef(which), iniPath);
		{
			std::lock_guard<std::mutex> lock(s_mutex);
			Slot& slot = s_slots[static_cast<int>(which)];
			if (slot.registered)
				UnregisterKeybindByName(slot.current.c_str(), EModKeyEvent::Pressed, slot.callback);
			slot.current    = text;
			slot.iniPath    = iniPath ? iniPath : L"";
			slot.callback   = callback;
			slot.onChanged  = onChanged;
			slot.registered = callback != nullptr;
			if (slot.registered)
				RegisterKeybindByName(text.c_str(), EModKeyEvent::Pressed, callback);
		}
		if (onChanged)
			onChanged(text.c_str());
	}

	std::string Current(Which which)
	{
		std::lock_guard<std::mutex> lock(s_mutex);
		return s_slots[static_cast<int>(which)].current;
	}

	EModKey CurrentKey(Which which)
	{
		EModKeyModifiers mods = EModKeyMod_None;
		return ParseComboKey(Current(which).c_str(), mods);
	}

	bool Rebind(Which which, const char* combo)
	{
		const std::string text = Canonical(combo);
		if (text.empty())
			return false;

		// A click is never a key for the window or the console: one stray click in
		// the capture box would make every click toggle it.
		EModKeyModifiers mods = EModKeyMod_None;
		const EModKey base = ParseComboKey(text.c_str(), mods);
		if (base == EModKey::LeftMouseButton || base == EModKey::RightMouseButton)
			return false;

		ChangedFn notify = nullptr;
		{
			std::lock_guard<std::mutex> lock(s_mutex);
			Slot& slot = s_slots[static_cast<int>(which)];
			if (!slot.registered)
				return false;
			if (slot.current == text)
				return true;

			// The new key first, so there is no moment with neither.
			RegisterKeybindByName(text.c_str(), EModKeyEvent::Pressed, slot.callback);
			UnregisterKeybindByName(slot.current.c_str(), EModKeyEvent::Pressed, slot.callback);
			slot.current = text;

			// The one write: the setting is saved as it is chosen.
			if (!slot.iniPath.empty())
			{
				const Def& def = GetDef(which);
				WritePrivateProfileStringW(Widen(def.section).c_str(), Widen(def.key).c_str(),
				                           Widen(text.c_str()).c_str(), slot.iniPath.c_str());
			}
			notify = slot.onChanged;
		}
		if (notify)
			notify(text.c_str());
		return true;
	}

	bool Find(const char* section, const char* key, Which* which)
	{
		if (!section || !key)
			return false;
		for (int i = 0; i < kCount; ++i)
		{
			if (strcmp(kDefs[i].section, section) == 0 && strcmp(kDefs[i].key, key) == 0)
			{
				if (which)
					*which = static_cast<Which>(i);
				return true;
			}
		}
		return false;
	}
}

#endif // MODLOADER_CLIENT_BUILD
