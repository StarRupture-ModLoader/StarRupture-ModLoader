#pragma once

#include "../../plugins/plugin_interface.h"
#include "key_modes_rules.h"
#include "key_hold_rules.h"
#include <cstdint>
#include <string>
#include <vector>
#include <utility>

// ---------------------------------------------------------------------------
// Keybind Registry (v15, client builds only)
//
// Internal registry used by the input processor and hooks_interface.
// Stores plugin-registered callbacks keyed by (EModKey, EModKeyEvent).
// Provides bidirectional lookups between EModKey, VK code, and UE key name.
// ---------------------------------------------------------------------------

namespace Hooks::Input
{
	// Initialize internal tables (no-op after first call).
	void Initialize();

	// Shutdown: clear all registered callbacks.
	void Shutdown();

	// Drops every keybind whose callback lives in `module` (a plugin being unloaded).
	void ForgetModule(HMODULE module);

	// --- Callback registration (by enum) ---
	void RegisterKeybind(EModKey key, EModKeyEvent event, PluginKeybindCallback callback);
	void UnregisterKeybind(EModKey key, EModKeyEvent event, PluginKeybindCallback callback);

	// --- Callback registration (by name string, plain or combo) ---
	// Accepts "F5" or combo strings like "Ctrl+C", "Shift+F5", "Ctrl+Shift+Delete".
	// Routes to plain or combo storage automatically; callback signature is the same either way.
	void RegisterKeybindByName(const char* combo, EModKeyEvent event, PluginKeybindCallback callback);
	void UnregisterKeybindByName(const char* combo, EModKeyEvent event, PluginKeybindCallback callback);

	// Called by the config UI when a Keybind config entry changes value.
	// Finds the by-name registrations whose stored combo matches oldCombo AND
	// whose callback lives in pluginName's DLL, and re-registers them with
	// newCombo in-place. Other plugins on the same combo are left alone. When
	// two different callbacks of the plugin match, nothing moves and a warning
	// is logged: a registration does not say which setting it came from.
	// Moved: at least one registration moved. NoMatch: none matched (or the new
	// combo did not parse, or the plugin is not loaded), so nothing was moved
	// and nothing is ambiguous. Ambiguous: two callbacks matched and none moved,
	// so a registration still sits on the old combo.
	enum class KeybindUpdate { Moved, NoMatch, Ambiguous };
	KeybindUpdate UpdateKeybindByName(const char* pluginName, const char* oldCombo, const char* newCombo);

	// --- Advanced combo registration (v28) ---
	// Register by enum + modifier mask; callback receives the mods at fire time.
	void RegisterKeybindCombo(EModKey key, EModKeyModifiers mods, EModKeyEvent event, PluginKeybindComboCallback callback);
	void UnregisterKeybindCombo(EModKey key, EModKeyModifiers mods, EModKeyEvent event, PluginKeybindComboCallback callback);

	// --- Lookup helpers ---

	// Returns the Win32 VK code for a given EModKey, or 0 if unknown.
	int ModKeyToVK(EModKey key);

	// Returns the EModKey for a Win32 VK code, or EModKey::Unknown.
	EModKey VKToModKey(int vk);

	// Returns the UE key name string for a given EModKey, or nullptr if unknown.
	const char* ModKeyToName(EModKey key);

	// Returns the EModKey for a UE key name string (case-insensitive), or EModKey::Unknown.
	EModKey NameToModKey(const char* name);

	// Returns the current modifier bitmask by sampling GetAsyncKeyState.
	EModKeyModifiers SampleCurrentModifiers();

	// v72: true while `keyName` ("F5", "Shift+K", as RegisterKeybindByName takes
	// it) is held and the game window has focus. A name with modifiers needs
	// exactly those modifiers, as its callbacks do. Any thread.
	bool IsKeyHeld(const char* keyName);

	// IsKeyHeld for a known caller (a tracked plugin's module): also reads false while the
	// loader holds the key back from that plugin. A null caller reads as IsKeyHeld does.
	bool IsKeyHeldFor(const char* keyName, HMODULE caller);

	// True while key input can be read: the overlay host knows the game window, the same
	// test IsKeyHeld makes. False with the overlay off and before its first frame. Any thread.
	bool IsKeyInputLive();

	// A number for a key combination, equal for equal combinations however they were
	// written (the registry's key and modifiers, or the text a plugin declared, read as
	// the Keys page reads it). 0 = not a combination. The wheel has a key part of its own.
	uint32_t ComboId(EModKey key, EModKeyModifiers mods);
	uint32_t WheelComboId(EModKeyModifiers mods);
	uint32_t ComboId(const char* combo);

	// Reads "Ctrl+Shift+F5" into its key and modifiers, as RegisterKeybindByName does.
	// EModKey::Unknown (and no modifiers) when the text names no key.
	EModKey ParseComboKey(const char* combo, EModKeyModifiers& outMods);

	// Formats a combo string into outBuf (e.g. "Ctrl+F5"). Returns outBuf.
	// mods == EModKeyMod_None produces just the key name.
	const char* FormatComboString(EModKey key, EModKeyModifiers mods, char* outBuf, size_t outLen);

	// --- Blocking ---
	// Add or remove `owner`'s request that a combo (e.g. "Ctrl+C", "F5") be
	// blocked. A combo blocks while any owner still wants it: the InputKey
	// detour then returns false for it, preventing UE5 from processing the key.
	// `owner` identifies one keybind config entry (the config UI uses
	// "<plugin>|<section>|<key>"), so two plugins sharing a key cannot clear each
	// other's blocking. Persisted to the plugin INI by the config UI.
	void SetComboBlocking(const char* owner, const char* comboStr, bool blocking);

	// Drops every blocking request whose owner belongs to `pluginName` (owners
	// read "<plugin>|<section>|<key>"). For a plugin being unloaded; loading it
	// again applies its blocking from its INI.
	void ForgetPluginBlocking(const char* pluginName);

	// Returns true if the given (key, mods) combination is currently set to blocking.
	// Uses FormatComboString to produce the canonical key and looks it up in the map.
	// Returns false (non-blocking) by default when no entry exists.
	bool ShouldBlock(EModKey key, EModKeyModifiers mods);

	// The same, judged against `view` (null = deliver everything): an owner whose
	// verdict for the combination is Held does not count, so the game gets a key no
	// mod is receiving. The no-view form reads the current view.
	bool ShouldBlock(EModKey key, EModKeyModifiers mods, const KeyHold::View* view);

	// --- Typing exemptions ---
	// By default a keybind does not fire while a game or ImGui text field has
	// focus, so typing "Port" into a box cannot trigger a plugin bound to "P".
	// Escape is always exempt; register additional keys here when a toggle key
	// must be able to dismiss the very window whose text box is focused (the
	// developer console's open key). Add on open, remove on close, so the key
	// still types normally everywhere else.
	void SetTypingExempt(EModKey key, bool exempt);
	bool IsTypingExempt(EModKey key);

	// --- Keybind capture ---
	// While the config UI's "press a key" modal is up, no keybind fires: the key
	// being pressed is the answer to the modal, not a command. Call
	// NoteKeybindCaptureFrame() every frame the modal is shown (capture lapses
	// by itself ~500 ms after the last call) and EndKeybindCapture() when it
	// commits or cancels; the latter keeps suppressing until the captured
	// keypress has been released.
	void NoteKeybindCaptureFrame();
	void EndKeybindCapture();

	// --- Dispatch ---
	// Fires simple callbacks. These carry no modifiers of their own and so fire
	// whatever is held, but `mods` is still needed: a bind registered for exactly
	// the modifiers currently down shadows them, so Ctrl+F7 does not also fire a
	// plugin that only asked for F7.
	void Dispatch(EModKey key, EModKeyModifiers mods, EModKeyEvent event);
	// Fires named-combo and advanced-combo callbacks for the given key + current mods.
	// Modifier-less named entries follow the same shadowing rule as Dispatch.
	void DispatchCombo(EModKey key, EModKeyModifiers mods, EModKeyEvent event);

	// --- Diagnostics ---
	// How many callbacks are registered, split by kind, plus how many combos are
	// currently set to swallow their key from the game. For the debug HUD: a
	// keybind count that keeps climbing across plugin reloads is a plugin
	// re-registering without unregistering, and a blocking entry that outlives
	// the plugin that set it is why a key stopped reaching the game.
	void GetRegistrationCounts(int* outSimple, int* outNamedCombos,
	                           int* outAdvancedCombos, int* outBlocking);

	// Changes whenever a registration or the blocking map does, including a live
	// rebind, so a page that lists them can tell when to look again. The counts
	// above stay equal when one key is swapped for another; this does not.
	uint32_t GetRegistrationRevision();

	// The combos currently set to blocking, comma-separated, into a caller buffer.
	//
	// The count alone is not actionable: a blocking entry swallows its key before
	// UE ever sees it, so "3 keys blocked" leaves the player guessing which three
	// stopped working. Naming them turns "my character will not walk" into "W is
	// blocked" in one glance, which is the difference between a readout and a
	// diagnosis.
	void GetBlockedCombos(char* out, int outSize);

	// --- Listing (read-only) ---
	// For a page that shows every registered key. Nothing here changes the
	// registry and no callback is ever called: a callback is only read as an
	// address, to find the DLL it lives in.

	// A loaded plugin and the DLL it runs from.
	struct PluginModuleName
	{
		HMODULE     module = nullptr;
		std::string name;
	};

	// The plugins that have finished initialising. Take it once per listing and
	// pass it to OwnerNameOfModule for every entry.
	std::vector<PluginModuleName> GetPluginModuleNames();

	// Who a module belongs to, in the words the listings use: the plugin's name,
	// "" for the loader's own image, "unknown" for any other module or none.
	std::string OwnerNameOfModule(HMODULE module, const std::vector<PluginModuleName>& plugins);

	// One registered key. `combo` is the canonical text ("F7", "Ctrl+Shift+F7")
	// built from key and mods as the registry holds them now, so a live rebind
	// shows the new key. `blocking` is true when that combination is set to be
	// kept from the game. `callbackId` is the callback's address, an identity
	// to tell registrations apart and never to be called.
	struct RegistrationInfo
	{
		std::string      combo;
		EModKey          key = EModKey::Unknown;
		EModKeyModifiers mods = EModKeyMod_None;
		EModKeyEvent     event = EModKeyEvent::Pressed;
		std::string      ownerPlugin;
		bool             blocking = false;
		uintptr_t        callbackId = 0;
	};

	// Replaces `out` with a copy of the simple, named and advanced-combo
	// registrations, taken under the registry lock. Any thread.
	void EnumerateRegistrations(std::vector<RegistrationInfo>& out);

	// A key a plugin declared with DeclareKeyUse (v85): the plugin's name and its
	// own words for the combination and what it does. Display only.
	struct DeclaredKeyInfo
	{
		std::string ownerPlugin;
		std::string combo;
		std::string description;
		std::string mode;          // the mode it works in, "" for always (it may not be declared)
	};

	// A key mode (v85) for the Keys page. ownerPlugin is "" for the loader's own.
	struct ModeEntry
	{
		std::string name;
		std::string label;
		std::string labelChain;    // "Building > Replacing a rail piece"
		std::string parent;
		std::string ownerPlugin;
		KeyModes::RootKind kind = KeyModes::RootKind::Mod;
		bool        on = false;
		bool        known = false;   // the loader has been told its state at least once
		bool        full = false;    // a full takeover (own or an ancestor's)
	};

	// A key a plugin says it shares on purpose with another plugin (DeclareSharedKey).
	struct SharedKeyInfo
	{
		std::string ownerPlugin;
		std::string combo;         // normalized
		std::string otherMod;
	};

	// A copy of every shared key. Any thread.
	std::vector<SharedKeyInfo> EnumerateSharedKeys();

	// A copy of every declared mode with its state now. Any thread.
	std::vector<ModeEntry> EnumerateModes();

	// A copy of every declared key. Any thread.
	std::vector<DeclaredKeyInfo> EnumerateDeclaredKeys();

	// Process a WM_KEY*/WM_MOUSE* window message: translate it to an EModKey,
	// fire all registered keybind callbacks (simple + combo), and return true if
	// the message should be swallowed (blocking mode is set for this combo).
	// Auto-repeat (WM_KEYDOWN with lParam bit 30 set) is silently ignored.
	// Used by the ImGui host DLL WndProc hook as a callback into the main DLL.
	bool ProcessWindowMessage(UINT msg, WPARAM wParam, LPARAM lParam);
}
