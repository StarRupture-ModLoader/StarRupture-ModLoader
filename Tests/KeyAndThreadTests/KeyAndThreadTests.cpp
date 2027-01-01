// IsKeyHeld and IsGameThread test: the two v72 queries a plugin's tick polls.
// Also covers the input-ownership decisions in core/input_arbitration.h.
//
// A console program: no game, no overlay. keybind_registry.cpp and
// game_thread_dispatch.cpp are the loader's own source files; the keyboard,
// the foreground window and the text fields are test doubles (pch.h,
// test_doubles.cpp), so the tests hold keys, move focus and type without
// touching the real desktop. Key messages go straight to the registry's
// ProcessWindowMessage, as the overlay's window procedure hands them over.
#include "hooks/input/keybind_registry.h"
#include "hooks/input/loader_keys.h"
#include "hooks/input/declared_keys.h"
#include "hooks/input/key_modes.h"
#include "hooks/input/key_hold_rules.h"
#include "hooks/input/key_hold.h"
#include "plugins/plugin_guard.h"
#include "utils/game_thread_dispatch.h"
#include "plugins/plugin_timing.h"
#include "test_doubles.h"
#include "core/ui_state.h"
#include "core/input_arbitration.h"
#include "logging/ue_log.h"

#include <windows.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <string>
#include <thread>
#include <vector>

static int g_checks = 0;
static int g_failed = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        ++g_checks;                                                              \
        if (!(cond)) {                                                           \
            ++g_failed;                                                          \
            printf("    FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);           \
        }                                                                        \
    } while (0)

static void RunTest(const char* name, void (*fn)())
{
    const int before = g_failed;
    printf("[ RUN  ] %s\n", name);
    fn();
    printf("[ %s ] %s\n", g_failed == before ? " OK " : "FAIL", name);
}

// Every allocation in the process, so a test can see that IsKeyHeld makes none.
static std::atomic<long> g_allocations{ 0 };

void* operator new(size_t size)
{
    ++g_allocations;
    if (void* p = std::malloc(size ? size : 1))
        return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, size_t) noexcept { std::free(p); }

using Hooks::Input::IsKeyHeld;
using Hooks::Input::IsKeyHeldFor;
using Hooks::Input::ProcessWindowMessage;
using TestDoubles::SetKeyDown;

// Two windows that are never created; only their identity is compared.
static const HWND kGame  = reinterpret_cast<HWND>(static_cast<uintptr_t>(0x1000));
static const HWND kOther = reinterpret_cast<HWND>(static_cast<uintptr_t>(0x2000));

// The game window exists and has focus, and nothing is held.
static void Reset()
{
    TestDoubles::ReleaseAllKeys();
    TestDoubles::gameWindow = kGame;
    TestDoubles::foreground = kGame;
    TestDoubles::buttonsSwapped = false;
    TestDoubles::gameTextFocused = false;
    TestDoubles::imguiTextActive = false;
}

// A key going down or up in the game window: the keyboard state, then the
// message (a first press, not an auto-repeat).
static void Press(int vk)
{
    SetKeyDown(vk, true);
    ProcessWindowMessage(WM_KEYDOWN, vk, 0);
}

static void Release(int vk)
{
    SetKeyDown(vk, false);
    ProcessWindowMessage(WM_KEYUP, vk, 0xC0000000);
}

// ---------------------------------------------------------------------------
// IsKeyHeld
// ---------------------------------------------------------------------------

static void SingleKey()
{
    Reset();
    CHECK(!IsKeyHeld("F5"));
    SetKeyDown(VK_F5, true);
    CHECK(IsKeyHeld("F5"));
    CHECK(IsKeyHeld("f5"));                // names are case-insensitive, as the registry's are
    CHECK(!IsKeyHeld("F6"));
    SetKeyDown('K', true);
    CHECK(IsKeyHeld("K"));
    SetKeyDown(VK_F5, false);
    CHECK(!IsKeyHeld("F5"));
    CHECK(IsKeyHeld("K"));
}

static void ModifierChords()
{
    Reset();
    SetKeyDown('K', true);
    CHECK(!IsKeyHeld("Shift+K"));          // K alone is not Shift+K
    SetKeyDown(VK_LSHIFT, true);
    CHECK(IsKeyHeld("Shift+K"));
    CHECK(IsKeyHeld("shift + k"));         // the registry's parser trims and ignores case
    SetKeyDown(VK_LSHIFT, false);
    SetKeyDown(VK_RSHIFT, true);
    CHECK(IsKeyHeld("Shift+K"));           // either side counts, as SampleCurrentModifiers says

    Reset();
    SetKeyDown(VK_F5, true);
    SetKeyDown(VK_LCONTROL, true);
    CHECK(!IsKeyHeld("Ctrl+Shift+F5"));    // every modifier named must be held
    SetKeyDown(VK_RSHIFT, true);
    CHECK(IsKeyHeld("Ctrl+Shift+F5"));
    CHECK(IsKeyHeld("Shift+Control+F5"));  // token order and "Control", as the registry reads them
    SetKeyDown(VK_F5, false);
    CHECK(!IsKeyHeld("Ctrl+Shift+F5"));    // modifiers alone are not the chord

    Reset();
    SetKeyDown(VK_F7, true);
    SetKeyDown(VK_LMENU, true);
    CHECK(IsKeyHeld("Alt+F7"));
}

// DispatchCombo's rule for a named entry: modifiers must match exactly, and a
// name without modifiers ignores them.
static void ExtraModifierHeld()
{
    Reset();
    SetKeyDown('K', true);
    SetKeyDown(VK_LSHIFT, true);
    SetKeyDown(VK_LCONTROL, true);
    CHECK(!IsKeyHeld("Shift+K"));          // Ctrl is held as well: not exactly Shift
    CHECK(IsKeyHeld("Ctrl+Shift+K"));
    CHECK(IsKeyHeld("K"));                 // no modifiers named: held whatever else is
    SetKeyDown(VK_LCONTROL, false);
    CHECK(IsKeyHeld("Shift+K"));
}

static void ModifierAsKey()
{
    Reset();
    CHECK(!IsKeyHeld("LeftShift"));
    SetKeyDown(VK_LSHIFT, true);
    CHECK(IsKeyHeld("LeftShift"));
    CHECK(!IsKeyHeld("RightShift"));
    CHECK(!IsKeyHeld("Shift"));            // a modifier token alone names no key
}

static void MouseButtons()
{
    Reset();
    CHECK(!IsKeyHeld("LeftMouseButton"));
    SetKeyDown(VK_LBUTTON, true);
    CHECK(IsKeyHeld("LeftMouseButton"));
    CHECK(!IsKeyHeld("RightMouseButton"));
    SetKeyDown(VK_XBUTTON2, true);
    CHECK(IsKeyHeld("ThumbMouseButton2"));
    CHECK(!IsKeyHeld("ThumbMouseButton"));
    SetKeyDown(VK_LCONTROL, true);
    CHECK(IsKeyHeld("Ctrl+LeftMouseButton"));
}

// GetAsyncKeyState reports the physical buttons; the callbacks and the game
// see the logical ones. With the buttons swapped, the physical left button is
// the logical right one.
static void SwappedMouseButtons()
{
    Reset();
    TestDoubles::buttonsSwapped = true;
    SetKeyDown(VK_LBUTTON, true);          // physical left
    CHECK(IsKeyHeld("RightMouseButton"));
    CHECK(!IsKeyHeld("LeftMouseButton"));
    SetKeyDown(VK_LBUTTON, false);
    SetKeyDown(VK_RBUTTON, true);          // physical right
    CHECK(IsKeyHeld("LeftMouseButton"));
    CHECK(!IsKeyHeld("RightMouseButton"));
    SetKeyDown(VK_MBUTTON, true);          // only left and right swap
    CHECK(IsKeyHeld("MiddleMouseButton"));
}

// The key below Escape, whose VK depends on the keyboard layout.
static void TildeFollowsLayout()
{
    Reset();
    const int vk = Hooks::Input::ModKeyToVK(EModKey::Tilde);
    CHECK(vk != 0);
    SetKeyDown(vk, true);
    CHECK(IsKeyHeld("Tilde"));
}

static void UnknownNames()
{
    Reset();
    for (int vk = 1; vk < 256; ++vk)
        SetKeyDown(vk, true);              // everything is down: only the name can say no
    CHECK(!IsKeyHeld(nullptr));
    CHECK(!IsKeyHeld(""));
    CHECK(!IsKeyHeld("NotAKey"));
    CHECK(!IsKeyHeld("Ctrl+NotAKey"));
    CHECK(!IsKeyHeld("+"));
    CHECK(!IsKeyHeld("Ctrl+Shift"));

    // RegisterKeybindByName's parser, kept as it is: a token it does not know
    // is skipped, and a later key replaces an earlier one.
    Reset();
    SetKeyDown('K', true);
    CHECK(IsKeyHeld("Ctlr+K"));            // a misspelt modifier reads as K
    CHECK(IsKeyHeld("W+K"));               // K replaces W; W is not held
    CHECK(!IsKeyHeld("K+W"));              // W replaces K
}

static void NoFocus()
{
    Reset();
    SetKeyDown(VK_F5, true);
    SetKeyDown('K', true);
    SetKeyDown(VK_LSHIFT, true);
    TestDoubles::foreground = kOther;      // the player alt-tabbed out
    CHECK(!IsKeyHeld("F5"));
    CHECK(!IsKeyHeld("Shift+K"));
    TestDoubles::foreground = nullptr;     // nothing has focus (a desktop switch)
    CHECK(!IsKeyHeld("F5"));
    TestDoubles::foreground = kGame;
    CHECK(IsKeyHeld("F5"));
}

static void NullWindow()
{
    Reset();
    SetKeyDown(VK_F5, true);
    TestDoubles::gameWindow = nullptr;     // before the overlay's first Present
    CHECK(!IsKeyHeld("F5"));
    TestDoubles::foreground = nullptr;     // null must not match a null foreground
    CHECK(!IsKeyHeld("F5"));
}

static void AllocatesNothing()
{
    Reset();
    SetKeyDown('K', true);
    SetKeyDown(VK_LSHIFT, true);
    const long before = g_allocations.load();
    bool any = false;
    for (int i = 0; i < 1000; ++i)
        any |= IsKeyHeld("Shift+K") | IsKeyHeld("Ctrl+Alt+F12") | IsKeyHeld("NotAKey");
    CHECK(any);
    CHECK(g_allocations.load() == before);
}

// The keybind callbacks' typing rule: a key pressed while a text field has
// focus is the player typing, so it does not read as held until released.
static void PressedWhileTyping()
{
    Reset();
    CHECK(!IsKeyHeld("P"));                // the first call: the loader watches P from here
    TestDoubles::gameTextFocused = true;   // chat is open
    Press('P');
    CHECK(!IsKeyHeld("P"));
    TestDoubles::gameTextFocused = false;  // chat closes with P still down
    CHECK(!IsKeyHeld("P"));                // still the press that went into chat
    Release('P');
    CHECK(!IsKeyHeld("P"));
    Press('P');
    CHECK(IsKeyHeld("P"));                 // pressed again outside a text field
    Release('P');

    Reset();
    TestDoubles::imguiTextActive = true;   // an input box in an overlay panel
    Press('P');
    CHECK(!IsKeyHeld("P"));
    Release('P');

    Reset();
    CHECK(!IsKeyHeld("Shift+L"));
    SetKeyDown(VK_LSHIFT, true);
    TestDoubles::gameTextFocused = true;
    Press('L');                            // a capital L typed into chat
    CHECK(!IsKeyHeld("Shift+L"));
    CHECK(!IsKeyHeld("L"));
    Release('L');
}

static void HeldBeforeTyping()
{
    Reset();
    CHECK(!IsKeyHeld("W"));
    Press('W');
    TestDoubles::gameTextFocused = true;   // the player clicks into chat, W still down
    CHECK(IsKeyHeld("W"));                 // its press reached the keybinds: still held
    ProcessWindowMessage(WM_KEYDOWN, 'W', 0x40000001);   // Windows repeats a held key
    CHECK(IsKeyHeld("W"));                 // a repeat is not a new press
    Release('W');
    CHECK(!IsKeyHeld("W"));

    Reset();
    CHECK(!IsKeyHeld("P"));
    TestDoubles::gameTextFocused = true;
    Press('P');
    TestDoubles::gameTextFocused = false;
    ProcessWindowMessage(WM_KEYDOWN, 'P', 0x40000001);
    CHECK(!IsKeyHeld("P"));                // still the press that went into chat
    Release('P');
}

// The rebind modal swallows key messages; a key-up it swallows still ends
// the press the typing gate held back.
static void ReleasedDuringCapture()
{
    Reset();
    CHECK(!IsKeyHeld("K"));
    TestDoubles::gameTextFocused = true;
    Press('K');
    CHECK(!IsKeyHeld("K"));
    TestDoubles::gameTextFocused = false;
    Hooks::Input::NoteKeybindCaptureFrame();
    Release('K');
    Press('K');                            // the press the modal reads, no gate
    CHECK(IsKeyHeld("K"));
    Release('K');
    Hooks::Input::EndKeybindCapture();
}

static void TypingExemptions()
{
    Reset();
    TestDoubles::gameTextFocused = true;
    CHECK(!IsKeyHeld("Escape"));
    Press(VK_ESCAPE);
    CHECK(IsKeyHeld("Escape"));            // Escape still closes a window from a text field
    Release(VK_ESCAPE);

    Hooks::Input::SetTypingExempt(EModKey::F8, true);
    CHECK(!IsKeyHeld("F8"));
    Press(VK_F8);
    CHECK(IsKeyHeld("F8"));
    Release(VK_F8);
    Hooks::Input::SetTypingExempt(EModKey::F8, false);
    Press(VK_F8);
    CHECK(!IsKeyHeld("F8"));
    Release(VK_F8);

    CHECK(!IsKeyHeld("MiddleMouseButton"));
    SetKeyDown(VK_MBUTTON, true);
    ProcessWindowMessage(WM_MBUTTONDOWN, MK_MBUTTON, 0);
    CHECK(IsKeyHeld("MiddleMouseButton")); // mouse buttons are never typing
    SetKeyDown(VK_MBUTTON, false);
    ProcessWindowMessage(WM_MBUTTONUP, 0, 0);
}

static std::atomic<int> g_jPressed{ 0 };
static void OnJ(EModKey, EModKeyEvent) { ++g_jPressed; }

// A key with a keybind: the poll gives the callback's answer, its first call
// included, and the callback still skips the press as before.
static void KeybindAndPollAgree()
{
    Reset();
    Hooks::Input::RegisterKeybind(EModKey::J, EModKeyEvent::Pressed, OnJ);
    TestDoubles::gameTextFocused = true;
    Press('J');
    CHECK(g_jPressed.load() == 0);
    CHECK(!IsKeyHeld("J"));
    Release('J');
    TestDoubles::gameTextFocused = false;
    Press('J');
    CHECK(g_jPressed.load() == 1);
    CHECK(IsKeyHeld("J"));
    Release('J');
    Hooks::Input::UnregisterKeybind(EModKey::J, EModKeyEvent::Pressed, OnJ);
}

// No keybind and no poll on a key: its press skips the game's text-focus
// scan, as it always has, so the loader has nothing on it for the first poll.
static void UnwatchedKeySkipsTheScan()
{
    Reset();
    TestDoubles::gameTextFocused = true;
    const long before = TestDoubles::gameTextChecks.load();
    Press('Q');
    CHECK(TestDoubles::gameTextChecks.load() == before);
    CHECK(IsKeyHeld("Q"));                 // pressed before the loader watched Q
    Release('Q');
    Press('Q');
    CHECK(TestDoubles::gameTextChecks.load() == before + 1);
    CHECK(!IsKeyHeld("Q"));
    Release('Q');
}

// Called from several threads at once while another moves the focus: every
// answer is one a single-threaded call could give, and nothing faults.
static void AnyThread()
{
    Reset();
    SetKeyDown('K', true);
    SetKeyDown(VK_LSHIFT, true);
    std::atomic<bool> stop{ false };
    std::atomic<long> held{ 0 }, notHeld{ 0 }, wrong{ 0 };
    std::thread focus([&] {
        for (int i = 0; i < 20000; ++i)
            TestDoubles::foreground = (i & 1) ? kOther : kGame;
        TestDoubles::foreground = kGame;
        stop = true;
    });
    std::thread readers[4];
    for (auto& t : readers)
        t = std::thread([&] {
            // At least one pass, so a reader scheduled after the focus thread
            // has finished still answers once.
            do
            {
                if (IsKeyHeld("Shift+K")) ++held; else ++notHeld;
                if (IsKeyHeld("Ctrl+K")) ++wrong;      // Ctrl is never held
            } while (!stop.load());
        });
    focus.join();
    for (auto& t : readers)
        t.join();
    CHECK(wrong.load() == 0);
    CHECK(held.load() + notHeld.load() > 0);
    CHECK(IsKeyHeld("Shift+K"));                       // settled back on the game window
}

// ---------------------------------------------------------------------------
// IsGameThread (GameThreadDispatch: the thread that calls Drain each tick)
// ---------------------------------------------------------------------------

// Must run first: it checks the state before any tick.
static void GameThreadBeforeFirstTick()
{
    CHECK(!GameThreadDispatch::HasTicked());
    CHECK(!GameThreadDispatch::IsGameThread());       // the thread that will tick included
    bool other = true;
    std::thread([&] { other = GameThreadDispatch::IsGameThread(); }).join();
    CHECK(!other);
}

static void GameThreadAfterTick()
{
    // A thread that stands in for the game thread: it ticks (Drain) and stays
    // alive, so its id cannot be reused by another thread mid-test.
    std::atomic<int> phase{ 0 };
    bool onTickThread = false, inTask = false;
    std::thread game([&] {
        GameThreadDispatch::PostVoid([&] { inTask = GameThreadDispatch::IsGameThread(); });
        GameThreadDispatch::Drain();
        onTickThread = GameThreadDispatch::IsGameThread();
        phase = 1;
        while (phase.load() != 2)
            Sleep(1);
    });
    while (phase.load() != 1)
        Sleep(1);

    CHECK(GameThreadDispatch::HasTicked());
    CHECK(onTickThread);
    CHECK(inTask);                                     // a posted task runs on the game thread
    CHECK(!GameThreadDispatch::IsGameThread());       // this thread did not tick
    bool worker = true;
    std::thread([&] { worker = GameThreadDispatch::IsGameThread(); }).join();
    CHECK(!worker);

    phase = 2;
    game.join();

    // Whichever thread ticks last is the game thread.
    GameThreadDispatch::Drain();
    CHECK(GameThreadDispatch::IsGameThread());
}

// A plugin being unloaded: ForgetModule drops every keybind whose callback is
// in its module, from all three lists, and leaves the rest.
static std::atomic<int> g_kPressed{ 0 };
static void OnK(EModKey, EModKeyEvent) { ++g_kPressed; }
static void OnKCombo(EModKey, EModKeyModifiers, EModKeyEvent) { ++g_kPressed; }

static void ForgetModuleDropsItsKeybinds()
{
    Reset();
    Hooks::Input::RegisterKeybind(EModKey::K, EModKeyEvent::Pressed, OnK);
    Hooks::Input::RegisterKeybindByName("Ctrl+K", EModKeyEvent::Pressed, OnK);
    Hooks::Input::RegisterKeybindCombo(EModKey::K, EModKeyMod_None, EModKeyEvent::Pressed, OnKCombo);
    Press('K');
    Release('K');
    CHECK(g_kPressed.load() >= 1);

    // Another module's ForgetModule leaves them.
    Hooks::Input::ForgetModule(GetModuleHandleW(L"kernel32.dll"));
    const int before = g_kPressed.load();
    Press('K');
    Release('K');
    CHECK(g_kPressed.load() > before);

    Hooks::Input::ForgetModule(GetModuleHandleW(nullptr));
    const int after = g_kPressed.load();
    Press('K');
    Release('K');
    CHECK(g_kPressed.load() == after);
    SetKeyDown(VK_CONTROL, true);
    Press('K');
    Release('K');
    SetKeyDown(VK_CONTROL, false);
    CHECK(g_kPressed.load() == after);
}

// UpdateKeybindByName moves a plugin's registrations only when they are one
// key's (one callback): the loader cannot tell which of two same-combo keys
// of a plugin was changed.
// PluginA is this executable (its callbacks are here); PluginB is kernel32, so
// a kernel32 function stands in for its callback.
static std::atomic<int> g_aHits{ 0 };
static std::atomic<int> g_a2Hits{ 0 };   // makes OnPluginA2 differ, so the linker keeps both
static void OnPluginA1(EModKey, EModKeyEvent) { ++g_aHits; }
static void OnPluginA2(EModKey, EModKeyEvent) { ++g_aHits; ++g_a2Hits; }

static PluginKeybindCallback PluginBCallback()
{
    return reinterpret_cast<PluginKeybindCallback>(
        GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetCurrentThreadId"));
}

static int Tap(int vk)
{
    const int before = g_aHits.load();
    Press(vk);
    Release(vk);
    return g_aHits.load() - before;
}

static void UpdateByNameOneMatchMoves()
{
    Reset();
    Hooks::Input::RegisterKeybindByName("T", EModKeyEvent::Pressed, OnPluginA1);
    const int warned = TestDoubles::warnCount.load();
    CHECK(Hooks::Input::UpdateKeybindByName("PluginA", "T", "G") == Hooks::Input::KeybindUpdate::Moved);
    CHECK(Tap('T') == 0);
    CHECK(Tap('G') == 1);
    CHECK(TestDoubles::warnCount.load() == warned);
    // Nothing left on T: a second call finds no match, and says so quietly.
    CHECK(Hooks::Input::UpdateKeybindByName("PluginA", "T", "H") == Hooks::Input::KeybindUpdate::NoMatch);
    CHECK(TestDoubles::warnCount.load() == warned);
    Hooks::Input::ForgetModule(GetModuleHandleW(nullptr));
}

static void UpdateByNameOneCallbackPressAndRelease()
{
    Reset();
    // One setting registered for press and for release is one key: both move.
    Hooks::Input::RegisterKeybindByName("T", EModKeyEvent::Pressed, OnPluginA1);
    Hooks::Input::RegisterKeybindByName("T", EModKeyEvent::Released, OnPluginA1);
    const int warned = TestDoubles::warnCount.load();
    CHECK(Hooks::Input::UpdateKeybindByName("PluginA", "T", "G") == Hooks::Input::KeybindUpdate::Moved);
    CHECK(TestDoubles::warnCount.load() == warned);
    CHECK(Tap('T') == 0);
    CHECK(Tap('G') == 2);
    Hooks::Input::ForgetModule(GetModuleHandleW(nullptr));
}

static void UpdateByNameTwoMatchesMoveNone()
{
    Reset();
    Hooks::Input::RegisterKeybindByName("T", EModKeyEvent::Pressed, OnPluginA1);
    Hooks::Input::RegisterKeybindByName("T", EModKeyEvent::Pressed, OnPluginA2);
    const int warned = TestDoubles::warnCount.load();
    CHECK(Hooks::Input::UpdateKeybindByName("PluginA", "T", "G") == Hooks::Input::KeybindUpdate::Ambiguous);
    CHECK(TestDoubles::warnCount.load() == warned + 1);
    CHECK(Tap('G') == 0);
    CHECK(Tap('T') == 2);
    Hooks::Input::ForgetModule(GetModuleHandleW(nullptr));
}

static void UpdateByNameLeavesOtherPlugins()
{
    Reset();
    Hooks::Input::RegisterKeybindByName("T", EModKeyEvent::Pressed, OnPluginA1);
    Hooks::Input::RegisterKeybindByName("T", EModKeyEvent::Pressed, PluginBCallback());
    const int warned = TestDoubles::warnCount.load();
    CHECK(Hooks::Input::UpdateKeybindByName("PluginA", "T", "G") == Hooks::Input::KeybindUpdate::Moved);
    // PluginB's registration is not a match, so PluginA still moves alone.
    CHECK(TestDoubles::warnCount.load() == warned);
    CHECK(Tap('T') == 0);
    CHECK(Tap('G') == 1);
    // PluginB's stays on T: moving PluginB now finds exactly its own one.
    CHECK(Hooks::Input::UpdateKeybindByName("PluginB", "T", "H") == Hooks::Input::KeybindUpdate::Moved);
    CHECK(TestDoubles::warnCount.load() == warned);
    Hooks::Input::ForgetModule(GetModuleHandleW(nullptr));
    Hooks::Input::ForgetModule(GetModuleHandleW(L"kernel32.dll"));
}

// ForgetModule on the real queue: an unloading plugin's posted tasks never
// run, whether still queued or later in the batch Drain is running (RELOAD and
// UNLOAD run as a task, so the plugin's own tasks can sit right behind them).
// This executable is plugin A, kernel32 plugin B.
static void ForgetModuleDropsItsGameThreadTasks()
{
    const HMODULE a = GetModuleHandleW(nullptr);
    const HMODULE b = GetModuleHandleW(L"kernel32.dll");
    int ranA = 0, ranB = 0, ranLoader = 0;

    // Still queued.
    GameThreadDispatch::PostVoid([&] { ++ranA; }, a);
    GameThreadDispatch::PostVoid([&] { ++ranB; }, b);
    GameThreadDispatch::PostVoid([&] { ++ranLoader; });
    GameThreadDispatch::ForgetModule(a);
    GameThreadDispatch::ForgetModule(nullptr);   // the loader's own tasks are never dropped
    GameThreadDispatch::Drain();
    CHECK(ranA == 0);
    CHECK(ranB == 1);
    CHECK(ranLoader == 1);

    // Behind the unload, in the same batch.
    ranA = ranB = ranLoader = 0;
    GameThreadDispatch::PostVoid([&] { ++ranA; }, a);
    GameThreadDispatch::PostVoid([&] { GameThreadDispatch::ForgetModule(a); ++ranLoader; });
    GameThreadDispatch::PostVoid([&] { ++ranA; }, a);
    GameThreadDispatch::PostVoid([&] { ++ranB; }, b);
    GameThreadDispatch::PostVoid([&] { ++ranA; }, a);
    GameThreadDispatch::Drain();
    CHECK(ranA == 1);          // only the one ahead of the unload
    CHECK(ranB == 1);
    CHECK(ranLoader == 1);

    // Nothing is left over for the next tick, and A posts again once reloaded.
    GameThreadDispatch::Drain();
    CHECK(ranA == 1 && ranB == 1);
    GameThreadDispatch::PostVoid([&] { ++ranA; }, a);
    GameThreadDispatch::Drain();
    CHECK(ranA == 2);
}

// ---------------------------------------------------------------------------
// UI state (v74): the registry behind GetUIState and RegisterOnUIStateChanged.
// ui_state.cpp is the loader's own file; Publish stands in for the tick.
// ---------------------------------------------------------------------------

struct UICall { uint64_t oldState, newState; int tag; };
static std::vector<UICall> g_uiCalls;

static void OnUI(uint64_t oldState, uint64_t newState, void* userData)
{
    g_uiCalls.push_back({ oldState, newState, static_cast<int>(reinterpret_cast<intptr_t>(userData)) });
}

static void* Tag(int n) { return reinterpret_cast<void*>(static_cast<intptr_t>(n)); }

// Unregisters the tags the UI tests use and clears the state.
static void ResetUI()
{
    for (int n = 0; n < 4; ++n)
        UIState::Unregister(&OnUI, Tag(n));
    UIState::Publish(0);
    g_uiCalls.clear();
}

static void UIStateMaskAndOncePerChange()
{
    ResetUI();
    UIState::Register(PLUGIN_UI_MAP, &OnUI, Tag(1));

    // A bit outside the mask changes: not called.
    UIState::Publish(PLUGIN_UI_IN_GAMEPLAY | PLUGIN_UI_CURSOR_UP);
    CHECK(g_uiCalls.empty());

    // The map opens: called once, with the whole state either side.
    const uint64_t mapOpen = PLUGIN_UI_IN_GAMEPLAY | PLUGIN_UI_CURSOR_UP | PLUGIN_UI_ANY_MENU | PLUGIN_UI_MAP;
    UIState::Publish(mapOpen);
    UIState::Publish(mapOpen);
    UIState::Publish(mapOpen);
    CHECK(g_uiCalls.size() == 1);
    CHECK(g_uiCalls[0].oldState == (PLUGIN_UI_IN_GAMEPLAY | PLUGIN_UI_CURSOR_UP));
    CHECK(g_uiCalls[0].newState == mapOpen);
    // A query reports only the bits kept all the time.
    CHECK(UIState::Get() == (PLUGIN_UI_IN_GAMEPLAY | PLUGIN_UI_CURSOR_UP));

    // It closes: called once more.
    UIState::Publish(PLUGIN_UI_IN_GAMEPLAY);
    CHECK(g_uiCalls.size() == 2);
    CHECK(g_uiCalls[1].oldState == mapOpen);
    ResetUI();
}

static void UIStateFirstComparisonIsAgainstZero()
{
    ResetUI();
    UIState::Publish(PLUGIN_UI_IN_GAMEPLAY);

    // Registered while already in gameplay: the next tick reports it.
    UIState::Register(PLUGIN_UI_IN_GAMEPLAY, &OnUI, Tag(1));
    UIState::Publish(PLUGIN_UI_IN_GAMEPLAY);
    CHECK(g_uiCalls.size() == 1);
    CHECK(g_uiCalls[0].oldState == 0);
    CHECK(g_uiCalls[0].newState == PLUGIN_UI_IN_GAMEPLAY);

    // A bit the mask leaves out is never reported, even the first time.
    UIState::Register(PLUGIN_UI_PAUSE_MENU, &OnUI, Tag(2));
    UIState::Publish(PLUGIN_UI_IN_GAMEPLAY);
    CHECK(g_uiCalls.size() == 1);
    ResetUI();
}

static void UIStateDuplicateIgnored()
{
    ResetUI();
    UIState::Register(~0ull, &OnUI, Tag(1));
    UIState::Register(~0ull, &OnUI, Tag(1));
    UIState::Publish(PLUGIN_UI_PAUSE_MENU);
    CHECK(g_uiCalls.size() == 1);

    // The same callback with other userData is its own registration.
    UIState::Register(~0ull, &OnUI, Tag(2));
    UIState::Publish(PLUGIN_UI_CURSOR_UP);
    CHECK(g_uiCalls.size() == 3);
    ResetUI();
}

static void OnUIUnregistersBoth(uint64_t oldState, uint64_t newState, void* userData)
{
    OnUI(oldState, newState, userData);
    UIState::Unregister(&OnUIUnregistersBoth, Tag(1));
    UIState::Unregister(&OnUI, Tag(2));
}

static void UIStateUnregisterInsideCallback()
{
    ResetUI();
    UIState::Register(~0ull, &OnUIUnregistersBoth, Tag(1));
    UIState::Register(~0ull, &OnUI, Tag(2));

    // The first callback removes itself and the second: the second is not
    // called this tick, and neither is called again.
    UIState::Publish(PLUGIN_UI_CURSOR_UP);
    CHECK(g_uiCalls.size() == 1);
    CHECK(g_uiCalls[0].tag == 1);
    UIState::Publish(0);
    CHECK(g_uiCalls.size() == 1);
    ResetUI();
}

static void UIStateForgetModule()
{
    ResetUI();
    UIState::Register(~0ull, &OnUI, Tag(1));

    // Another module's unload leaves it.
    UIState::ForgetModule(GetModuleHandleW(L"kernel32.dll"));
    UIState::Publish(PLUGIN_UI_IN_GAMEPLAY);
    CHECK(g_uiCalls.size() == 1);

    // Its own module's unload drops it.
    UIState::ForgetModule(GetModuleHandleW(nullptr));
    UIState::Publish(0);
    CHECK(g_uiCalls.size() == 1);
    ResetUI();
}

// The layout check found a class the menu-layer read uses changed.
static void UIStateMenuReadDisabled()
{
    ResetUI();
    UIState::Register(PLUGIN_UI_MAP, &OnUI, Tag(1));
    CHECK(UIState::MenuReadWanted());
    UIState::DisableMenuRead();
    CHECK(!UIState::MenuReadWanted());
    UIState::Register(PLUGIN_UI_INVENTORY, &OnUI, Tag(2));
    CHECK(!UIState::MenuReadWanted());
    ResetUI();
}

static void UIStateMenuReadDemand()
{
    ResetUI();
    CHECK(!UIState::MenuReadWanted());

    // A query does not start it, and never sees a menu bit.
    UIState::Publish(PLUGIN_UI_IN_GAMEPLAY | PLUGIN_UI_ANY_MENU | PLUGIN_UI_MAP);
    CHECK(UIState::Get() == PLUGIN_UI_IN_GAMEPLAY);
    CHECK(!UIState::MenuReadWanted());

    // A registration keeps it running for as long as it lasts.
    UIState::Register(PLUGIN_UI_MAP, &OnUI, Tag(1));
    CHECK(UIState::MenuReadWanted());
    UIState::Unregister(&OnUI, Tag(1));
    CHECK(!UIState::MenuReadWanted());

    // One for the cheap bits only does not start it.
    UIState::Register(PLUGIN_UI_CURSOR_UP | PLUGIN_UI_PAUSE_MENU, &OnUI, Tag(2));
    CHECK(!UIState::MenuReadWanted());
    ResetUI();
}

static void UIStateBuildMenuOpen()
{
    // Open: active widget, the game's cursor flag up.
    CHECK(UIState::BuildMenuOpen(true, true));
    // Placing a building: the widget stays active, the flag is off.
    CHECK(!UIState::BuildMenuOpen(true, false));
    // Closing: no longer active.
    CHECK(!UIState::BuildMenuOpen(false, true));
    CHECK(!UIState::BuildMenuOpen(false, false));
}

static void UIStateMenuBits()
{
    using UIState::MenuBits;
    using UIState::MenuKind;
    const uint64_t any = PLUGIN_UI_ANY_MENU;

    // Nothing on the layer: no bit.
    CHECK(MenuBits(0, nullptr, 0) == 0);

    // A screen on the layer sets ANY_MENU and its own bit. The widget list
    // keeps a closing screen until its transition has ended, so the same
    // list gives the same bits for the whole close animation.
    const MenuKind map[] = { MenuKind::Map };
    CHECK(MenuBits(1, map, 1) == (any | PLUGIN_UI_MAP));
    const MenuKind inventory[] = { MenuKind::Inventory };
    CHECK(MenuBits(1, inventory, 1) == (any | PLUGIN_UI_INVENTORY));
    const MenuKind build[] = { MenuKind::BuildMenu };
    CHECK(MenuBits(1, build, 1) == (any | PLUGIN_UI_BUILD_MENU));
    const MenuKind station[] = { MenuKind::StationMenu };
    CHECK(MenuBits(1, station, 1) == (any | PLUGIN_UI_STATION_MENU));

    // A screen without a bit of its own is ANY_MENU alone.
    const MenuKind other[] = { MenuKind::Other };
    CHECK(MenuBits(1, other, 1) == any);

    // A map closing under a pause menu: both stay on the layer, so the map
    // bit stays set until the map is gone.
    const MenuKind both[] = { MenuKind::Map, MenuKind::Other };
    CHECK(MenuBits(2, both, 2) == (any | PLUGIN_UI_MAP));
    const MenuKind gone[] = { MenuKind::Other };
    CHECK(MenuBits(1, gone, 1) == any);

    // A list longer than the kinds given is still not empty.
    CHECK(MenuBits(20, other, 1) == any);

    // Every bit it can set is one the menu read is gated on.
    CHECK((MenuBits(2, both, 2) & ~UIState::kMenuBits) == 0);

    // The state a callback sees: the map opens, closes under a pause menu,
    // and is gone. Only the changes of a bit in the mask are reported.
    ResetUI();
    UIState::Register(PLUGIN_UI_MAP, &OnUI, Tag(1));
    UIState::Publish(PLUGIN_UI_IN_GAMEPLAY);
    CHECK(g_uiCalls.empty());
    UIState::Publish(PLUGIN_UI_IN_GAMEPLAY | MenuBits(1, map, 1));
    CHECK(g_uiCalls.size() == 1);
    UIState::Publish(PLUGIN_UI_IN_GAMEPLAY | MenuBits(2, both, 2));
    CHECK(g_uiCalls.size() == 1);
    UIState::Publish(PLUGIN_UI_IN_GAMEPLAY | MenuBits(1, gone, 1));
    CHECK(g_uiCalls.size() == 2);
    ResetUI();
}

static void OnUIThrows(uint64_t, uint64_t, void*)
{
    throw 1;
}

static void UIStateThrowingCallback()
{
    ResetUI();
    UIState::Register(~0ull, &OnUIThrows, Tag(1));
    UIState::Register(~0ull, &OnUI, Tag(2));

    // The next one is still called, this tick and the next.
    UIState::Publish(PLUGIN_UI_IN_GAMEPLAY);
    CHECK(g_uiCalls.size() == 1);
    UIState::Publish(0);
    CHECK(g_uiCalls.size() == 2);
    UIState::Unregister(&OnUIThrows, Tag(1));
    ResetUI();
}

// Who owns the input: a plugin's panel or capture token is exclusive only
// outside the cursor screens; the loader's own windows always are.
static void ExclusiveCapture()
{
    using InputArbitration::IsExclusive;
    // IsExclusive(loaderWindowOpen, pluginCaptures, cursorScreenUp)
    CHECK(!IsExclusive(false, false, false));
    CHECK(!IsExclusive(false, false, true));

    // Gameplay, no cursor: a panel or token captures as before.
    CHECK(IsExclusive(false, true, false));

    // The Escape menu or another cursor screen: the game's menu stays usable.
    CHECK(!IsExclusive(false, true, true));

    // F2 window, console and the rest stay exclusive on every screen.
    CHECK(IsExclusive(true, false, false));
    CHECK(IsExclusive(true, false, true));
    CHECK(IsExclusive(true, true, true));
}

// Which widgets are click-through while a cursor screen shares the mouse: a
// widget that takes the mouse only where uncovered follows the menu's hover.
static void WidgetClickThrough()
{
    using InputArbitration::WidgetIsClickThrough;
    // WidgetIsClickThrough(mouseShared, takesMouseAlways, takesMouseWhereUncovered, menuWidgetUnderCursor)

    // A plain widget is click-through over a cursor screen, hover or not.
    CHECK(WidgetIsClickThrough(true, false, false, false));
    CHECK(WidgetIsClickThrough(true, false, false, true));

    // The always-on opt-in takes the mouse everywhere.
    CHECK(!WidgetIsClickThrough(true, true, false, false));
    CHECK(!WidgetIsClickThrough(true, true, false, true));

    // The where-uncovered opt-in takes it only where no menu widget is hovered.
    CHECK(!WidgetIsClickThrough(true, false, true, false));
    CHECK(WidgetIsClickThrough(true, false, true, true));

    // With both opt-ins the always-on one wins.
    CHECK(!WidgetIsClickThrough(true, true, true, false));
    CHECK(!WidgetIsClickThrough(true, true, true, true));

    // Mouse not shared (exclusive capture, or no cursor screen): never
    // click-through here, whatever the flags and the hover.
    for (int bits = 0; bits < 8; ++bits)
    {
        const bool always = (bits & 1) != 0, uncovered = (bits & 2) != 0, hovered = (bits & 4) != 0;
        CHECK(!WidgetIsClickThrough(false, always, uncovered, hovered));
    }
}

// Keyboard in the shared modes: a text field owns the keys, and otherwise only a
// passthrough token's navigation claim does.
static void SharedKeyboard()
{
    using InputArbitration::SharedKeyboardGoesToImGui;
    // SharedKeyboardGoesToImGui(cooperative, wantCaptureKeyboard, wantTextInput)

    // Typing in a plugin's search box never reaches the game.
    CHECK(SharedKeyboardGoesToImGui(false, false, true));
    CHECK(SharedKeyboardGoesToImGui(false, true, true));
    CHECK(SharedKeyboardGoesToImGui(true, false, true));

    // No text field: the game keeps Escape, E and the rest.
    CHECK(!SharedKeyboardGoesToImGui(false, false, false));
    CHECK(!SharedKeyboardGoesToImGui(false, true, false));

    // Cooperative mode also keeps the keys ImGui claims for navigation.
    CHECK(SharedKeyboardGoesToImGui(true, true, false));
    CHECK(!SharedKeyboardGoesToImGui(true, false, false));
}

// A release for a press the game saw reaches it even if capture started in
// between; a release for a press it never saw stays kept.
static void ReleasePassthrough()
{
    using InputArbitration::PressesSeenByGame;
    using InputArbitration::ShouldKeepFromGame;
    // ShouldKeepFromGame(arbitrationKeeps, releaseOfSeenPress)
    CHECK(!ShouldKeepFromGame(false, false));
    CHECK(!ShouldKeepFromGame(false, true));
    CHECK(ShouldKeepFromGame(true, false));
    CHECK(!ShouldKeepFromGame(true, true));

    constexpr uint32_t kEscape = 0x1B;
    constexpr uint32_t kTab    = 0x09;
    PressesSeenByGame seen;

    // Shared mode: Escape goes down and reaches the game. The tick then flips to
    // exclusive, and the key-up is still handed over.
    seen.Pressed(kEscape);
    CHECK(!ShouldKeepFromGame(true, seen.TakeRelease(kEscape)));

    // Exclusive from the start: the press never reached the game, so its
    // key-up stays kept.
    CHECK(ShouldKeepFromGame(true, seen.TakeRelease(kTab)));

    // A release is handed over once; a second one is kept again.
    CHECK(ShouldKeepFromGame(true, seen.TakeRelease(kEscape)));

    // Auto-repeat records the press once.
    seen.Pressed(kEscape);
    seen.Pressed(kEscape);
    CHECK(seen.TakeRelease(kEscape));
    CHECK(!seen.TakeRelease(kEscape));

    // Keys are tracked independently.
    seen.Pressed(kEscape);
    seen.Pressed(kTab);
    CHECK(seen.TakeRelease(kTab));
    CHECK(seen.TakeRelease(kEscape));
}

// A focused text field keeps the keys it owns from the game, as before: only
// a release of a press the game saw is exempt, and typing never reaches it.
static void ReleasePassthroughTextField()
{
    using InputArbitration::PressesSeenByGame;
    using InputArbitration::SharedKeyboardGoesToImGui;
    using InputArbitration::ShouldKeepFromGame;
    PressesSeenByGame seen;

    // Typing: the text field has focus, the press is kept, so is the release.
    const bool typing = SharedKeyboardGoesToImGui(false, true, true);
    CHECK(ShouldKeepFromGame(typing, seen.TakeRelease('A')));

    // A key held down before the field took focus gets its release, so the
    // game does not keep it held.
    seen.Pressed('W');
    CHECK(!ShouldKeepFromGame(typing, seen.TakeRelease('W')));
}

// ---------------------------------------------------------------------------
// The InputKey hook's key lookup: the event's own FName text, never the keys held
// ---------------------------------------------------------------------------

using Hooks::Input::NameToModKey;
using Hooks::Input::SampleCurrentModifiers;
using Hooks::Input::SetComboBlocking;
using Hooks::Input::ShouldBlock;

// What the hook decides for a Pressed event whose FName reads `name`: the key
// the name stands for, then the blocking map under the modifiers held now.
static bool InputKeyBlocked(const char* name)
{
    return ShouldBlock(NameToModKey(name), SampleCurrentModifiers());
}

static void BlockedKeysForTest(bool on)
{
    SetComboBlocking("Test|Controls|Slow", "LeftControl", on);
    SetComboBlocking("Test|Controls|Toggle", "F10", on);
}

// A key's UE name finds that key whatever else is down, and every key the
// registry names finds itself.
static void KeyNameResolvesToItself()
{
    Reset();
    SetKeyDown(VK_LCONTROL, true);
    SetKeyDown(VK_F10, true);
    CHECK(NameToModKey("F5") == EModKey::F5);
    CHECK(NameToModKey("LeftControl") == EModKey::LeftControl);
    CHECK(NameToModKey("LeftMouseButton") == EModKey::LeftMouseButton);
    CHECK(NameToModKey("Tilde") == EModKey::Tilde);
    CHECK(NameToModKey("SpaceBar") == EModKey::SpaceBar);

    int named = 0;
    for (uint32_t i = 0; i < static_cast<uint32_t>(EModKey::Unknown); ++i)
    {
        const EModKey key = static_cast<EModKey>(i);
        const char* name = Hooks::Input::ModKeyToName(key);
        if (!name) continue;
        ++named;
        CHECK(NameToModKey(name) == key);
    }
    CHECK(named > 90);
}

// A wheel notch, a gamepad button or axis has no mod key, with a registered key
// held or not, and a blocked key's entry never reaches it.
static void NamesWithoutAModKey()
{
    Reset();
    BlockedKeysForTest(true);
    const char* names[] = { "MouseScrollUp", "MouseScrollDown", "MouseWheelAxis", "MouseX", "MouseY",
                            "Gamepad_FaceButton_Bottom", "Gamepad_LeftTriggerAxis", "None", "" };
    for (int held = 0; held < 2; ++held)
    {
        SetKeyDown(VK_LCONTROL, held != 0);
        for (const char* name : names)
        {
            CHECK(NameToModKey(name) == EModKey::Unknown);
            CHECK(!InputKeyBlocked(name));
        }
    }
    BlockedKeysForTest(false);
}

// The wheel went dead when its first notch was read as LeftControl: with Ctrl
// let go, a plain notch matched the plain "LeftControl" blocking entry.
static void WheelWithBlockedControl()
{
    Reset();
    BlockedKeysForTest(true);
    SetKeyDown(VK_LCONTROL, true);
    CHECK(!InputKeyBlocked("MouseScrollUp"));
    SetKeyDown(VK_LCONTROL, false);
    CHECK(!InputKeyBlocked("MouseScrollUp"));
    CHECK(!InputKeyBlocked("MouseScrollDown"));
    CHECK(InputKeyBlocked("F10"));         // a blocking key still blocks
    BlockedKeysForTest(false);
    CHECK(!InputKeyBlocked("F10"));
}

// Holding one blocked key and pressing another blocks only the blocked one,
// each way round.
static void BlockedKeyHeldOtherPressed()
{
    Reset();
    BlockedKeysForTest(true);
    SetKeyDown(VK_F10, true);
    CHECK(!InputKeyBlocked("K"));
    CHECK(!InputKeyBlocked("LeftMouseButton"));
    CHECK(!InputKeyBlocked("F5"));
    CHECK(InputKeyBlocked("F10"));
    SetKeyDown(VK_F10, false);

    SetKeyDown('K', true);
    CHECK(InputKeyBlocked("F10"));         // blocked whatever else is held
    SetKeyDown('K', false);
    BlockedKeysForTest(false);
}

// A combo blocks only under its own modifiers; non-blocking keys are untouched.
static void BlockingComboModifiers()
{
    Reset();
    SetComboBlocking("Test|Controls|Save", "Ctrl+S", true);
    CHECK(!InputKeyBlocked("S"));
    SetKeyDown(VK_LCONTROL, true);
    CHECK(InputKeyBlocked("S"));
    CHECK(!InputKeyBlocked("D"));
    SetKeyDown(VK_LSHIFT, true);
    CHECK(!InputKeyBlocked("S"));          // Ctrl+Shift+S is another combo
    SetComboBlocking("Test|Controls|Save", "Ctrl+S", false);
    SetKeyDown(VK_LSHIFT, false);
    CHECK(!InputKeyBlocked("S"));
}

// A plugin's blocking goes when it unloads, and only its own: a combo another
// plugin also blocks stays blocked, and a plugin whose name starts with the
// same letters is not touched.
static void ForgetPluginBlockingDropsItsOwners()
{
    Reset();
    char blocked[256];
    SetComboBlocking("Drone|Controls|Slow Key", "LeftControl", true);
    SetComboBlocking("Drone|Controls|Toggle", "F10", true);
    SetComboBlocking("Cheats|Controls|Toggle", "F10", true);
    SetComboBlocking("DroneExtras|Controls|Boost", "F9", true);
    CHECK(ShouldBlock(EModKey::LeftControl, EModKeyMod_None));

    Hooks::Input::ForgetPluginBlocking("Drone");
    CHECK(!ShouldBlock(EModKey::LeftControl, EModKeyMod_None));    // only Drone asked for it
    CHECK(ShouldBlock(EModKey::F10, EModKeyMod_None));             // Cheats still does
    CHECK(ShouldBlock(EModKey::F9, EModKeyMod_None));              // DroneExtras is another plugin

    Hooks::Input::ForgetPluginBlocking("Drone");                   // nothing left: harmless
    Hooks::Input::ForgetPluginBlocking("");
    Hooks::Input::ForgetPluginBlocking(nullptr);
    CHECK(ShouldBlock(EModKey::F10, EModKeyMod_None));

    Hooks::Input::ForgetPluginBlocking("Cheats");
    Hooks::Input::ForgetPluginBlocking("DroneExtras");
    int blockingCount = -1;
    Hooks::Input::GetRegistrationCounts(nullptr, nullptr, nullptr, &blockingCount);
    CHECK(blockingCount == 0);                                     // emptied combos are erased
    Hooks::Input::GetBlockedCombos(blocked, sizeof(blocked));
    CHECK(blocked[0] == '\0');
}

// ---------------------------------------------------------------------------
// A plugin the joined server denies as a whole
// ---------------------------------------------------------------------------
static std::atomic<int> g_gatePressed{ 0 };
static std::atomic<int> g_gateReleased{ 0 };
static void OnGate(EModKey, EModKeyEvent event)
{
    ++(event == EModKeyEvent::Pressed ? g_gatePressed : g_gateReleased);
}
static void OnGateCombo(EModKey key, EModKeyModifiers, EModKeyEvent event) { OnGate(key, event); }

static void ResetGate()
{
    Reset();
    g_gatePressed = 0;
    g_gateReleased = 0;
}

static void DeniedPluginHearsReleasesOnly()
{
    ResetGate();
    const HMODULE self = GetModuleHandleW(nullptr);
    PluginGuard::Track(self, "A");
    for (const EModKeyEvent event : { EModKeyEvent::Pressed, EModKeyEvent::Released })
    {
        Hooks::Input::RegisterKeybind(EModKey::K, event, OnGate);
        Hooks::Input::RegisterKeybindByName("K", event, OnGate);
        Hooks::Input::RegisterKeybindCombo(EModKey::K, EModKeyMod_None, event, OnGateCombo);
    }

    Press('K');
    Release('K');
    const int each = g_gatePressed.load();
    CHECK(each == 3);
    CHECK(g_gateReleased.load() == each);

    // The deny arrives while the key is held: the release still comes.
    ResetGate();
    Press('K');
    const std::vector<HMODULE> newly = PluginGuard::SetDenied({ "a" });    // case is ignored
    CHECK(newly.size() == 1 && newly[0] == self);
    CHECK(PluginGuard::SetDenied({ "A" }).empty());                        // already denied
    Release('K');
    CHECK(g_gatePressed.load() == each);
    CHECK(g_gateReleased.load() == each);

    ResetGate();
    Press('K');
    Release('K');
    CHECK(g_gatePressed.load() == 0);
    CHECK(g_gateReleased.load() == each);

    ResetGate();
    CHECK(PluginGuard::SetDenied({}).empty());
    Press('K');
    Release('K');
    CHECK(g_gatePressed.load() == each);
    CHECK(g_gateReleased.load() == each);

    Hooks::Input::ForgetModule(self);
    PluginGuard::Untrack(self);
}

// A denied plugin's exact bind no longer shadows another plugin's plain bind.
static void DeniedExactBindShadowsNothing()
{
    ResetGate();
    const HMODULE self = GetModuleHandleW(nullptr);
    const HMODULE b = GetModuleHandleW(L"kernel32.dll");
    PluginGuard::Track(b, "B");
    // A callback that lives in B and ignores its arguments.
    const auto inB = reinterpret_cast<PluginKeybindComboCallback>(GetProcAddress(b, "GetCurrentProcessId"));
    Hooks::Input::RegisterKeybindByName("K", EModKeyEvent::Pressed, OnGate);
    Hooks::Input::RegisterKeybindCombo(EModKey::K, EModKeyMod_Ctrl, EModKeyEvent::Pressed, inB);

    SetKeyDown(VK_LCONTROL, true);
    Press('K');
    Release('K');
    CHECK(g_gatePressed.load() == 0);      // B's Ctrl+K claims the press

    PluginGuard::SetDenied({ "B" });
    Press('K');
    Release('K');
    CHECK(g_gatePressed.load() == 1);

    PluginGuard::SetDenied({});
    SetKeyDown(VK_LCONTROL, false);
    Hooks::Input::ForgetModule(b);
    Hooks::Input::ForgetModule(self);
    PluginGuard::Untrack(b);
}

// A denied plugin takes no key from the game; another owner of the combo still does.
static void DeniedPluginBlocksNoKey()
{
    Reset();
    const HMODULE self = GetModuleHandleW(nullptr);
    PluginGuard::Track(self, "Drone");
    SetComboBlocking("Drone|Controls|Toggle", "F10", true);
    SetComboBlocking("Drone|Controls|Boost", "F9", true);
    SetComboBlocking("Cheats|Controls|Toggle", "F10", true);
    CHECK(ShouldBlock(EModKey::F9, EModKeyMod_None));

    PluginGuard::SetDenied({ "Drone" });
    CHECK(!ShouldBlock(EModKey::F9, EModKeyMod_None));
    CHECK(ShouldBlock(EModKey::F10, EModKeyMod_None));

    PluginGuard::SetDenied({});
    CHECK(ShouldBlock(EModKey::F9, EModKeyMod_None));

    Hooks::Input::ForgetPluginBlocking("Drone");
    Hooks::Input::ForgetPluginBlocking("Cheats");
    PluginGuard::Untrack(self);
}

// Inside a loader call into a denied plugin no key reads as held, and the caller
// is known to be denied, which is what the debug draws check. A call into a
// plugin that is not denied, and a call outside any, read the keyboard.
static void DeniedPluginPollsNoHeldKey()
{
    Reset();
    const HMODULE self = GetModuleHandleW(nullptr);
    const HMODULE b = GetModuleHandleW(L"kernel32.dll");
    PluginGuard::Track(self, "A");
    PluginGuard::Track(b, "B");
    const void* inA = reinterpret_cast<const void*>(&OnGate);
    const void* inB = reinterpret_cast<const void*>(GetProcAddress(b, "GetCurrentProcessId"));
    SetKeyDown('K', true);

    PluginGuard::SetDenied({ "A" });
    CHECK(IsKeyHeld("K"));
    CHECK(!PluginGuard::IsCallerDenied());
    {
        PluginGuard::RunningScope a(inA);
        CHECK(!IsKeyHeld("K"));
        CHECK(PluginGuard::IsCallerDenied());
        {
            // The innermost call counts.
            PluginGuard::RunningScope other(inB);
            CHECK(IsKeyHeld("K"));
            CHECK(!PluginGuard::IsCallerDenied());
        }
        CHECK(!IsKeyHeld("K"));

        // Another thread is not inside the call this one is in.
        bool held = false;
        std::thread([&] { held = IsKeyHeld("K"); }).join();
        CHECK(held);
    }
    CHECK(PluginGuard::RunningCallback() == nullptr);

    PluginGuard::SetDenied({});
    {
        PluginGuard::RunningScope a(inA);
        CHECK(IsKeyHeld("K"));
        CHECK(!PluginGuard::IsCallerDenied());
    }

    PluginGuard::Untrack(b);
    PluginGuard::Untrack(self);
}

// A name longer than the crash report keeps is still matched whole, by callback
// and by name. A plugin tracked after the deny starts denied.
static void DeniedLongName()
{
    const HMODULE self = GetModuleHandleW(nullptr);
    const std::string name = std::string(100, 'n') + "Mod";
    const void* callback = reinterpret_cast<const void*>(&OnGate);
    PluginGuard::SetDenied({ name });
    PluginGuard::Track(self, name.c_str());
    const std::vector<std::string> tracked = PluginGuard::TrackedNames();
    CHECK(tracked.size() == 1 && tracked[0] == name);
    CHECK(PluginGuard::IsDenied(callback));
    CHECK(PluginGuard::IsDeniedName(name.c_str()));
    CHECK(!PluginGuard::IsDeniedName(name.substr(0, 63).c_str()));

    PluginGuard::SetDenied({});
    CHECK(!PluginGuard::IsDenied(callback));
    CHECK(!PluginGuard::IsDeniedName(name.c_str()));
    PluginGuard::Untrack(self);
}

// ---------------------------------------------------------------------------
// UELog::Write: the text handed to the engine's BasicLogV is a format string,
// so every '%' in a message must arrive doubled.
// ---------------------------------------------------------------------------
static std::wstring g_lastFormat;
static int g_logCalls = 0;

static void __fastcall FakeBasicLogV(const UELog::FLogCategoryBase*,
                                     const UELog::FStaticBasicLogRecord* record, char*)
{
    g_lastFormat = record->Format;
    ++g_logCalls;
}

static std::wstring LoggedFormat(const std::string& message)
{
    g_lastFormat.clear();
    UELog::Write(UELog::ELogVerbosity::Log, message.c_str());
    return g_lastFormat;
}

static void UELogEscapesPercent()
{
    UELog::g_basicLogV = &FakeBasicLogV;
    UELog::g_initialized.store(true);

    CHECK(LoggedFormat("plain") == L"plain");
    CHECK(LoggedFormat("100%") == L"100%%");
    CHECK(LoggedFormat("%d%s") == L"%%d%%s");
    CHECK(LoggedFormat("%%") == L"%%%%");
    CHECK(LoggedFormat("a%25b") == L"a%%25b");
    CHECK(LoggedFormat("") == L"");

    // A message that doubles to more than the buffer holds is cut, still
    // terminated, and ends on a whole "%%" pair.
    g_logCalls = 0;
    const std::wstring cut = LoggedFormat(std::string(1500, '%'));
    CHECK(g_logCalls == 1);
    CHECK(cut.size() == 2046);
    CHECK(cut.find_first_not_of(L'%') == std::wstring::npos);

    // A cut that falls after a "%%" pair keeps the text that fits.
    const std::wstring cutText = LoggedFormat(std::string(1000, '%') + std::string(1000, 'x'));
    CHECK(cutText.size() == 2047);
    CHECK(cutText.compare(0, 2000, std::wstring(2000, L'%')) == 0);
    CHECK(cutText.find_first_not_of(L'x', 2000) == std::wstring::npos);

    // A surrogate pair (U+1F600) is kept whole when it fits and dropped whole
    // when it does not.
    const std::string smile = { char(0xF0), char(0x9F), char(0x98), char(0x80) };
    const std::wstring fits = LoggedFormat(std::string(1022, '%') + smile);
    CHECK(fits.size() == 2046);
    CHECK(fits[2044] == 0xD83D && fits[2045] == 0xDE00);
    const std::wstring dropped = LoggedFormat(std::string(1023, '%') + smile);
    CHECK(dropped.size() == 2046);
    CHECK(dropped.find_first_not_of(L'%') == std::wstring::npos);

    UELog::g_initialized.store(false);
    UELog::g_basicLogV = nullptr;
}

// Two calls in a four-frame window: the per-frame figure is the sum over the
// frames, the max is the longest call, and each thread keeps its own. A slot is
// cleared when its plugin loads or unloads.
static void PluginTimingMath()
{
    const HMODULE self = GetModuleHandleW(nullptr);
    PluginGuard::Track(self, "A");
    const int slot = PluginGuard::SlotIndex(self);
    CHECK(slot >= 0);

    LARGE_INTEGER frequency;
    QueryPerformanceFrequency(&frequency);
    const uint64_t ms = static_cast<uint64_t>(frequency.QuadPart) / 1000;
    const auto about = [](float got, float want) { return got > want - 0.01f && got < want + 0.01f; };
    const auto game = [slot] { return PluginTiming::Published(slot).thread[PluginTiming::kGame]; };
    const auto render = [slot] { return PluginTiming::Published(slot).thread[PluginTiming::kRender]; };

    PluginTiming::Add(slot, PluginTiming::kGame, 2 * ms);
    PluginTiming::Add(slot, PluginTiming::kGame, 6 * ms);
    PluginTiming::Add(slot, PluginTiming::kRender, 4 * ms);
    PluginTiming::Add(-1, PluginTiming::kGame, ms);        // no plugin: ignored
    CHECK(game().msPerFrame == 0.0f);                      // nothing until published
    PluginTiming::Publish(4);
    CHECK(about(game().msPerFrame, 2.0f));
    CHECK(about(game().maxMs, 6.0f));
    CHECK(about(render().msPerFrame, 1.0f));
    CHECK(about(render().maxMs, 4.0f));

    PluginTiming::Publish(4);                              // a quiet second starts again
    CHECK(game().msPerFrame == 0.0f);
    CHECK(game().maxMs == 0.0f);

    PluginTiming::Add(slot, PluginTiming::kGame, 8 * ms);
    PluginTiming::Publish(1);
    PluginTiming::Add(slot, PluginTiming::kGame, 8 * ms);  // unpublished when it unloads
    PluginGuard::Untrack(self);
    CHECK(game().msPerFrame == 0.0f);
    CHECK(game().maxMs == 0.0f);

    PluginTiming::Add(slot, PluginTiming::kGame, 8 * ms);  // left over in a free slot
    PluginGuard::Track(self, "A");
    CHECK(PluginGuard::SlotIndex(self) == slot);
    PluginTiming::Publish(1);
    CHECK(game().msPerFrame == 0.0f);
    PluginGuard::Untrack(self);
}

// ---------------------------------------------------------------------------
// DeclaredKeys (v85): keys a plugin says it reads itself. The owner is only a
// module handle here, so two made-up ones stand for two plugins.
// ---------------------------------------------------------------------------
static const HMODULE kPluginA = reinterpret_cast<HMODULE>(0x1000);
static const HMODULE kPluginB = reinterpret_cast<HMODULE>(0x2000);

static size_t DeclaredCount(HMODULE owner)
{
    size_t n = 0;
    for (const auto& e : Hooks::Input::DeclaredKeys::Snapshot())
        n += e.owner == owner;
    return n;
}

static void DeclaredKeysCollapse()
{
    using namespace Hooks::Input::DeclaredKeys;
    Clear(kPluginA);
    const uint32_t rev = Revision();
    CHECK(Declare(kPluginA, "Alt+Wheel", "Zooms.") == Result::Added);
    CHECK(Revision() != rev);
    CHECK(Declare(kPluginA, "alt + wheel", "Zooms the minimap.") == Result::Replaced);
    CHECK(Declare(kPluginA, "ALT+MouseWheel", "Zooms it.") == Result::Replaced);
    CHECK(DeclaredCount(kPluginA) == 1);
    const auto all = Snapshot();
    CHECK(!all.empty() && all.back().description == "Zooms it.");
    CHECK(!all.empty() && all.back().combo == "ALT+MouseWheel");   // the text as written, for display
    CHECK(Declare(kPluginA, "Ctrl+Alt+Wheel", "Other.") == Result::Added);
    CHECK(DeclaredCount(kPluginA) == 2);
    // The same combination from another plugin is its own entry.
    CHECK(Declare(kPluginB, "Alt+Wheel", "Scrolls.") == Result::Added);
    CHECK(DeclaredCount(kPluginB) == 1);
    Clear(kPluginA);
    Clear(kPluginB);
}

static void DeclaredKeysClearAndUnload()
{
    using namespace Hooks::Input::DeclaredKeys;
    Clear(kPluginA);
    Clear(kPluginB);
    Declare(kPluginA, "R", "One.");
    Declare(kPluginA, "Ctrl+Click", "Two.");
    Declare(kPluginB, "R", "Three.");

    Clear(kPluginA);
    CHECK(DeclaredCount(kPluginA) == 0);
    CHECK(DeclaredCount(kPluginB) == 1);

    Declare(kPluginA, "R", "Again.");
    const uint32_t rev = Revision();
    Clear(kPluginA);
    Declare(kPluginA, "R", "Again.");
    Hooks::Input::ForgetModule(kPluginB);   // the unload path
    CHECK(DeclaredCount(kPluginB) == 0);
    CHECK(DeclaredCount(kPluginA) == 1);
    CHECK(Revision() != rev);
    Hooks::Input::ForgetModule(kPluginA);
    CHECK(Snapshot().empty());
    CHECK(Hooks::Input::EnumerateDeclaredKeys().empty());
}

static void DeclaredKeysLimits()
{
    using namespace Hooks::Input::DeclaredKeys;
    Clear(kPluginA);
    CHECK(Declare(kPluginA, nullptr, "x") == Result::RejectedFirst);   // null-safe, no throw
    CHECK(Declare(kPluginA, "R", nullptr) == Result::Rejected);        // the warning comes once per plugin
    CHECK(Declare(kPluginA, "", "x") == Result::Rejected);
    CHECK(Declare(kPluginA, "R", "") == Result::Rejected);
    CHECK(Declare(kPluginA, " + ", "x") == Result::Rejected);          // no key in it
    CHECK(Declare(kPluginA, "Ctrl", "x") == Result::Rejected);         // modifiers alone are not a key
    CHECK(Declare(kPluginA, "Shift+Alt", "x") == Result::Rejected);
    CHECK(Declare(kPluginB, "R", nullptr) == Result::RejectedFirst);   // another plugin has its own warning
    CHECK(Declare(nullptr, "R", "x") == Result::RejectedFirst);
    CHECK(Declare(kPluginA, std::string(kMaxComboLength + 1, 'a').c_str(), "x") == Result::Rejected);
    CHECK(Declare(kPluginA, "R", std::string(kMaxDescriptionLength + 1, 'a').c_str()) == Result::Rejected);
    CHECK(DeclaredCount(kPluginA) == 0);
    const std::string longestCombo = "R" + std::string(kMaxComboLength - 1, ' ');   // spaces are dropped
    CHECK(Declare(kPluginA, longestCombo.c_str(), std::string(kMaxDescriptionLength, 'b').c_str()) == Result::Added);
    Clear(kPluginA);

    // 26 plain letters, 26 with Ctrl, 12 with Shift: 64 different combinations.
    const auto combo = [](size_t i)
    {
        const char* prefix = i < 26 ? "" : i < 52 ? "Ctrl+" : "Shift+";
        return std::string(prefix) + static_cast<char>('A' + i % 26);
    };
    for (size_t i = 0; i < kMaxPerPlugin; ++i)
        CHECK(Declare(kPluginA, combo(i).c_str(), "x") == Result::Added);
    CHECK(Declare(kPluginA, "Alt+A", "x") == Result::Rejected);
    CHECK(Declare(kPluginA, "A", "Replaced at the limit.") == Result::Replaced);   // replacing is not adding
    CHECK(DeclaredCount(kPluginA) == kMaxPerPlugin);
    CHECK(Declare(kPluginB, "Alt+A", "x") == Result::Added);           // the limit is per plugin

    Hooks::Input::ForgetModule(kPluginA);   // forgets the warning too
    CHECK(Declare(kPluginA, "", "x") == Result::RejectedFirst);
    Hooks::Input::ForgetModule(kPluginA);
    Hooks::Input::ForgetModule(kPluginB);
    CHECK(Snapshot().empty());
}

// Words the registry does not spell that way are refused, so a declaration
// always compares equal to the registered key it means.
static void DeclaredKeysNeedRegistryNames()
{
    using namespace Hooks::Input::DeclaredKeys;
    Clear(kPluginA);
    CHECK(Declare(kPluginA, "Space", "x") == Result::RejectedFirst);   // the registry says SpaceBar
    CHECK(Declare(kPluginA, "Esc", "x") == Result::Rejected);          // Escape
    CHECK(Declare(kPluginA, "1", "x") == Result::Rejected);            // One
    CHECK(Declare(kPluginA, "Alt+Whel", "x") == Result::Rejected);
    CHECK(DeclaredCount(kPluginA) == 0);
    CHECK(Declare(kPluginA, "SpaceBar", "x") == Result::Added);
    CHECK(Declare(kPluginA, "ctrl + escape", "x") == Result::Added);
    CHECK(Declare(kPluginA, "Alt+Wheel", "x") == Result::Added);
    CHECK(Declare(kPluginA, "Shift+RightClick", "x") == Result::Added);
    CHECK(DeclaredCount(kPluginA) == 4);
    Clear(kPluginA);
}

// Who owns a call: a tracked plugin's own address gives its module; the loader's
// image (here the test program, once nothing is tracked) and any other module give none.
static void DeclareOwnerIsATrackedPlugin()
{
    const HMODULE self = GetModuleHandleW(nullptr);
    const void* const own = reinterpret_cast<const void*>(&DeclareOwnerIsATrackedPlugin);
    const void* const other = reinterpret_cast<const void*>(&GetTickCount);   // a system DLL

    CHECK(PluginGuard::TrackedModuleOf(own) == nullptr);            // nothing tracked: like the loader's own code
    PluginGuard::Track(self, "A");
    CHECK(PluginGuard::TrackedModuleOf(own) == self);
    CHECK(PluginGuard::TrackedModuleOf(other) == nullptr);          // a module no plugin owns
    CHECK(PluginGuard::TrackedModuleOf(nullptr) == nullptr);
    PluginGuard::Untrack(self);
    CHECK(PluginGuard::TrackedModuleOf(own) == nullptr);
}

// The "Blocks game" mark comes from the blocking map by combination, whichever
// mod's registration it is on; and the declared list names an owner no plugin
// list knows as "unknown".
static void ListingReadsBlockingAndOwners()
{
    Reset();
    Hooks::Input::RegisterKeybindByName("Ctrl+K", EModKeyEvent::Pressed, OnGate);
    Hooks::Input::RegisterKeybindByName("L", EModKeyEvent::Pressed, OnGate);
    SetComboBlocking("Other|Controls|Key", "Ctrl+K", true);   // another mod asked for it

    std::vector<Hooks::Input::RegistrationInfo> list;
    Hooks::Input::EnumerateRegistrations(list);
    const auto find = [&list](const char* combo) -> const Hooks::Input::RegistrationInfo*
    {
        for (const auto& r : list)
            if (r.combo == combo) return &r;
        return nullptr;
    };
    CHECK(find("Ctrl+K") && find("Ctrl+K")->blocking);
    CHECK(find("L") && !find("L")->blocking);

    SetComboBlocking("Other|Controls|Key", "Ctrl+K", false);
    Hooks::Input::EnumerateRegistrations(list);
    CHECK(find("Ctrl+K") && !find("Ctrl+K")->blocking);

    using namespace Hooks::Input::DeclaredKeys;
    Clear(kPluginA);
    CHECK(Declare(kPluginA, "F7", "Does a thing.") == Result::Added);   // a module that is no loaded plugin
    const auto declared = Hooks::Input::EnumerateDeclaredKeys();
    CHECK(declared.size() == 1 && declared[0].ownerPlugin == "unknown" && declared[0].combo == "F7");
    Clear(kPluginA);
    Hooks::Input::ForgetModule(GetModuleHandleW(nullptr));
    Reset();
}

// The page refreshes on this number, so any change must move it, even one that
// leaves every count where it was.
static void RegistrationRevisionMoves()
{
    const uint32_t start = Hooks::Input::GetRegistrationRevision();
    Hooks::Input::RegisterKeybindByName("F7", EModKeyEvent::Pressed, OnGate);
    const uint32_t added = Hooks::Input::GetRegistrationRevision();
    CHECK(added != start);
    Hooks::Input::UnregisterKeybindByName("F7", EModKeyEvent::Pressed, OnGate);
    Hooks::Input::RegisterKeybindByName("F8", EModKeyEvent::Pressed, OnGate);   // same count, other key
    CHECK(Hooks::Input::GetRegistrationRevision() != added);
    const uint32_t before = Hooks::Input::GetRegistrationRevision();
    SetComboBlocking("Test|Controls|Key", "F8", true);
    CHECK(Hooks::Input::GetRegistrationRevision() != before);
    SetComboBlocking("Test|Controls|Key", "F8", false);
    const uint32_t quiet = Hooks::Input::GetRegistrationRevision();
    SetComboBlocking("Test|Controls|Key", "F8", false);                          // nothing to remove
    CHECK(Hooks::Input::GetRegistrationRevision() == quiet);
    Hooks::Input::UnregisterKeybindByName("F8", EModKeyEvent::Pressed, OnGate);
    CHECK(Hooks::Input::GetRegistrationRevision() != quiet);
}

// ---------------------------------------------------------------------------
// Key modes (v85): named on/off states a declared key is tied to.
// ---------------------------------------------------------------------------
static std::vector<std::string> g_modeCalls;
static void OnMode(const char* mode, bool on, void*) { g_modeCalls.push_back(std::string(mode) + (on ? "+" : "-")); }
static bool Heard(const char* call) { for (const auto& c : g_modeCalls) if (c == call) return true; return false; }

static void KeyModeNames()
{
    using namespace Hooks::Input::KeyModes;
    CHECK(IsValidName("camera.editor") && IsValidName("build-menu") && IsValidName("a_b.c1"));
    CHECK(!IsValidName("") && !IsValidName("Editor") && !IsValidName("a..b") && !IsValidName(".a") && !IsValidName("a."));
    CHECK(!IsValidName("a b") && !IsValidName(std::string(49, 'a')) && IsValidName(std::string(48, 'a')));
    CHECK(ParentOf("building.replace.hold") == "building.replace" && ParentOf("world").empty());
    CHECK(IsAncestor("building", "building.drag") && !IsAncestor("building", "buildings") && !IsAncestor("a", "a"));
    CHECK(RootKindOf("menu.map") == RootKind::Loader && RootKindOf("drone.x") == RootKind::Shared && RootKindOf("editor") == RootKind::Mod);
}

static void KeyModeOwnership()
{
    using namespace Hooks::Input::KeyModes;
    CHECK(Declare(kPluginA, "editor", "Editor") == Result::Ok);
    CHECK(Declare(kPluginA, "editor", "The editor") == Result::Ok);            // same owner: the label changes
    CHECK(Declare(kPluginB, "editor.child", "x") != Result::Ok);                // nobody declares under another's root
    CHECK(Declare(kPluginB, "editor", "x") != Result::Ok);
    CHECK(Declare(kPluginA, "world", "x") != Result::Ok);                       // the loader's names
    CHECK(Declare(kPluginA, "menu.map", "x") != Result::Ok);
    CHECK(Declare(kPluginA, "building", "x") != Result::Ok);                    // the shared roots exist already
    CHECK(Declare(kPluginA, "Bad Name", "x") != Result::Ok);
    CHECK(Declare(kPluginA, "building.hold", "Holding") == Result::Ok);         // any mod may declare children
    CHECK(Declare(kPluginB, "building.drag", "Dragging") == Result::Ok);
    CHECK(Declare(kPluginB, "building.hold", "x") != Result::Ok);               // but a child has one owner
    CHECK(Set(kPluginB, "editor", true) != Result::Ok);                         // only the owner switches
    CHECK(!IsActive("editor", nullptr));
    CHECK(Set(kPluginA, "editor", true) == Result::Ok && IsActive("editor", nullptr));
    CHECK(!IsActive("nothing.here", nullptr) && !IsActive("", nullptr) && !IsActive(nullptr, nullptr));
    Hooks::Input::ForgetModule(kPluginA);
    Hooks::Input::ForgetModule(kPluginB);
    CHECK(!IsActive("editor", nullptr));
    CHECK(Declare(kPluginB, "editor", "Now mine") == Result::Ok);               // freed with its owner
    Hooks::Input::ForgetModule(kPluginB);
}

static void KeyModeParentsAndSiblings()
{
    using namespace Hooks::Input::KeyModes;
    Declare(kPluginA, "cam.editor", "Editor");
    Declare(kPluginA, "cam.playback", "Playback");
    Declare(kPluginA, "other", "Other");
    Declare(kPluginA, "second", "Second");
    Set(kPluginA, "cam.editor", true);
    CHECK(IsActive("cam", nullptr) && IsActive("cam.editor", nullptr));         // a mode on counts its parents on
    Set(kPluginA, "cam.playback", true);
    CHECK(IsActive("cam.playback", nullptr) && !IsActive("cam.editor", nullptr));   // siblings of one parent exclude
    Set(kPluginA, "other", true);
    Set(kPluginA, "second", true);
    CHECK(IsActive("other", nullptr) && IsActive("second", nullptr) && IsActive("cam.playback", nullptr));   // root-level modes are not siblings
    Set(kPluginA, "cam.playback", false);
    CHECK(!IsActive("cam", nullptr));
    Hooks::Input::ForgetModule(kPluginA);
}

static void KeyModeSharedRoots()
{
    using namespace Hooks::Input::KeyModes;
    CHECK(!IsActive("building", nullptr) && !IsActive("drone", nullptr));
    Set(kPluginA, "building", true);
    Set(kPluginB, "building", true);
    Set(kPluginA, "building", false);
    CHECK(IsActive("building", nullptr));                                       // on while any reporter says on
    Set(kPluginB, "building", false);
    CHECK(!IsActive("building", nullptr));
    Declare(kPluginA, "building.hold", "Holding");
    Declare(kPluginA, "building.replace", "Replacing");
    Set(kPluginA, "building.hold", true);
    CHECK(IsActive("building", nullptr));                                       // or any child is
    Set(kPluginA, "building.replace", true);
    CHECK(!IsActive("building.hold", nullptr) && IsActive("building.replace", nullptr));
    Hooks::Input::ForgetModule(kPluginA);
    CHECK(!IsActive("building", nullptr));                                      // its vote and children go with it
    Set(kPluginB, "drone", true);
    Hooks::Input::ForgetModule(kPluginB);
    CHECK(!IsActive("drone", nullptr));
}

static void KeyModeCallbacksAndUnload()
{
    using namespace Hooks::Input::KeyModes;
    g_modeCalls.clear();
    Declare(kPluginA, "ed", "Ed");
    RegisterChanged("ed", OnMode, nullptr);
    Tick();
    CHECK(g_modeCalls.empty());
    Set(kPluginA, "ed", true);
    Set(kPluginA, "ed", false);
    Set(kPluginA, "ed", true);
    CHECK(g_modeCalls.empty());                                                 // nothing runs inside SetMode
    Tick();
    CHECK(g_modeCalls.size() == 1 && g_modeCalls[0] == "ed+");                  // the state the tick ended in, once
    Tick();
    CHECK(g_modeCalls.size() == 1);
    Set(kPluginA, "ed", false);
    Set(kPluginA, "ed", true);
    Tick();
    CHECK(g_modeCalls.size() == 1);                                             // flipped and back inside a tick: no change
    Hooks::Input::ForgetModule(kPluginA);                                       // unload with the mode on
    CHECK(!IsActive("ed", nullptr));
    Tick();
    CHECK(g_modeCalls.size() == 2 && g_modeCalls[1] == "ed-");                  // the "off" is delivered
    UnregisterChanged(OnMode, nullptr);
    g_modeCalls.clear();
    RegisterChanged("*", OnMode, nullptr);
    Declare(kPluginB, "x", "X");
    Set(kPluginB, "x", true);
    Tick();
    CHECK(Heard("x+"));
    UnregisterChanged(OnMode, nullptr);
    Hooks::Input::ForgetModule(kPluginB);
    Tick();
}

static void KeyModeLoaderState()
{
    using namespace Hooks::Input::KeyModes;
    FeedLoaderState(PLUGIN_UI_IN_GAMEPLAY | PLUGIN_UI_MAP | PLUGIN_UI_ANY_MENU, false, false);
    CHECK(IsActive("world", nullptr) && !IsActive("menu.map", nullptr) && !IsActive("menu", nullptr));   // no menu read: off
    FeedLoaderState(PLUGIN_UI_IN_GAMEPLAY | PLUGIN_UI_MAP | PLUGIN_UI_ANY_MENU, true, true);
    CHECK(IsActive("menu.map", nullptr) && IsActive("menu", nullptr) && IsActive("overlay", nullptr) && !IsActive("pause", nullptr));
    FeedLoaderState(PLUGIN_UI_PAUSE_MENU | PLUGIN_UI_BUILD_MENU | PLUGIN_UI_ANY_MENU, true, false);
    CHECK(!IsActive("world", nullptr) && IsActive("pause", nullptr) && IsActive("build-menu", nullptr) && !IsActive("menu.map", nullptr));
    CHECK(Set(kPluginA, "world", true) != Result::Ok);                          // a plugin cannot set the loader's modes
    FeedLoaderState(0, false, false);
    CHECK(!IsActive("pause", nullptr));
    // A menu name asked about, or used by a declared key, makes the loader read the menu layer.
    CHECK(!MenuReadWanted());
    IsActive("menu.map", kPluginA);
    CHECK(MenuReadWanted());
    Hooks::Input::ForgetModule(kPluginA);
    CHECK(!MenuReadWanted());
    CHECK(Hooks::Input::DeclaredKeys::Declare(kPluginB, "M", "Opens a thing.", "menu.map") == Hooks::Input::DeclaredKeys::Result::Added);
    CHECK(MenuReadWanted());
    Hooks::Input::ForgetModule(kPluginB);
    CHECK(!MenuReadWanted());
    IsActive("build-menu", kPluginA);                                           // the build menu comes from the same layer
    CHECK(MenuReadWanted());
    Hooks::Input::ForgetModule(kPluginA);
    CHECK(!MenuReadWanted());
}

static void KeyModeDeclaredUse()
{
    using namespace Hooks::Input::DeclaredKeys;
    Clear(kPluginA);
    CHECK(Declare(kPluginA, "Ctrl+Wheel", "Cycles.", "building.hold") == Result::Added);
    CHECK(Declare(kPluginA, "Ctrl+Wheel", "Swaps.", "building.replace") == Result::Added);      // one entry per combo and mode
    CHECK(Declare(kPluginA, "ctrl + wheel", "Cycles tools.", "building.hold") == Result::Replaced);
    CHECK(Declare(kPluginA, "Ctrl+Wheel", "Zooms.") == Result::Added);                          // no mode: always
    CHECK(DeclaredCount(kPluginA) == 3);
    CHECK(Declare(kPluginA, "F7", "x", "Bad Name") != Result::Added);                           // a bad name is refused
    CHECK(Declare(kPluginA, "F7", "x", "not.declared.yet") == Result::Added);                  // an undeclared one is kept by name
    size_t withMode = 0;
    for (const auto& e : Hooks::Input::EnumerateDeclaredKeys()) withMode += !e.mode.empty();
    CHECK(withMode == 3);
    Clear(kPluginA);
}

static void KeyModeRules()
{
    using namespace Hooks::Input::KeyModes;
    const std::string a = "PluginA", b = "PluginB";
    CHECK(Relate("world", "", "", a) == Overlap::Clash);                         // two plain keys: a clash
    CHECK(Relate("camera.editor", a, "", b) == Overlap::AWins);                 // a takeover wins over an always key
    CHECK(Relate("", b, "camera.editor", a) == Overlap::BWins);
    CHECK(Relate("camera.editor", a, "world", "") == Overlap::AWins);
    CHECK(Relate("camera.editor", a, "camera.playback", a) == Overlap::Never);  // siblings of one owner never overlap
    CHECK(Relate("editor", a, "playback", a) == Overlap::Clash);                // root-level modes are not siblings
    CHECK(Relate("building.hold", a, "building.hold", b) == Overlap::Clash);
    CHECK(Relate("building.drag", a, "building.hold", b) == Overlap::Clash);    // another owner's: they can both be on
    CHECK(Relate("building.hold", a, "building", b) == Overlap::AWins);         // the child applies, no clash
    CHECK(Relate("building", a, "building.hold", b) == Overlap::BWins);
    CHECK(Relate("building", a, "drone", b) == Overlap::Clash);                // two takeovers at once
    CHECK(Relate("menu.map", "", "menu.inventory", "") == Overlap::Clash);
}

// Hold-back decision table: a View is built by hand, as the loader's refresh builds it.
static void KeyHoldRules()
{
    using namespace Hooks::Input::KeyHold;
    constexpr uint64_t kDrone = 1, kCam = 2, kOther = 3, kEmpty = 4;   // PluginA..D
    constexpr uint32_t kE = 10, kG = 11, kF7 = 12, kF8 = 13;
    View v;
    v.tracked = { kDrone, kCam, kOther, kEmpty };
    v.modes = { {"drone", kDrone, false, true, false},             // 0
                {"camera.editor", kCam, true, true, true},          // 1 full, on
                {"world", 0, true, true, false},                    // 2
                {"camera.playback", kCam, false, true, true} };     // 3 full, off
    v.fullOn = { 1 };
    v.uses = { {kDrone, kE, 0}, {kDrone, kG, 0}, {kCam, kE, 1}, {kCam, kG, 1}, {kCam, kF7, 2}, {kCam, kF8, 3} };
    // 4: drone out + camera editor: the drone's own keys are held, the camera's are delivered
    CHECK(Judge(v, kDrone, kE).held && Judge(v, kDrone, kG).held);
    CHECK(Judge(v, kDrone, kE).reason == Reason::OwnModeOff);
    CHECK(!Judge(v, kCam, kE).held && !Judge(v, kCam, kG).held);
    // 6: the owner's world key delivers; its playback key is held while only the editor is on
    CHECK(!Judge(v, kCam, kF7).held);
    CHECK(Judge(v, kCam, kF8).held && Judge(v, kCam, kF8).reason == Reason::OwnModeOff);
    // 5: a full takeover holds a mod that declares nothing, on a combo nobody declared
    CHECK(Judge(v, kEmpty, 99).held && Judge(v, kEmpty, 99).reason == Reason::Takeover);
    // 7: untracked and loader owners always deliver
    CHECK(!Judge(v, 0, kE).held && !Judge(v, 77, kE).held);
    // 12: shared, declared once, exempts both ways and from the full takeover; own mode off still holds
    v.shared = { {kEmpty, kCam, 99}, {kDrone, kCam, kG} };
    CHECK(!Judge(v, kEmpty, 99).held && !Judge(v, kCam, 99).held);
    CHECK(Judge(v, kDrone, kG).held);
    CHECK(Judge(v, kEmpty, 98).held);
    v.shared.clear();
    // 8: two full modes on: neither owner is held by the other
    v.modes[3].on = true; v.fullOn.push_back(3);
    CHECK(!Judge(v, kCam, 99).held);
    v.modes.push_back({"scan.mode", kOther, true, true, true}); v.fullOn.push_back(4);
    CHECK(!Judge(v, kOther, 99).held && !Judge(v, kCam, 99).held);
    // 9: a denied takeover owner takes nothing
    v.denied = { kCam, kOther };
    CHECK(!Judge(v, kEmpty, 99).held);
    v.denied.clear(); v.fullOn = { 1 }; v.modes.pop_back(); v.modes[3].on = false;
    // 13: setting off, everything delivers
    v.enabled = false;
    CHECK(!Judge(v, kDrone, kE).held && !Judge(v, kEmpty, 99).held);
    v.enabled = true;
    // 2/3: declared but never set (not known) delivers; a second mode that is on delivers
    v.fullOn.clear();   // the camera's full takeover is a different case (4, 5)
    v.modes[0].known = false;
    CHECK(!Judge(v, kDrone, kE).held);
    v.modes[0].known = true;
    v.modes.push_back({"drone.panel", kDrone, true, true, false});   // 4
    v.uses.push_back({kDrone, kE, 4});
    CHECK(!Judge(v, kDrone, kE).held);
    // 10/11: an ordinary takeover holds always keys and plain-state keys of that combo, not another combo
    View w; w.tracked = { kDrone, kOther };
    w.modes = { {"building.rail", kOther, true, true, false}, {"building", 0, true, true, false}, {"world", 0, true, true, false} };
    w.uses = { {kOther, kE, 0}, {kDrone, kE, -1}, {kDrone, kG, 2}, {kDrone, kF7, 1} };
    CHECK(Judge(w, kDrone, kE).held && !Judge(w, kDrone, kF8).held);
    w.uses.push_back({kDrone, kG, -1});   // an always use of the combo as well
    CHECK(Judge(w, kOther, kG).held == false);
    w.modes[0].on = false;
    CHECK(!Judge(w, kDrone, kE).held);
}

// The declarations behind the hold-back: full takeover, shared keys, the reserved name, the live-input test.
// Combination ids, and the published view: when it is rebuilt and when it is left alone.
static void KeyHoldView()
{
    using namespace Hooks::Input;
    CHECK(ComboId("F7") != 0 && ComboId("F7") == ComboId(EModKey::F7, EModKeyMod_None));
    CHECK(ComboId("ctrl + f7") == ComboId(EModKey::F7, EModKeyMod_Ctrl));
    CHECK(ComboId("Shift+Ctrl+G") == ComboId("ctrl+shift+g"));
    CHECK(ComboId("F7") != ComboId("Ctrl+F7") && ComboId("F7") != ComboId("F8"));
    CHECK(ComboId("Alt+Wheel") == WheelComboId(EModKeyMod_Alt));
    CHECK(WheelComboId(EModKeyMod_None) != ComboId("F7"));
    CHECK(ComboId("Nonsense") == 0 && ComboId("") == 0 && ComboId(nullptr) == 0);

    TestDoubles::holdKeysBack = true;
    KeyModes::Declare(kPluginA, "cam.editor", "Editor");
    DeclaredKeys::Declare(kPluginA, "G", "Move", "cam.editor");
    KeyHold::Refresh();
    const auto first = KeyHold::Current();
    CHECK(first && first->enabled && first->uses.size() == 1 && first->uses[0].mode >= 0);
    CHECK(first && first->uses[0].comboId == ComboId("G") && first->uses[0].owner == KeyHold::IdOf(kPluginA));
    KeyHold::Refresh();
    CHECK(KeyHold::Current() == first);                                  // nothing moved: the same object

    DeclaredKeys::Declare(kPluginA, "H", "Other", "cam.editor");         // a table moved
    KeyHold::Refresh();
    const auto second = KeyHold::Current();
    CHECK(second != first && second && second->uses.size() == 2);

    TestDoubles::holdKeysBack = false;                                   // the setting is a trigger too
    KeyHold::Refresh();
    CHECK(KeyHold::Current() != second && !KeyHold::Current()->enabled);
    CHECK(!KeyHold::JudgeFor(KeyHold::Current().get(), kPluginA, ComboId("G")).held);
    TestDoubles::holdKeysBack = true;
    KeyHold::Refresh();

    const auto beforeGuard = KeyHold::Current();
    const uint32_t revision = PluginGuard::Revision();
    HMODULE self = GetModuleHandleW(nullptr);
    PluginGuard::Track(self, "A");
    CHECK(PluginGuard::Revision() != revision);
    KeyHold::Refresh();
    CHECK(KeyHold::Current() != beforeGuard);                            // a plugin tracked: rebuilt
    const auto beforeDeny = KeyHold::Current();
    PluginGuard::SetDenied({ "A" });
    KeyHold::Refresh();
    CHECK(KeyHold::Current() != beforeDeny);                             // a denied change: rebuilt
    PluginGuard::SetDenied({});
    PluginGuard::Untrack(self);

    const auto beforeGen = KeyHold::Current();
    ++TestDoubles::pluginGeneration;                                     // a plugin loaded or reloaded
    KeyHold::Refresh();
    CHECK(KeyHold::Current() != beforeGen);

    // A held-back line is logged once per (owner, combo, mode, reason), and forgotten with the plugin.
    KeyHold::View v;
    v.modes.push_back({ "cam.editor", 0, false, true, false });
    v.tracked = { KeyHold::IdOf(kPluginA) };
    v.names   = { "A" };
    const Hooks::Input::KeyHold::Verdict held{ true, Hooks::Input::KeyHold::Reason::OwnModeOff, 0 };
    const size_t logged = KeyHold::LoggedCount();
    for (int i = 0; i < 10; ++i)
        KeyHold::NoteHeld(v, kPluginA, ComboId("G"), "G", held);
    CHECK(KeyHold::LoggedCount() == logged + 1);
    KeyHold::NoteHeld(v, kPluginA, ComboId("H"), "H", held);
    CHECK(KeyHold::LoggedCount() == logged + 2);
    KeyHold::ForgetModule(kPluginA);
    CHECK(KeyHold::LoggedCount() == logged);

    KeyModes::ForgetModule(kPluginA);
    DeclaredKeys::ForgetModule(kPluginA);
    KeyHold::Refresh();
}

// The first "off" a mod reports must reach the view; before it the mode reads as never reported.
static void KeyHoldFirstOffPublished()
{
    using namespace Hooks::Input;
    TestDoubles::holdKeysBack = true;
    const uint64_t id = KeyHold::IdOf(kPluginA);
    KeyModes::Declare(kPluginA, "cam.editor", "Editor");
    DeclaredKeys::Declare(kPluginA, "G", "Move", "cam.editor");
    KeyHold::Refresh();
    const auto before = KeyHold::Current();
    CHECK(before && before->modes.size() > 0);
    auto indexOf = [](const KeyHold::View& v, const char* name) {
        for (size_t i = 0; i < v.modes.size(); ++i) if (v.modes[i].name == name) return static_cast<int>(i);
        return -1;
    };
    const int at = before ? indexOf(*before, "cam.editor") : -1;
    CHECK(at >= 0 && !before->modes[static_cast<size_t>(at)].known);

    CHECK(KeyModes::Set(kPluginA, "cam.editor", false) == KeyModes::Result::Ok);   // the first report, and it says "off"
    KeyHold::Refresh();
    const auto after = KeyHold::Current();
    CHECK(after != before);                                                         // rebuilt although nothing turned on or off
    const int now = after ? indexOf(*after, "cam.editor") : -1;
    CHECK(now >= 0 && after->modes[static_cast<size_t>(now)].known && !after->modes[static_cast<size_t>(now)].on);
    if (after)
    {
        KeyHold::View judged = *after;           // the test doubles list no plugin, so name the owner
        judged.tracked = { id };
        CHECK(KeyHold::Judge(judged, id, ComboId("G")).held);
    }
    KeyHold::Refresh();
    CHECK(KeyHold::Current() == after);          // a second "off" changes nothing

    // A shared root: the first reporter is news even when it says "off".
    KeyHold::Refresh();
    const auto beforeShared = KeyHold::Current();
    CHECK(KeyModes::Set(kPluginA, "drone", false) == KeyModes::Result::Ok);
    KeyHold::Refresh();
    CHECK(KeyHold::Current() != beforeShared);
    const auto afterShared = KeyHold::Current();
    CHECK(afterShared && indexOf(*afterShared, "drone") >= 0 && afterShared->modes[static_cast<size_t>(indexOf(*afterShared, "drone"))].known);

    KeyModes::ForgetModule(kPluginA);
    DeclaredKeys::ForgetModule(kPluginA);
    KeyHold::Refresh();
}

static void KeyHoldDeclarations()
{
    using namespace Hooks::Input;
    CHECK(sizeof(IPluginInputEvents) == 152 && offsetof(IPluginInputEvents, DeclareFullTakeover) == 128
          && offsetof(IPluginInputEvents, DeclareSharedKey) == 136 && offsetof(IPluginInputEvents, IsKeyInputLive) == 144);
    CHECK(KeyModes::IsActive("loader.holds-keys", nullptr));                  // answers on this loader
    CHECK(KeyModes::Declare(kPluginA, "loader.holds-keys", "x") != KeyModes::Result::Ok);   // and nobody declares it
    CHECK(KeyModes::Declare(kPluginA, "cam.editor", "Editor") == KeyModes::Result::Ok);
    CHECK(KeyModes::DeclareFull(kPluginB, "cam.editor") != KeyModes::Result::Ok);   // not its owner
    CHECK(KeyModes::DeclareFull(kPluginA, "nothing") != KeyModes::Result::Ok);
    CHECK(KeyModes::DeclareFull(kPluginA, "building") != KeyModes::Result::Ok);
    CHECK(KeyModes::DeclareFull(kPluginA, "cam.editor") == KeyModes::Result::Ok);
    bool full = false, known = true;
    for (const auto& m : KeyModes::Snapshot()) if (m.name == "cam.editor") { full = m.full; known = m.known; }
    CHECK(full && !known);                                                     // full, and not known until set
    CHECK(KeyModes::Set(kPluginA, "cam.editor", false) == KeyModes::Result::Ok);
    for (const auto& m : KeyModes::Snapshot()) if (m.name == "cam.editor") known = m.known;
    CHECK(known);
    KeyModes::ForgetModule(kPluginA);
    bool listed = false;
    for (const auto& m : KeyModes::Snapshot()) if (m.name == "cam.editor") listed = true;
    CHECK(!listed);                                                    // an unload clears both
    using namespace DeclaredKeys;
    CHECK(DeclareShared(kPluginA, "F10", "PluginB") == Result::Added);
    CHECK(DeclareShared(kPluginA, "f10", "pluginb") == Result::Replaced);      // same combo, same plugin, any case
    CHECK(DeclareShared(kPluginA, "NoSuchKeyName", "PluginB") != Result::Added);
    CHECK(SnapshotShared().size() == 1);
    Clear(kPluginA);
    CHECK(SnapshotShared().empty());                                           // a rebind's Clear drops it too
    TestDoubles::gameWindow = nullptr;
    CHECK(!IsKeyInputLive());
    TestDoubles::gameWindow = reinterpret_cast<HWND>(0x2000);
    CHECK(IsKeyInputLive());
    TestDoubles::gameWindow = nullptr;
}

// Press ledger and release pairing under the hold-back (A owns K and F7, B owns Ctrl+F7).
// A's K sits behind its own mode "editor"; B's Ctrl+F7 behind "camb".
static void PublishHold(HMODULE a, HMODULE b, bool editorOn, bool cambOn)
{
    using namespace Hooks::Input;
    auto v = std::make_shared<KeyHold::View>();
    v->tracked = { KeyHold::IdOf(a), KeyHold::IdOf(b) };
    v->names   = { "A", "B" };
    v->modes   = { {"editor", KeyHold::IdOf(a), editorOn, true, false}, {"camb", KeyHold::IdOf(b), cambOn, true, false} };
    v->uses    = { {KeyHold::IdOf(a), ComboId("K"), 0}, {KeyHold::IdOf(a), ComboId(EModKey::LeftMouseButton, EModKeyMod_None), 0},
                   {KeyHold::IdOf(b), ComboId("Ctrl+F7"), 1} };
    std::sort(v->uses.begin(), v->uses.end(), [](const KeyHold::Use& x, const KeyHold::Use& y) { return x.comboId < y.comboId; });
    KeyHold::Publish(v);
}

static void HoldPairing()
{
    using namespace Hooks::Input;
    Reset();
    ResetGate();
    const bool settingBefore = TestDoubles::holdKeysBack.load();
    TestDoubles::holdKeysBack = true;
    const HMODULE self = GetModuleHandleW(nullptr);
    const HMODULE b = GetModuleHandleW(L"kernel32.dll");
    PluginGuard::Track(self, "A");
    PluginGuard::Track(b, "B");
    Hooks::Input::RegisterKeybind(EModKey::K, EModKeyEvent::Pressed, OnGate);
    Hooks::Input::RegisterKeybind(EModKey::K, EModKeyEvent::Released, OnGate);
    Hooks::Input::RegisterKeybind(EModKey::LeftMouseButton, EModKeyEvent::Pressed, OnGate);
    Hooks::Input::RegisterKeybind(EModKey::LeftMouseButton, EModKeyEvent::Released, OnGate);
    const auto inB = reinterpret_cast<PluginKeybindComboCallback>(GetProcAddress(b, "GetCurrentProcessId"));
    Hooks::Input::RegisterKeybindCombo(EModKey::F7, EModKeyMod_Ctrl, EModKeyEvent::Pressed, inB);
    Hooks::Input::RegisterKeybindCombo(EModKey::F7, EModKeyMod_Ctrl, EModKeyEvent::Released, inB);
    Hooks::Input::RegisterKeybind(EModKey::F7, EModKeyEvent::Pressed, OnGate);
    Hooks::Input::RegisterKeybind(EModKey::F7, EModKeyEvent::Released, OnGate);

    // The mode goes off while the key is held: press and release both delivered.
    PublishHold(self, b, true, true);
    Press('K');
    PublishHold(self, b, false, true);
    Release('K');
    CHECK(g_gatePressed.load() == 1 && g_gateReleased.load() == 1);

    // A press that was held back gets no release, even after the mode comes on.
    ResetGate();
    Press('K');
    CHECK(g_gatePressed.load() == 0);
    PublishHold(self, b, true, true);
    Release('K');
    CHECK(g_gateReleased.load() == 0);
    Press('K');                                   // the next press is judged anew
    Release('K');
    CHECK(g_gatePressed.load() == 1 && g_gateReleased.load() == 1);

    // Focus lost while held: one release, and the real key-up adds nothing.
    ResetGate();
    Press('K');
    ProcessWindowMessage(WM_KILLFOCUS, 0, 0);
    CHECK(g_gatePressed.load() == 1 && g_gateReleased.load() == 1);
    ProcessWindowMessage(WM_KILLFOCUS, 0, 0);     // nothing is down any more
    Release('K');
    CHECK(g_gateReleased.load() == 1);
    Press('K');                                   // the next key-down starts over
    Release('K');
    CHECK(g_gatePressed.load() == 2 && g_gateReleased.load() == 2);

    // Focus lost after a held press: no release at all.
    ResetGate();
    PublishHold(self, b, false, true);
    Press('K');
    ProcessWindowMessage(WM_KILLFOCUS, 0, 0);
    Release('K');
    CHECK(g_gatePressed.load() == 0 && g_gateReleased.load() == 0);

    // The setting goes off between a held press and its release: still no release.
    PublishHold(self, b, false, true);
    Press('K');
    TestDoubles::holdKeysBack = false;
    Release('K');
    CHECK(g_gateReleased.load() == 0);

    // Setting off is dev.2: the press is delivered, a focus loss sends nothing, the key-up does.
    Press('K');
    ProcessWindowMessage(WM_KILLFOCUS, 0, 0);
    CHECK(g_gatePressed.load() == 1 && g_gateReleased.load() == 0);
    Release('K');
    CHECK(g_gateReleased.load() == 1);
    TestDoubles::holdKeysBack = true;

    // The second click of a double click is not sent; its verdict governs the release after it.
    ResetGate();
    PublishHold(self, b, true, true);
    ProcessWindowMessage(WM_LBUTTONDOWN, MK_LBUTTON, 0);
    ProcessWindowMessage(WM_LBUTTONUP, 0, 0);
    CHECK(g_gatePressed.load() == 1 && g_gateReleased.load() == 1);
    PublishHold(self, b, false, true);
    ProcessWindowMessage(WM_LBUTTONDBLCLK, MK_LBUTTON, 0);
    ProcessWindowMessage(WM_LBUTTONUP, 0, 0);
    CHECK(g_gatePressed.load() == 1 && g_gateReleased.load() == 1);

    // Ctrl+F7 held back from B must not silence A's plain F7, on the press or the release.
    ResetGate();
    PublishHold(self, b, true, false);            // camb off: B's Ctrl+F7 is held back
    SetKeyDown(VK_LCONTROL, true);
    Press(VK_F7);
    Release(VK_F7);
    CHECK(g_gatePressed.load() == 1 && g_gateReleased.load() == 1);
    // With camb on, B's exact bind claims the key again and A's plain F7 stands down.
    ResetGate();                                  // (it also lets go of every key)
    SetKeyDown(VK_LCONTROL, true);
    PublishHold(self, b, true, true);
    Press(VK_F7);
    Release(VK_F7);
    CHECK(g_gatePressed.load() == 0 && g_gateReleased.load() == 0);
    // The ledger decides the release: B's bind held at the press keeps A's release too.
    ResetGate();
    SetKeyDown(VK_LCONTROL, true);
    PublishHold(self, b, true, false);
    Press(VK_F7);
    PublishHold(self, b, true, true);
    Release(VK_F7);
    CHECK(g_gatePressed.load() == 1 && g_gateReleased.load() == 1);
    SetKeyDown(VK_LCONTROL, false);

    KeyHold::Publish(nullptr);
    Hooks::Input::ForgetModule(self);
    Hooks::Input::ForgetModule(b);
    PluginGuard::Untrack(b);
    PluginGuard::Untrack(self);
    TestDoubles::holdKeysBack = settingBefore;
}

// Blocking, the polled key and the wheel under the hold-back. A owns K, E, G and Ctrl+Wheel behind
// its mode "drone"; B owns a full takeover "editor" (so its own keys are never held).
static std::shared_ptr<Hooks::Input::KeyHold::View> BlockView(HMODULE a, HMODULE b, bool droneOn, bool editorOn)
{
    using namespace Hooks::Input;
    auto v = std::make_shared<KeyHold::View>();
    v->tracked = { KeyHold::IdOf(a), KeyHold::IdOf(b) };
    v->names   = { "A", "B" };
    v->modes   = { {"drone", KeyHold::IdOf(a), droneOn, true, false}, {"editor", KeyHold::IdOf(b), editorOn, true, true} };
    v->uses    = { {KeyHold::IdOf(a), ComboId("K"), 0}, {KeyHold::IdOf(a), ComboId("E"), 0}, {KeyHold::IdOf(a), ComboId("G"), 0},
                   {KeyHold::IdOf(a), ComboId("Ctrl+Wheel"), 0} };
    std::sort(v->uses.begin(), v->uses.end(), [](const KeyHold::Use& x, const KeyHold::Use& y) { return x.comboId < y.comboId; });
    if (editorOn) v->fullOn = { 1 };
    return v;
}

static void HoldBlockingPollWheel()
{
    using namespace Hooks::Input;
    Reset();
    const bool settingBefore = TestDoubles::holdKeysBack.load();
    TestDoubles::holdKeysBack = true;
    const HMODULE a = GetModuleHandleW(nullptr);
    const HMODULE b = GetModuleHandleW(L"kernel32.dll");
    const HMODULE c = GetModuleHandleW(L"user32.dll");   // a module no view names

    // Decision rows: E and G of A with the drone out, then with B's full takeover on.
    {
        const auto v = BlockView(a, b, false, false);
        CHECK(KeyHold::Judge(*v, KeyHold::IdOf(a), ComboId("E")).held);
        CHECK(KeyHold::Judge(*v, KeyHold::IdOf(a), ComboId("G")).held);
        CHECK(!KeyHold::Judge(*v, KeyHold::IdOf(b), ComboId("E")).held);
        const auto w = BlockView(a, b, true, true);
        CHECK(KeyHold::Judge(*w, KeyHold::IdOf(a), ComboId("E")).reason == KeyHold::Reason::Takeover);   // A's keys go to the editor
        CHECK(KeyHold::Judge(*w, KeyHold::IdOf(a), ComboId("G")).held);
        CHECK(!KeyHold::Judge(*w, KeyHold::IdOf(b), ComboId("E")).held);                                // the editor keeps its own
    }

    // ShouldBlock: A asks for K. Its owner string reads "<plugin>|<section>|<key>".
    Hooks::Input::SetComboBlocking("A|Controls|Take", "K", true);
    KeyHold::Publish(BlockView(a, b, true, false));
    CHECK(InputKeyBlocked("K"));                                          // delivered, so the game does not get it
    KeyHold::Publish(BlockView(a, b, false, false));
    CHECK(!InputKeyBlocked("K"));                                         // held back from A: the game gets the key
    CHECK(!Hooks::Input::ShouldBlock(EModKey::K, EModKeyMod_None, KeyHold::Current().get()));
    Hooks::Input::SetComboBlocking("B|Controls|Take", "K", true);
    CHECK(InputKeyBlocked("K"));                                          // B has no hold on it: still blocks
    Hooks::Input::SetComboBlocking("B|Controls|Take", "K", false);
    CHECK(!InputKeyBlocked("K"));
    TestDoubles::holdKeysBack = false;
    CHECK(InputKeyBlocked("K"));                                          // setting off: blocking as before
    TestDoubles::holdKeysBack = true;
    KeyHold::Publish(nullptr);
    CHECK(InputKeyBlocked("K"));                                          // no view yet: deliver, so block
    KeyHold::Publish(BlockView(a, b, true, true));
    Hooks::Input::SetComboBlocking("A|Controls|Take", "K", false);
    Hooks::Input::SetComboBlocking("C|Controls|Take", "K", true);        // a plugin the view does not name
    CHECK(InputKeyBlocked("K"));
    Hooks::Input::ForgetPluginBlocking("C");

    // IsKeyHeldFor: true while delivered, false the moment a mode takes the key.
    SetKeyDown('K', true);
    KeyHold::Publish(BlockView(a, b, true, false));
    CHECK(IsKeyHeldFor("K", a));
    KeyHold::Publish(BlockView(a, b, false, false));
    CHECK(!IsKeyHeldFor("K", a));                                        // follows the state at once
    KeyHold::Publish(BlockView(a, b, true, false));
    CHECK(IsKeyHeldFor("K", a));
    KeyHold::Publish(BlockView(a, b, true, true));                       // B's takeover is on
    CHECK(!IsKeyHeldFor("K", a));
    CHECK(IsKeyHeldFor("K", b));                                         // B's own keys stay
    CHECK(IsKeyHeldFor("K", c));                                         // a caller the view does not know
    CHECK(IsKeyHeldFor("K", nullptr));                                   // no caller known
    CHECK(IsKeyHeld("K"));
    TestDoubles::holdKeysBack = false;
    CHECK(IsKeyHeldFor("K", a));
    TestDoubles::holdKeysBack = true;
    SetKeyDown('K', false);
    CHECK(!IsKeyHeldFor("K", b));                                        // physical state still decides first

    // The wheel: sided modifiers fold together; the sideways wheel only yields to a full takeover.
    {
        const auto off = BlockView(a, b, false, false);
        const uint32_t ctrlR = PluginWheelMod_RightCtrl;
        CHECK(KeyHold::JudgeWheel(*off, KeyHold::IdOf(a), WheelComboId(EModKeyMod_Ctrl), false).held);
        CHECK(!KeyHold::JudgeWheel(*BlockView(a, b, true, false), KeyHold::IdOf(b), WheelComboId(EModKeyMod_Ctrl), false).held);   // B never declared it: an ordinary mode holds nothing
        CHECK(KeyHold::FoldWheelMods(ctrlR) == EModKeyMod_Ctrl && KeyHold::FoldWheelMods(PluginWheelMod_LeftCtrl) == EModKeyMod_Ctrl);
        CHECK(KeyHold::FoldWheelMods(PluginWheelMod_Alt | PluginWheelMod_LeftWin) == EModKeyMod_Alt);
        KeyHold::Publish(off);
        CHECK(KeyHold::JudgeWheelFor(off.get(), a, PluginWheelMod_RightCtrl, false).held);
        CHECK(KeyHold::JudgeWheelFor(off.get(), a, PluginWheelMod_LeftCtrl, false).held);
        CHECK(!KeyHold::JudgeWheelFor(off.get(), a, PluginWheelMod_LeftShift, false).held);   // another combination
        CHECK(!KeyHold::JudgeWheelFor(off.get(), a, PluginWheelMod_LeftCtrl, true).held);     // sideways: own mode does not hold it
        CHECK(!KeyHold::JudgeWheelFor(off.get(), c, PluginWheelMod_LeftCtrl, false).held);
        const auto full = BlockView(a, b, true, true);
        CHECK(KeyHold::JudgeWheelFor(full.get(), a, PluginWheelMod_LeftCtrl, true).held);     // a full takeover holds it
        CHECK(KeyHold::JudgeWheelFor(full.get(), a, PluginWheelMod_None, false).held);
        CHECK(!KeyHold::JudgeWheelFor(full.get(), b, PluginWheelMod_LeftCtrl, true).held);
        // A's own mode is off and B's takeover is on: the sideways wheel still yields to the takeover,
        // the ordinary wheel is reported as A's own mode being off.
        const auto both = BlockView(a, b, false, true);
        CHECK(KeyHold::JudgeWheelFor(both.get(), a, PluginWheelMod_LeftCtrl, true).held);
        CHECK(KeyHold::JudgeWheelFor(both.get(), a, PluginWheelMod_LeftCtrl, true).reason == KeyHold::Reason::Takeover);
        CHECK(KeyHold::JudgeWheelFor(both.get(), a, PluginWheelMod_LeftCtrl, false).reason == KeyHold::Reason::OwnModeOff);
        CHECK(!KeyHold::JudgeWheelFor(both.get(), b, PluginWheelMod_LeftCtrl, true).held);
        TestDoubles::holdKeysBack = false;
        CHECK(!KeyHold::JudgeWheelFor(off.get(), a, PluginWheelMod_LeftCtrl, false).held);   // setting off delivers
        TestDoubles::holdKeysBack = true;
    }

    Hooks::Input::ForgetPluginBlocking("A");
    Hooks::Input::ForgetPluginBlocking("B");
    KeyHold::Publish(nullptr);
    TestDoubles::holdKeysBack = settingBefore;
}

// A mode that is not a full takeover holds a key only from a mod that declared that same key.
// PluginA's mode "drone" is on and declares Escape, Q, LeftShift and LeftControl; PluginB declares
// nothing; PluginC declares Escape in a live mode of its own and Q for always; PluginD owns a full takeover.
static Hooks::Input::KeyHold::View HoldUndeclaredView(bool fullOn)
{
    using namespace Hooks::Input;
    constexpr uint64_t kA = 1, kB = 2, kC = 3, kD = 4;
    KeyHold::View v;
    v.tracked = { kA, kB, kC, kD };
    v.modes = { {"drone", kA, true, true, false},                   // 0 ordinary, on
                {"panel", kC, true, true, false},                   // 1 PluginC's own live mode
                {"editor", kD, fullOn, true, true} };               // 2 a full takeover
    v.uses = { {kA, ComboId("Escape"), 0}, {kA, ComboId("Q"), 0}, {kA, ComboId("LeftShift"), 0}, {kA, ComboId("LeftControl"), 0},
               {kC, ComboId("Escape"), 1}, {kC, ComboId("Q"), -1} };
    std::sort(v.uses.begin(), v.uses.end(), [](const KeyHold::Use& x, const KeyHold::Use& y) { return x.comboId < y.comboId; });
    if (fullOn) v.fullOn = { 2 };
    return v;
}

static void HoldUndeclaredRules()
{
    using namespace Hooks::Input;
    constexpr uint64_t kB = 2, kC = 3;
    const KeyHold::View v = HoldUndeclaredView(false);
    // PluginB never declared these keys: the drone mode takes none of them from it.
    CHECK(!KeyHold::Judge(v, kB, ComboId("Escape")).held);
    CHECK(!KeyHold::Judge(v, kB, ComboId("Q")).held);
    CHECK(!KeyHold::Judge(v, kB, ComboId("LeftShift")).held);
    CHECK(!KeyHold::Judge(v, kB, ComboId("LeftControl")).held);
    // PluginC declared Q for always: the drone mode still holds it (a declared key behaves as before).
    CHECK(KeyHold::Judge(v, kC, ComboId("Q")).held && KeyHold::Judge(v, kC, ComboId("Q")).reason == KeyHold::Reason::Takeover);
    // PluginC's Escape sits in a live mode of its own that the drone mode does not beat: delivered.
    CHECK(!KeyHold::Judge(v, kC, ComboId("Escape")).held);
    // A key PluginC never declared still reaches it.
    CHECK(!KeyHold::Judge(v, kC, ComboId("LeftShift")).held);
}

static void HoldUndeclaredFullTakeover()
{
    using namespace Hooks::Input;
    constexpr uint64_t kA = 1, kB = 2, kD = 4;
    const KeyHold::View v = HoldUndeclaredView(true);
    // A full takeover still holds keys from a mod that declared nothing, whatever the combination.
    CHECK(KeyHold::Judge(v, kB, ComboId("Escape")).held && KeyHold::Judge(v, kB, ComboId("Escape")).reason == KeyHold::Reason::Takeover);
    CHECK(KeyHold::Judge(v, kB, ComboId("LeftShift")).held);
    CHECK(KeyHold::Judge(v, kB, ComboId("F9")).held);
    CHECK(KeyHold::Judge(v, kA, ComboId("Q")).held);
    CHECK(!KeyHold::Judge(v, kD, ComboId("Escape")).held);              // its owner keeps its keys
}

static void HoldUndeclaredDelivered()
{
    using namespace Hooks::Input;
    Reset();
    ResetGate();
    const bool settingBefore = TestDoubles::holdKeysBack.load();
    TestDoubles::holdKeysBack = true;
    const HMODULE a = GetModuleHandleW(L"kernel32.dll");     // owns the drone mode
    const HMODULE b = GetModuleHandleW(nullptr);             // never declared a key
    constexpr uint64_t kC = 3, kD = 4;
    PluginGuard::Track(b, "B");                              // the callbacks below belong to it
    auto publish = [&](bool fullOn, bool droneOn)
    {
        KeyHold::View v;
        v.tracked = { KeyHold::IdOf(a), KeyHold::IdOf(b), kC, kD };
        v.names   = { "A", "B", "C", "D" };
        v.modes   = { {"drone", KeyHold::IdOf(a), droneOn, true, false}, {"editor", kD, fullOn, true, true} };
        v.uses    = { {KeyHold::IdOf(a), ComboId("Escape"), 0}, {KeyHold::IdOf(a), ComboId("LeftShift"), 0},
                      {KeyHold::IdOf(a), ComboId("LeftControl"), 0} };
        std::sort(v.uses.begin(), v.uses.end(), [](const KeyHold::Use& x, const KeyHold::Use& y) { return x.comboId < y.comboId; });
        if (fullOn) v.fullOn = { 1 };
        KeyHold::Publish(std::make_shared<KeyHold::View>(std::move(v)));
    };
    Hooks::Input::RegisterKeybind(EModKey::Escape, EModKeyEvent::Pressed, OnGate);
    Hooks::Input::RegisterKeybind(EModKey::Escape, EModKeyEvent::Released, OnGate);

    // The press path: Escape reaches the mod that never declared it, press and release.
    publish(false, true);
    Press(VK_ESCAPE);
    Release(VK_ESCAPE);
    CHECK(g_gatePressed.load() == 1 && g_gateReleased.load() == 1);

    // The blocking path: its Escape bind still stops the game's Escape.
    Hooks::Input::SetComboBlocking("B|Controls|Close", "Escape", true);
    CHECK(InputKeyBlocked("Escape"));
    Hooks::Input::SetComboBlocking("B|Controls|Close", "Escape", false);

    // The held-key path: the drone declares LeftShift and LeftControl, the mod reading them did not.
    SetKeyDown(VK_LSHIFT, true);
    SetKeyDown(VK_LCONTROL, true);
    CHECK(IsKeyHeldFor("LeftShift", b));
    CHECK(IsKeyHeldFor("LeftControl", b));
    CHECK(IsKeyHeld("LeftShift"));                                       // no caller known
    SetKeyDown(VK_LSHIFT, false);
    SetKeyDown(VK_LCONTROL, false);
    CHECK(!IsKeyHeldFor("LeftShift", b));                                // physical state still decides first

    // A full takeover still holds the press and the held-key read from it.
    ResetGate();
    publish(true, true);
    Press(VK_ESCAPE);
    Release(VK_ESCAPE);
    CHECK(g_gatePressed.load() == 0 && g_gateReleased.load() == 0);
    SetKeyDown(VK_LSHIFT, true);
    CHECK(!IsKeyHeldFor("LeftShift", b));
    SetKeyDown(VK_LSHIFT, false);

    // The drone's own mode off still holds the drone's own keys.
    publish(false, false);
    SetKeyDown(VK_LSHIFT, true);
    CHECK(!IsKeyHeldFor("LeftShift", a));
    CHECK(IsKeyHeldFor("LeftShift", b));
    SetKeyDown(VK_LSHIFT, false);

    Hooks::Input::ForgetModule(b);
    PluginGuard::Untrack(b);
    KeyHold::Publish(nullptr);
    TestDoubles::holdKeysBack = settingBefore;
}

// Callbacks that act on the table from inside a delivery.
struct ModeCtx { bool called = false; bool freed = false; };
static void OnModeKillsB(const char*, bool, void* ctx)
{
    // Unregisters the other callback and frees what it would have been given.
    ModeCtx* other = static_cast<ModeCtx*>(ctx);
    Hooks::Input::KeyModes::UnregisterChanged(&OnMode, other);
    other->freed = true;
}
static void OnModeProbe(const char*, bool, void* ctx)
{
    ModeCtx* c = static_cast<ModeCtx*>(ctx);
    if (c->freed) ++g_failed;   // ran on a freed userData
    c->called = true;
}
static void OnModeReenters(const char*, bool, void*)
{
    using namespace Hooks::Input::KeyModes;
    Set(kPluginA, "re2", true);                   // queued for the next tick
    Declare(kPluginA, "re3", "Third");
    UnregisterChanged(&OnModeReenters, nullptr);  // itself
    Tick();                                       // inside a delivery: does nothing
    g_modeCalls.push_back("reentered");
}
static void OnModeFaults(const char*, bool, void*) { *static_cast<volatile int*>(nullptr) = 1; }   // a hardware fault, which the guard contains (a C++ throw is swallowed by the delivery)
static std::vector<std::string> g_starCalls;
static void OnModeStar(const char* mode, bool on, void*) { g_starCalls.push_back(std::string(mode) + (on ? "+" : "-")); }

// A callback registered while its mode is already on hears it once, on the next tick.
static void KeyModeLateSubscriber()
{
    using namespace Hooks::Input::KeyModes;
    Declare(kPluginA, "late", "Late");
    Declare(kPluginA, "late.off", "Off one");
    Set(kPluginA, "late", true);
    Tick();
    g_modeCalls.clear();
    g_starCalls.clear();
    RegisterChanged("late", OnMode, nullptr);
    RegisterChanged("late.off", OnMode, nullptr);       // not on: nothing to tell
    RegisterChanged("*", OnModeStar, nullptr);          // "*" hears changes only
    CHECK(g_modeCalls.empty());
    Tick();
    CHECK(g_modeCalls.size() == 1 && g_modeCalls[0] == "late+");
    CHECK(g_starCalls.empty());
    Tick();
    CHECK(g_modeCalls.size() == 1);                     // once
    Set(kPluginA, "late", false);
    Tick();
    CHECK(g_modeCalls.size() == 2 && g_modeCalls[1] == "late-" && Heard("late-"));
    CHECK(g_starCalls.size() == 1 && g_starCalls[0] == "late-");
    // Registered in the same tick the mode flips on: told once, not twice.
    g_modeCalls.clear();
    UnregisterChanged(&OnMode, nullptr);
    RegisterChanged("late", OnMode, nullptr);
    Set(kPluginA, "late", true);
    Tick();
    CHECK(g_modeCalls.size() == 1 && g_modeCalls[0] == "late+");
    UnregisterChanged(&OnMode, nullptr);
    UnregisterChanged(&OnModeStar, nullptr);
    Hooks::Input::ForgetModule(kPluginA);
    Tick();
}

// One callback unregisters another in the same batch and frees its data: the other is not called.
static void KeyModeUnregisterInsideCallback()
{
    using namespace Hooks::Input::KeyModes;
    Declare(kPluginA, "u1", "One");
    Declare(kPluginA, "u2", "Two");
    ModeCtx second;
    RegisterChanged("u1", &OnModeKillsB, &second);      // runs first: modes go in name order
    RegisterChanged("u2", &OnMode, &second);            // the one that is unregistered
    ModeCtx probe;
    RegisterChanged("u2", &OnModeProbe, &probe);        // still registered: runs
    Set(kPluginA, "u1", true);
    Set(kPluginA, "u2", true);
    g_modeCalls.clear();
    Tick();
    CHECK(second.freed && g_modeCalls.empty());         // OnMode on u2 never ran
    CHECK(probe.called);
    UnregisterChanged(&OnModeKillsB, &second);
    UnregisterChanged(&OnModeProbe, &probe);
    Hooks::Input::ForgetModule(kPluginA);
    Tick();
}

// A callback may set modes, declare, unregister itself and ask for a tick.
static void KeyModeReentrantCallback()
{
    using namespace Hooks::Input::KeyModes;
    Declare(kPluginA, "re1", "R1");
    Declare(kPluginA, "re2", "R2");
    RegisterChanged("re1", &OnModeReenters, nullptr);
    g_modeCalls.clear();
    Set(kPluginA, "re1", true);
    Tick();
    CHECK(g_modeCalls.size() == 1 && g_modeCalls[0] == "reentered");
    CHECK(IsActive("re2", nullptr));                    // the Set inside the callback took
    Tick();
    CHECK(g_modeCalls.size() == 1);                     // and it unregistered itself
    Set(kPluginA, "re1", false);
    Tick();
    CHECK(g_modeCalls.size() == 1);
    Hooks::Input::ForgetModule(kPluginA);
    Tick();
}

// A plugin's callbacks go when its module leaves; a menu callback stops asking for the menu read.
static void KeyModeForgetModuleDropsCallbacks()
{
    using namespace Hooks::Input::KeyModes;
    const HMODULE self = GetModuleHandleW(nullptr);       // OnMode lives in the test program
    Declare(kPluginA, "fg", "Forgotten");
    PluginGuard::Track(self, "T");
    RegisterChanged("fg", &OnMode, nullptr);
    RegisterChanged("menu.map", &OnMode, nullptr);
    CHECK(MenuReadWanted());
    g_modeCalls.clear();
    Hooks::Input::ForgetModule(self);
    CHECK(!MenuReadWanted());
    Set(kPluginA, "fg", true);
    Tick();
    CHECK(g_modeCalls.empty());                            // the callback is gone
    PluginGuard::Untrack(self);
    Hooks::Input::ForgetModule(kPluginA);
    Tick();
}

// A plugin switched off after a fault loses its modes on the next tick.
static void KeyModeFaultedPluginDropped()
{
    using namespace Hooks::Input::KeyModes;
    const HMODULE self = GetModuleHandleW(nullptr);
    PluginGuard::Track(self, "T");
    CHECK(Declare(self, "flt", "Faulty") == Result::Ok && Set(self, "flt", true) == Result::Ok);
    RegisterChanged("flt", &OnModeFaults, nullptr);
    Tick();                                                // delivers "on": the callback faults and the plugin is switched off
    CHECK(PluginGuard::IsOff(self));
    CHECK(IsActive("flt", nullptr));
    Tick();                                                // the next tick drops its state
    CHECK(!IsActive("flt", nullptr));
    UnregisterChanged(&OnModeFaults, nullptr);
    PluginGuard::Untrack(self);
    Hooks::Input::ForgetModule(self);
    Tick();
}

// Two threads switch a mode, readers ask and take snapshots, the game thread ticks:
// nothing faults and the last state delivered is the one the table ends in.
static void KeyModeAnyThread()
{
    using namespace Hooks::Input::KeyModes;
    Declare(kPluginA, "th", "Threads");
    g_modeCalls.clear();
    RegisterChanged("th", &OnMode, nullptr);
    std::atomic<bool> stop{ false };
    std::atomic<long> reads{ 0 };
    std::thread writer([&] { for (int i = 0; i < 4000; ++i) Set(kPluginA, "th", (i & 1) != 0); });
    std::thread readers[2];
    for (auto& t : readers)
        t = std::thread([&] {
            do { IsActive("th", nullptr); Snapshot(); Revision(); ++reads; } while (!stop.load());
        });
    for (int i = 0; i < 400; ++i) Tick();
    writer.join();
    stop = true;
    for (auto& t : readers) t.join();
    Set(kPluginA, "th", true);
    Tick();
    CHECK(reads.load() > 0);
    CHECK(!g_modeCalls.empty() && g_modeCalls.back() == "th+" && IsActive("th", nullptr));
    Set(kPluginA, "th", false);
    Tick();
    CHECK(g_modeCalls.back() == "th-");
    UnregisterChanged(&OnMode, nullptr);
    Hooks::Input::ForgetModule(kPluginA);
    Tick();
}

// A bare re-declare keeps the label and does not move the revision; a changed label does.
static void KeyModeRedeclare()
{
    using namespace Hooks::Input::KeyModes;
    const auto label = [](const char* name) { for (const auto& m : Snapshot()) if (m.name == name) return m.label; return std::string("?"); };
    Declare(kPluginA, "rd.child", "Child");
    CHECK(label("rd") == "rd");                          // the implicit parent has no label
    CHECK(Declare(kPluginA, "rd", "Parent") == Result::Ok && label("rd") == "Parent");
    const uint32_t rev = Revision();
    CHECK(Declare(kPluginA, "rd", nullptr) == Result::Ok && label("rd") == "Parent" && Revision() == rev);
    CHECK(Declare(kPluginA, "rd", "Parent") == Result::Ok && Revision() == rev);
    CHECK(Declare(kPluginA, "rd", "Renamed") == Result::Ok && label("rd") == "Renamed" && Revision() != rev);
    Hooks::Input::ForgetModule(kPluginA);
    // Another plugin that takes the same root name after the first left does not inherit its labels.
    CHECK(Declare(kPluginB, "rd.child", "Mine") == Result::Ok && label("rd") == "rd");
    Hooks::Input::ForgetModule(kPluginB);
}

// ---------------------------------------------------------------------------
// The loader's own keys (the window and the console): read from the settings
// file, registered once, rebound live, written once.
// ---------------------------------------------------------------------------
namespace LK = Hooks::Input::LoaderKeys;

static int g_windowKey  = 0;
static int g_consoleKey = 0;
static std::string g_heardWindow;
static void OnWindowKey(EModKey, EModKeyEvent)  { ++g_windowKey; }
static void OnConsoleKey(EModKey, EModKeyEvent) { ++g_consoleKey; }
static void HearWindow(const char* combo)       { g_heardWindow = combo; }

// A settings file the test makes in the temp folder: `window` and `console` are
// the text of the two OpenKey values, null for a setting left out.
static std::wstring MakeIni(const char* window, const char* console)
{
    wchar_t dir[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, dir);
    std::wstring path = std::wstring(dir) + L"loader_keys_test_" + std::to_wstring(GetCurrentProcessId()) + L".ini";
    DeleteFileW(path.c_str());
    WritePrivateProfileStringW(L"Other", L"Value", L"1", path.c_str());
    auto put = [&](const wchar_t* section, const char* text)
    {
        if (text)
            WritePrivateProfileStringW(section, L"OpenKey", std::wstring(text, text + strlen(text)).c_str(), path.c_str());
    };
    put(L"UI", window);
    put(L"Console", console);
    return path;
}

static std::string IniValue(const std::wstring& path, const wchar_t* section)
{
    wchar_t buf[64] = {};
    GetPrivateProfileStringW(section, L"OpenKey", L"(none)", buf, 64, path.c_str());
    return std::string(buf, buf + wcslen(buf));
}

static void Fire(int vk)
{
    Reset();
    Press(vk);
    Release(vk);
}

static void LoaderKeysDefaults()
{
    // A settings file without the two settings behaves as it always did.
    const std::wstring ini = MakeIni(nullptr, nullptr);
    const int warns = TestDoubles::warnCount;
    g_windowKey = g_consoleKey = 0;
    LK::Init(LK::Which::Overlay, ini.c_str(), OnWindowKey, nullptr);
    LK::Init(LK::Which::Console, ini.c_str(), OnConsoleKey, nullptr);
    CHECK(LK::Current(LK::Which::Overlay) == "F2");
    CHECK(LK::Current(LK::Which::Console) == "Tilde");
    CHECK(LK::CurrentKey(LK::Which::Overlay) == EModKey::F2);
    CHECK(TestDoubles::warnCount == warns);               // a missing setting is no warning
    Fire(VK_F2);
    CHECK(g_windowKey == 1 && g_consoleKey == 0);
    Fire(VK_OEM_3);
    CHECK(g_consoleKey == 1);
    CHECK(IniValue(ini, L"UI") == "(none)");             // nothing is written just by starting
    DeleteFileW(ini.c_str());
}

static void LoaderKeysReadSettings()
{
    // The names the loader has always read; any spelling the registry reads.
    const std::wstring ini = MakeIni("f6", "ctrl + f1");
    g_heardWindow.clear();
    LK::Init(LK::Which::Overlay, ini.c_str(), OnWindowKey, &HearWindow);
    LK::Init(LK::Which::Console, ini.c_str(), OnConsoleKey, nullptr);
    CHECK(LK::Current(LK::Which::Overlay) == "F6");
    CHECK(LK::Current(LK::Which::Console) == "Ctrl+F1");
    CHECK(LK::CurrentKey(LK::Which::Console) == EModKey::F1);
    CHECK(g_heardWindow == "F6");                         // the consumer hears the key it starts with
    g_windowKey = 0;
    Fire(VK_F2);
    CHECK(g_windowKey == 0);                              // F2 no longer opens the window
    Fire(VK_F6);
    CHECK(g_windowKey == 1);
    DeleteFileW(ini.c_str());
}

static void LoaderKeysInvalidFallsBack()
{
    const std::wstring ini = MakeIni("Banana", "Ctrl+");
    const int warns = TestDoubles::warnCount;
    LK::Init(LK::Which::Overlay, ini.c_str(), OnWindowKey, nullptr);
    CHECK(TestDoubles::warnCount == warns + 1);           // one line for the one bad value
    CHECK(LK::Current(LK::Which::Overlay) == "F2");
    LK::Init(LK::Which::Console, ini.c_str(), OnConsoleKey, nullptr);
    CHECK(TestDoubles::warnCount == warns + 2);
    CHECK(LK::Current(LK::Which::Console) == "Tilde");
    g_windowKey = 0;
    Fire(VK_F2);
    CHECK(g_windowKey == 1);                              // the default still works
    CHECK(IniValue(ini, L"UI") == "Banana");              // the file is left as the player wrote it
    DeleteFileW(ini.c_str());
}

static void LoaderKeysRebindMovesTheKey()
{
    const std::wstring ini = MakeIni(nullptr, nullptr);
    g_heardWindow.clear();
    LK::Init(LK::Which::Overlay, ini.c_str(), OnWindowKey, &HearWindow);
    const int warns = TestDoubles::warnCount;

    CHECK(!LK::Rebind(LK::Which::Overlay, "Banana"));    // not a key: nothing changes
    CHECK(LK::Current(LK::Which::Overlay) == "F2" && IniValue(ini, L"UI") == "(none)");

    const uint32_t before = Hooks::Input::GetRegistrationRevision();
    CHECK(LK::Rebind(LK::Which::Overlay, "shift+f6"));
    CHECK(Hooks::Input::GetRegistrationRevision() != before);   // the page sees it change
    CHECK(LK::Current(LK::Which::Overlay) == "Shift+F6");
    CHECK(g_heardWindow == "Shift+F6");
    CHECK(IniValue(ini, L"UI") == "Shift+F6");            // written once, in the registry's spelling

    std::vector<Hooks::Input::RegistrationInfo> list;
    Hooks::Input::EnumerateRegistrations(list);
    int mine = 0;
    for (const auto& r : list)
        if (r.callbackId == reinterpret_cast<uintptr_t>(&OnWindowKey))
        {
            ++mine;
            CHECK(r.combo == "Shift+F6" && r.ownerPlugin.empty());   // one registration, the loader's own
        }
    CHECK(mine == 1);

    g_windowKey = 0;
    Fire(VK_F2);
    CHECK(g_windowKey == 0);                              // the old key is free
    Reset();
    SetKeyDown(VK_LSHIFT, true);
    Press(VK_F6);
    Release(VK_F6);
    SetKeyDown(VK_LSHIFT, false);
    CHECK(g_windowKey == 1);                              // the new one works at once

    const uint32_t same = Hooks::Input::GetRegistrationRevision();
    CHECK(LK::Rebind(LK::Which::Overlay, "Shift+F6"));    // the same key again changes nothing
    CHECK(Hooks::Input::GetRegistrationRevision() == same);
    CHECK(TestDoubles::warnCount == warns);

    // A click is no key for the window: one stray click in the capture box would make every click toggle it.
    CHECK(!LK::Rebind(LK::Which::Overlay, "LeftMouseButton") && !LK::Rebind(LK::Which::Overlay, "Ctrl+RightMouseButton"));
    CHECK(LK::Current(LK::Which::Overlay) == "Shift+F6" && IniValue(ini, L"UI") == "Shift+F6");

    // And a later start reads what was saved.
    LK::Init(LK::Which::Overlay, ini.c_str(), OnWindowKey, nullptr);
    CHECK(LK::Current(LK::Which::Overlay) == "Shift+F6");

    // The two settings are found by their section and key, nothing else.
    LK::Which which = LK::Which::Overlay;
    CHECK(LK::Find("Console", "OpenKey", &which) && which == LK::Which::Console);
    CHECK(LK::Find("UI", "OpenKey", &which) && which == LK::Which::Overlay);
    CHECK(!LK::Find("UI", "Enabled", &which) && !LK::Find("Other", "OpenKey", &which));

    // Let go of the registrations so later tests see an empty registry.
    LK::Init(LK::Which::Overlay, nullptr, nullptr, nullptr);
    LK::Init(LK::Which::Console, nullptr, nullptr, nullptr);
    DeleteFileW(ini.c_str());
}

int main()
{
    RunTest("IsGameThread: false on every thread before the first tick", GameThreadBeforeFirstTick);
    RunTest("IsGameThread: true only on the thread that ticks", GameThreadAfterTick);

    RunTest("IsKeyHeld: single keys", SingleKey);
    RunTest("IsKeyHeld: modifier chords", ModifierChords);
    RunTest("IsKeyHeld: Shift+K with Ctrl also held", ExtraModifierHeld);
    RunTest("IsKeyHeld: a modifier bound as a plain key", ModifierAsKey);
    RunTest("IsKeyHeld: mouse buttons", MouseButtons);
    RunTest("IsKeyHeld: swapped mouse buttons", SwappedMouseButtons);
    RunTest("IsKeyHeld: Tilde follows the keyboard layout", TildeFollowsLayout);
    RunTest("IsKeyHeld: unknown names", UnknownNames);
    RunTest("IsKeyHeld: no focus", NoFocus);
    RunTest("IsKeyHeld: no game window yet", NullWindow);
    RunTest("IsKeyHeld: a key pressed while typing", PressedWhileTyping);
    RunTest("IsKeyHeld: a key held before typing", HeldBeforeTyping);
    RunTest("IsKeyHeld: a key released during a keybind capture", ReleasedDuringCapture);
    RunTest("IsKeyHeld: Escape, typing-exempt keys and mouse buttons", TypingExemptions);
    RunTest("IsKeyHeld: a key with a keybind", KeybindAndPollAgree);
    RunTest("IsKeyHeld: a key nobody watches skips the scan", UnwatchedKeySkipsTheScan);
    RunTest("IsKeyHeld: allocates nothing", AllocatesNothing);
    RunTest("IsKeyHeld: any thread", AnyThread);
    RunTest("InputArbitration: plugin windows are exclusive only off the cursor screens", ExclusiveCapture);
    RunTest("InputArbitration: widgets take the mouse over cursor screens by opt-in and menu hover", WidgetClickThrough);
    RunTest("InputArbitration: a text field owns the keyboard in the shared modes", SharedKeyboard);
    RunTest("InputArbitration: a release reaches the game for a press it saw", ReleasePassthrough);
    RunTest("InputArbitration: a text field's keys stay kept, a held key still gets its release", ReleasePassthroughTextField);
    RunTest("InputKey: a key's UE name finds that key", KeyNameResolvesToItself);
    RunTest("InputKey: names without a mod key are never blocked", NamesWithoutAModKey);
    RunTest("InputKey: the wheel survives a blocked LeftControl", WheelWithBlockedControl);
    RunTest("InputKey: a held blocked key does not block another key", BlockedKeyHeldOtherPressed);
    RunTest("InputKey: a blocking combo needs its own modifiers", BlockingComboModifiers);
    RunTest("ForgetPluginBlocking: an unloading plugin's blocking goes", ForgetPluginBlockingDropsItsOwners);
    RunTest("Deny: no key press, releases still arrive", DeniedPluginHearsReleasesOnly);
    RunTest("Deny: a denied exact bind shadows nothing", DeniedExactBindShadowsNothing);
    RunTest("Deny: no key taken from the game", DeniedPluginBlocksNoKey);
    RunTest("Deny: a long plugin name matches whole", DeniedLongName);
    RunTest("Deny: no held key inside a denied mod's call", DeniedPluginPollsNoHeldKey);
    RunTest("UELog: percent signs reach the engine escaped", UELogEscapesPercent);
    RunTest("ForgetModule: an unloading plugin's keybinds go",ForgetModuleDropsItsKeybinds);
    RunTest("UpdateKeybindByName: one match moves", UpdateByNameOneMatchMoves);
    RunTest("UpdateKeybindByName: one callback on press and release moves both", UpdateByNameOneCallbackPressAndRelease);
    RunTest("UpdateKeybindByName: two same-combo keys of a plugin move none, one warning", UpdateByNameTwoMatchesMoveNone);
    RunTest("UpdateKeybindByName: another plugin's key on the combo is left alone", UpdateByNameLeavesOtherPlugins);
    RunTest("ForgetModule: an unloading plugin's game-thread tasks go", ForgetModuleDropsItsGameThreadTasks);
    RunTest("DeclaredKeys: the same combination in other spellings is one entry", DeclaredKeysCollapse);
    RunTest("DeclaredKeys: Clear and unload take only that plugin's entries", DeclaredKeysClearAndUnload);
    RunTest("DeclaredKeys: empty, long and too many are refused, warned once", DeclaredKeysLimits);
    RunTest("DeclaredKeys: only the registry's key names, wheel and click words", DeclaredKeysNeedRegistryNames);
    RunTest("DeclaredKeys: the owner is the tracked plugin the call came from", DeclareOwnerIsATrackedPlugin);
    RunTest("Keys listing: blocking by combination, unknown declared owner", ListingReadsBlockingAndOwners);
    RunTest("Keys listing: the revision moves on every change", RegistrationRevisionMoves);
    RunTest("KeyModes: names, parents, root kinds", KeyModeNames);
    RunTest("KeyModes: owners, shared and loader names", KeyModeOwnership);
    RunTest("KeyModes: parents count on, siblings exclude", KeyModeParentsAndSiblings);
    RunTest("KeyModes: shared roots are on while any reporter or child is", KeyModeSharedRoots);
    RunTest("KeyModes: changes arrive on the tick, unload clears", KeyModeCallbacksAndUnload);
    RunTest("KeyModes: the loader's own modes from the UI bits", KeyModeLoaderState);
    RunTest("KeyModes: a declared use carries its mode", KeyModeDeclaredUse);
    RunTest("KeyModes: which uses of one combo can overlap and who wins", KeyModeRules);
    RunTest("KeyHold: the hold-back decision table", KeyHoldRules);
    RunTest("KeyHold: full takeover, shared keys, reserved name, live input", KeyHoldDeclarations);
    RunTest("KeyHold: combination ids, the view is rebuilt only on a change", KeyHoldView);
    RunTest("KeyHold: the first mode report off reaches the view", KeyHoldFirstOffPublished);
    RunTest("KeyHold: the ledger pairs releases with presses, focus loss releases once", HoldPairing);
    RunTest("KeyHold: blocking, polled keys and the wheel follow the verdict", HoldBlockingPollWheel);
    RunTest("KeyHold: an ordinary mode holds nothing from a mod that never declared the key", HoldUndeclaredRules);
    RunTest("KeyHold: a full takeover still holds keys a mod never declared", HoldUndeclaredFullTakeover);
    RunTest("KeyHold: undeclared keys are delivered, blocked and read as held", HoldUndeclaredDelivered);
    RunTest("KeyModes: a callback registered while its mode is on hears it once", KeyModeLateSubscriber);
    RunTest("KeyModes: a callback unregistered by an earlier one is not called", KeyModeUnregisterInsideCallback);
    RunTest("KeyModes: a callback may set, declare, unregister and tick", KeyModeReentrantCallback);
    RunTest("KeyModes: an unloading plugin's callbacks go", KeyModeForgetModuleDropsCallbacks);
    RunTest("KeyModes: a faulted plugin loses its modes", KeyModeFaultedPluginDropped);
    RunTest("KeyModes: any thread", KeyModeAnyThread);
    RunTest("KeyModes: a bare re-declare keeps the label", KeyModeRedeclare);
    RunTest("UIState: mask filter, once per change", UIStateMaskAndOncePerChange);
    RunTest("UIState: first comparison is against 0", UIStateFirstComparisonIsAgainstZero);
    RunTest("UIState: duplicate registration ignored", UIStateDuplicateIgnored);
    RunTest("UIState: unregister inside a callback", UIStateUnregisterInsideCallback);
    RunTest("UIState: an unloading plugin's callbacks go", UIStateForgetModule);
    RunTest("UIState: menu read runs only on demand", UIStateMenuReadDemand);
    RunTest("UIState: menu bits stay set while a screen closes", UIStateMenuBits);
    RunTest("UIState: build menu open needs the cursor flag", UIStateBuildMenuOpen);
    RunTest("UIState: a throwing callback does not stop the rest", UIStateThrowingCallback);
    RunTest("PluginTiming: per-frame average, max, reset on load and unload", PluginTimingMath);
    RunTest("LoaderKeys: no settings means F2 and Tilde, as before", LoaderKeysDefaults);
    RunTest("LoaderKeys: the loader's own settings are read", LoaderKeysReadSettings);
    RunTest("LoaderKeys: a value that is not a key falls back and warns once", LoaderKeysInvalidFallsBack);
    RunTest("LoaderKeys: a rebind moves the key at once and writes once", LoaderKeysRebindMovesTheKey);
    // Last: DisableMenuRead lasts for the process.
    RunTest("UIState: DisableMenuRead stops the menu read", UIStateMenuReadDisabled);

    printf("\n%d checks, %d failed\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
