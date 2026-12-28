#pragma once

#include <windows.h>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// ---------------------------------------------------------------------------
// Declared keys (v85)
//
// Keys and mouse combinations a plugin reads itself (polling, a wheel handler,
// a window hook) and tells the loader about through
// IPluginInputEvents::DeclareKeyUse, so the Keys page can list them and flag
// clashes. Display only: nothing here is ever dispatched.
//
// An entry belongs to the plugin DLL that made the call, kept as the module so
// it can be dropped when that plugin unloads; the plugin's name is looked up
// when the list is read (Hooks::Input::EnumerateDeclaredKeys).
// ---------------------------------------------------------------------------

namespace Hooks::Input::DeclaredKeys
{
	constexpr size_t kMaxComboLength       = 64;
	constexpr size_t kMaxDescriptionLength = 200;
	constexpr size_t kMaxPerPlugin         = 64;

	struct Entry
	{
		HMODULE     owner = nullptr;
		std::string combo;         // as the plugin wrote it
		std::string description;
		std::string mode;          // key mode name, "" for always
	};

	enum class Result
	{
		Added,
		Replaced,        // same owner and combination: the description was replaced
		Rejected,        // empty, too long, not made of key names, or the plugin is at its limit
		RejectedFirst    // Rejected, and the first for this plugin: the caller logs it
	};

	// Two spellings of one combination ("Alt+Wheel", "alt + wheel") are one entry,
	// the later text winning. Any thread.
	// One entry is a combination in a mode: the same combination in two modes is two entries.
	Result Declare(HMODULE owner, const char* combo, const char* description, const char* mode = nullptr);

	// A combination this plugin shares on purpose with another plugin (matched by that
	// plugin's name, any case, when read): neither holds the other's key back. combo is
	// stored normalized.
	struct Shared
	{
		HMODULE     owner = nullptr;
		std::string combo;
		std::string otherMod;
	};

	// Same checks as Declare (known words), at most kMaxPerPlugin per plugin; the same
	// combo and plugin name again is one entry (Replaced). Any thread.
	Result DeclareShared(HMODULE owner, const char* combo, const char* otherMod);

	// A copy of the shared keys, taken under the lock. Any thread.
	std::vector<Shared> SnapshotShared();

	// Drops every entry (and shared key) `owner` made.
	void Clear(HMODULE owner);

	// A plugin being unloaded: its entries go, and so does the note that it was warned.
	void ForgetModule(HMODULE module);

	// A copy, taken under the lock.
	std::vector<Entry> Snapshot();

	// Changes whenever the list does, so a page can tell when to look again.
	uint32_t Revision();
}
