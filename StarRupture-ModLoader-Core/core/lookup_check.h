#pragma once

#include <functional>
#include <string>

namespace SDK
{
    class FName;
    class UStruct;
}

// Start-up self-test of the by-name function lookup.
//
// Plugins' SDK wrappers find a game function by walking the class's
// SuperStruct, Children and Next members at the offsets compiled into them,
// and call it through the UFunction found. The layout check compares none of
// those members, so this looks up known engine functions the same way and
// checks what comes back: one declared on its class, one inherited, one on an
// interface class. For each it also compares UFunction::ParmsSize with the end
// of the function's parameters as the game reflects them. (The ProcessEvent
// vtable index the call goes through is the layout check's,
// LayoutCheck::CheckProcessEventSlot.)
namespace LookupCheck
{
    // What the test needs of the running game.
    struct Engine
    {
        // The native class at "Module.Name", or null.
        std::function<const SDK::UStruct*(const char* path)> findClass;
        std::function<std::string(const SDK::FName&)> nameOf;
    };

    // Empty when every lookup came out right, else what failed, in one line.
    // A fault while reading the game's data is a failure too.
    std::string Run(const Engine& engine);
}
