#pragma once

#include "key_modes_rules.h"
#include "plugins/plugin_interface.h"

#include <windows.h>
#include <cstdint>
#include <string>
#include <vector>

// ---------------------------------------------------------------------------
// Key modes (v85, client builds only)
//
// The table behind IPluginInputEvents::DeclareMode, SetMode, IsModeActive and
// RegisterOnModeChanged: named on/off states a key can be tied to ("camera.editor",
// "menu.map"). The names and the rules on them are in key_modes_rules.h.
//
//  - Owners. The loader owns world, pause, menu (and menu.*), build-menu and
//    overlay, and sets them from the game's UI state each tick. building and
//    drone are shared: any plugin may report them, and any plugin may declare
//    children and owns those. Every other root belongs to the plugin that
//    declared it first; nobody else may declare under it.
//  - A mode that is on counts its parents on. Two modes of one plugin under one
//    parent switch each other off.
//  - A plugin that is unloaded, reloaded or switched off after a fault loses its
//    modes: they go off, the change is delivered, and its declarations and
//    callbacks are dropped.
//  - SetMode, IsActive and Snapshot are safe from any thread (one small lock,
//    never held while a plugin callback runs). Changes are delivered by Tick on
//    the game thread, once per tick, as the state each mode ended the tick in.
// ---------------------------------------------------------------------------

namespace Hooks::Input::KeyModes
{
	constexpr size_t kMaxLabelLength = 80;
	constexpr size_t kMaxModesPerPlugin = 64;

	enum class Result
	{
		Ok,
		Refused,        // bad name, wrong owner, unknown mode, over the limit
		RefusedFirst    // Refused, and the first for this plugin: the caller logs it
	};

	// One row of the table for the Keys page. owner is null for the loader.
	struct ModeInfo
	{
		std::string name;
		std::string label;        // the declared label, or the name when none was given
		std::string labelChain;   // "Building > Replacing a rail piece"
		std::string parent;       // "" for a root
		HMODULE     owner = nullptr;
		RootKind    kind  = RootKind::Mod;
		bool        on    = false;   // now, parents counted
		bool        known = false;   // the loader has been told this mode's state at least once
		bool        full  = false;   // a full takeover (own or an ancestor's): no other mod's key while on
	};

	// A name under menu, build-menu (read from the same layer), or "*": asking about
	// it makes the loader read the menu layer.
	inline bool IsMenuName(std::string_view n)
	{
		return n == "*" || n == "menu" || n == "build-menu" || n.substr(0, 5) == "menu.";
	}

	// Declares a mode, or changes the label of one this owner declared. Any thread.
	Result Declare(HMODULE owner, const char* name, const char* label);

	// Marks a mode this owner declared as a full takeover: while it is on, no other
	// mod's key is delivered. Descendants are full too. Lasts until the plugin unloads.
	// Refused (RefusedFirst once per plugin) for an unknown name, a mode another plugin
	// owns, a loader name and the bare shared roots. Any thread.
	Result DeclareFull(HMODULE owner, const char* name);

	// The reserved name every loader with the hold-back slots answers true to, so a
	// plugin can tell such a loader from one whose table ends at 128 bytes.
	constexpr const char* kHoldsKeysName = "loader.holds-keys";

	// Switches a mode on or off. Only the owner may, except building and drone,
	// where each plugin reports its own vote and the mode is on while any vote is
	// on or any child is. Switching one on switches its exclusive siblings off.
	Result Set(HMODULE owner, const char* name, bool on);

	// Whether a mode is on, parents counted. False for an unknown name. A name
	// under menu asks the loader to read the menu layer for `asker`. Any thread.
	bool IsActive(const char* name, HMODULE asker);

	// Callbacks for a mode's changes: the name, or "*" for all. Delivered by Tick.
	// A named callback registered while its mode is already on is told so once, on
	// the next tick ("*" hears changes only). The owner of the registration is the
	// module the callback lives in. A callback may unregister others: one removed
	// before its turn is not called.
	void RegisterChanged(const char* name, PluginModeChangedCallback callback, void* userData);
	void UnregisterChanged(PluginModeChangedCallback callback, void* userData);

	// A plugin declared a key use under, or asked about, a menu mode.
	void NoteMenuUse(HMODULE module);
	bool MenuReadWanted();

	// The loader's own modes from this tick's UI state bits (PLUGIN_UI_*).
	// menuBitsRead says the menu layer was read this tick; when it was not, the
	// menu modes are off. Game thread, once per tick, before Tick.
	void FeedLoaderState(uint64_t uiBits, bool menuBitsRead, bool overlayOpen);

	// Switches off the modes of a plugin that was switched off after a fault,
	// then delivers what changed. Game thread, once per tick. Takes its own
	// PluginCallGate scope before it reads the table, so a plugin is not freed
	// between the read and its callback.
	void Tick();

	// A plugin is leaving: see the notes at the top. Before FreeLibrary.
	void ForgetModule(HMODULE module);

	// A copy of the table, sorted by name, for the page. Any thread.
	std::vector<ModeInfo> Snapshot();

	// Changes whenever the table or a mode's state does. Any thread.
	uint32_t Revision();
}
