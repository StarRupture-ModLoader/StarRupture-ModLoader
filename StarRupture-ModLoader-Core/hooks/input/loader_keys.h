#pragma once

#include "../../plugins/plugin_interface.h"
#include <string>

// ---------------------------------------------------------------------------
// The loader's own two keys: the one that opens and closes the loader window
// (F2) and the one that opens and closes the developer console (Tilde).
//
// Each is a key setting of its own in modloader.ini ([UI] OpenKey and
// [Console] OpenKey, the names the loader has always read). This module keeps
// the current text in memory, registers the key with the keybind registry and
// moves that registration when the key is rebound, so a change applies at once
// and nothing reads the file again. The Keys page and the Settings tab rebind
// through here; the registry stays the one place that decides who gets a key.
// ---------------------------------------------------------------------------

namespace Hooks::Input::LoaderKeys
{
	enum class Which { Overlay = 0, Console = 1 };
	constexpr int kCount = 2;

	struct Def
	{
		const char* section;        // modloader.ini section: "UI" or "Console"
		const char* key;            // always "OpenKey"
		const char* defaultCombo;   // "F2" or "Tilde"
		const char* description;    // what the key does, for the Keys page
	};

	const Def& GetDef(Which which);

	// Called with the key text now in use: once from Init and again whenever a
	// rebind changes it. Runs on the thread that called, with no lock held.
	using ChangedFn = void (*)(const char* combo);

	// Reads the key from the ini file at iniPath, registers it with `callback`
	// and calls `onChanged` (may be null) with it. A missing setting is the
	// default; a value that is not a key falls back to the default and logs one
	// line. Nothing is written. Calling it again replaces the earlier registration.
	void Init(Which which, const wchar_t* iniPath, PluginKeybindCallback callback, ChangedFn onChanged);

	// The key in use, in the registry's canonical spelling ("F2", "Ctrl+Tilde").
	std::string Current(Which which);

	// The key part of the combination in use, without modifiers.
	EModKey CurrentKey(Which which);

	// Moves the registration to `combo` and writes it to the ini file once.
	// False, with nothing changed, when `combo` names no key.
	bool Rebind(Which which, const char* combo);

	// True when (section, key) is the setting of one of the two keys.
	bool Find(const char* section, const char* key, Which* which);
}
