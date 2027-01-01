#pragma once

#include "key_hold_rules.h"

#include <windows.h>
#include <cstdint>
#include <memory>

// ---------------------------------------------------------------------------
// Key hold-back: the published view (v85, client builds only)
//
// The rules are in key_hold_rules.h. This file builds the View they read from the
// tables behind key modes (KeyModes, DeclaredKeys, the plugin list and the denied
// names) and publishes it as one immutable object, so the key dispatcher, the
// blocking check and IsKeyHeld judge a key without taking a table lock.
//
// Threads. Refresh runs on the game thread, once per tick, never from SetMode or a
// declaration (a plugin in PluginInit holds the plugin manager's lock). Current and
// JudgeFor are safe from any thread. A change reaches dispatch at the next tick.
// ---------------------------------------------------------------------------

namespace Hooks::Input::KeyHold
{
	// A module as an owner id: its handle as a number, 0 for none or the loader.
	inline uint64_t IdOf(HMODULE module) { return static_cast<uint64_t>(reinterpret_cast<uintptr_t>(module)); }

	// Rebuilds the view when a table, the plugin list, a denied name or the
	// "Hold keys back" setting has changed since the last call; otherwise does nothing.
	// Game thread, after KeyModes::Tick.
	void Refresh();

	// The published view; null before the first Refresh (everything is delivered).
	std::shared_ptr<const View> Current();

	// Replaces the view. Refresh's last step; the tests call it with a hand-built one.
	void Publish(std::shared_ptr<const View> view);

	// Judge against `view` (null = deliver) for `owner` (the module of a registration or of the caller).
	// Also delivers when the setting is off right now, even before the next Refresh.
	Verdict JudgeFor(const View* view, HMODULE owner, uint32_t comboId);

	// The same for a wheel notch: `sidedMods` are the wheel's own modifier bits (folded here),
	// `horizontal` for the sideways wheel, which only a full takeover holds.
	Verdict JudgeWheelFor(const View* view, HMODULE owner, uint32_t sidedMods, bool horizontal);

	// A key was just held back: logs one line the first time this (owner, combo, mode,
	// reason) is seen. `comboText` is how the combination reads ("F7", "Ctrl+G"). Any
	// thread; take no lock of the registry's around it.
	void NoteHeld(const View& view, HMODULE owner, uint32_t comboId, const char* comboText, const Verdict& verdict);

	// A plugin is leaving: forget the log lines it is part of. Before FreeLibrary.
	void ForgetModule(HMODULE module);

	// How many distinct held-back lines have been logged since the last forget (for tests).
	size_t LoggedCount();
}
