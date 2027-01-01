// Stand-ins for what keybind_registry.cpp reaches out to, so the test runs as
// a plain console program with no game, no overlay and no plugin DLLs.
#include "test_doubles.h"
#include "plugins/plugin_manager.h"
#include "logging/logger.h"
#include "hooks/hook_broker.h"
#include "UI/global_settings.h"

namespace TestDoubles
{
    namespace
    {
        std::atomic<bool> g_down[256] = {};
    }

    std::atomic<HWND> foreground{ nullptr };
    std::atomic<HWND> gameWindow{ nullptr };
    std::atomic<bool> buttonsSwapped{ false };
    std::atomic<bool> gameTextFocused{ false };
    std::atomic<bool> imguiTextActive{ false };
    std::atomic<long> gameTextChecks{ 0 };
    std::atomic<unsigned> pluginGeneration{ 0 };
    std::atomic<bool> holdKeysBack{ true };
    std::atomic<int> warnCount{ 0 };

    void SetKeyDown(int vk, bool down)
    {
        if (vk > 0 && vk < 256)
            g_down[vk].store(down);
    }

    void ReleaseAllKeys()
    {
        for (auto& key : g_down)
            key.store(false);
    }

    // The high bit, as GetAsyncKeyState reports a key that is down.
    SHORT AsyncKeyState(int vk)
    {
        return (vk > 0 && vk < 256 && g_down[vk].load()) ? static_cast<SHORT>(0x8000) : 0;
    }

    HWND ForegroundWindow()
    {
        return foreground.load();
    }

    int SystemMetrics(int index)
    {
        return (index == SM_SWAPBUTTON && buttonsSwapped.load()) ? 1 : 0;
    }
}

namespace UI::ImGuiBackend
{
    HWND GetGameWindow()     { return TestDoubles::gameWindow.load(); }
    bool IsTextInputActive() { return TestDoubles::imguiTextActive.load(); }
}

namespace Hooks::TextInputFocus
{
    bool IsGameTextInputFocused()
    {
        ++TestDoubles::gameTextChecks;
        return TestDoubles::gameTextFocused.load();
    }
}

// UpdateKeybindByName resolves a plugin through here: PluginA is this
// executable, PluginB is kernel32, any other name is not loaded.
namespace PluginManager
{
    HMODULE GetPluginModule(const char* name)
    {
        if (!name) return nullptr;
        if (strcmp(name, "PluginA") == 0) return GetModuleHandleW(nullptr);
        if (strcmp(name, "PluginB") == 0) return GetModuleHandleW(L"kernel32.dll");
        return nullptr;
    }
    int GetLoadedPluginInfos(const PluginInfo**, int) { return 0; }
    unsigned GetPluginGeneration() { return TestDoubles::pluginGeneration.load(); }
}

// The "Hold keys back" setting; tests switch it with TestDoubles::holdKeysBack.
namespace UI::GlobalSettings
{
    bool GetHoldKeysBack() { return TestDoubles::holdKeysBack.load(); }
}

namespace ModLoaderLogger
{
    void LogDebug(const wchar_t*, ...) {}
    void LogInfo(const wchar_t*, ...)  {}
    void LogWarn(const wchar_t*, ...)  { ++TestDoubles::warnCount; }
    void LogError(const wchar_t*, ...) {}
}

namespace Hooks::Broker { size_t RetireModule(HMODULE, size_t) { return 0; } }
