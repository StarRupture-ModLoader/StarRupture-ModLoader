#include "lookup_check.h"
#include "layout_check.h"

#include "CoreUObject_classes.hpp"

#include <windows.h>
#include <excpt.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace LookupCheck
{
    namespace
    {
        // UFunction::ParmsSize, a uint16 the SDK does not name: it lies in the
        // padding after FunctionFlags, the same in client and server builds.
        constexpr size_t kParmsSizeOffset = 0xB6;

        constexpr uint32_t kFuncNative            = 0x00000400;
        constexpr uint32_t kFuncBlueprintCallable = 0x04000000;

        // Every walk stops somewhere: a moved Next or SuperStruct must not loop.
        constexpr int kMaxSupers     = 64;
        constexpr int kMaxChildren   = 4096;
        constexpr int kMaxProperties = 256;

        struct Probe
        {
            const char* start;       // the class the lookup starts at
            const char* owner;       // the class that declares the function
            const char* function;
            const char* ownerSuper;  // the class `owner` derives from; null: not checked
        };

        // Engine functions that are native and BlueprintCallable, each with a
        // return value: declared on the class asked, declared on a super
        // class of it, and declared on an interface class.
        constexpr Probe kProbes[] = {
            { "Engine.Actor", "Actor", "K2_GetActorLocation", nullptr },
            { "Engine.Character", "Pawn", "IsPawnControlled", nullptr },
            { "GameplayTags.GameplayTagAssetInterface", "GameplayTagAssetInterface", "HasMatchingGameplayTag", "Interface" },
        };

        // Unreal names ignore case and keep whichever spelling came first.
        bool SameName(const std::string& name, const char* wanted)
        {
            return _stricmp(name.c_str(), wanted) == 0;
        }

        std::string Hex(uint32_t value)
        {
            char text[16];
            snprintf(text, sizeof(text), "0x%X", value);
            return text;
        }

        // The end of the last parameter or return value, as the engine computes
        // ParmsSize when it links a function.
        uint32_t ReflectedParmsSize(const std::string& name, const SDK::UFunction* function)
        {
            std::vector<LayoutCheck::FunctionProperty> children;
            const SDK::FField* field = function->ChildProperties;
            for (int i = 0; field && i < kMaxProperties; ++i, field = field->Next)
            {
                const SDK::FProperty* property = static_cast<const SDK::FProperty*>(field);
                children.push_back({ { {}, property->Offset, property->ElementSize * property->ArrayDim, false, 0 },
                    property->PropertyFlags });
            }
            return LayoutCheck::ParmsSizeOf(LayoutCheck::FunctionOf(name, children));
        }

        std::string CheckProbe(const Engine& engine, const Probe& probe)
        {
            const std::string name = std::string(probe.owner) + "." + probe.function;

            const SDK::UStruct* type = engine.findClass(probe.start);
            if (!type)
                return std::string("class ") + probe.start + " not found";
            for (int i = 0; type && !SameName(engine.nameOf(type->Name), probe.owner); ++i)
                type = i < kMaxSupers ? type->SuperStruct : nullptr;
            if (!type)
                return std::string(probe.start) + " does not lead to " + probe.owner;
            if (probe.ownerSuper && (!type->SuperStruct || !SameName(engine.nameOf(type->SuperStruct->Name), probe.ownerSuper)))
                return std::string(probe.owner) + " does not derive from " + probe.ownerSuper;

            // As UClass::GetFunction finds it in the SDK.
            const SDK::UFunction* function = nullptr;
            const SDK::UField* field = type->Children;
            for (int i = 0; !function && field && i < kMaxChildren; ++i, field = field->Next)
            {
                if (field->Class
                    && (static_cast<uint64_t>(field->Class->CastFlags) & static_cast<uint64_t>(SDK::EClassCastFlags::Function))
                    && SameName(engine.nameOf(field->Name), probe.function))
                    function = static_cast<const SDK::UFunction*>(field);
            }
            if (!function)
                return name + " not found";
            if (function->Outer != type)
                return name + " is not owned by " + probe.owner;

            const uint32_t flags = static_cast<uint32_t>(function->FunctionFlags);
            constexpr uint32_t kWanted = kFuncNative | kFuncBlueprintCallable;
            if ((flags & kWanted) != kWanted)
                return name + " has function flags " + Hex(flags);

            const uint32_t expected = ReflectedParmsSize(name, function);
            uint16_t parmsSize = 0;
            std::memcpy(&parmsSize, reinterpret_cast<const uint8_t*>(function) + kParmsSizeOffset, sizeof(parmsSize));
            if (!expected || parmsSize != expected)
                return name + " has ParmsSize " + Hex(parmsSize) + " but its parameters end at " + Hex(expected);
            return std::string();
        }

        void CheckAll(const Engine& engine, std::string& failure)
        {
            for (const Probe& probe : kProbes)
            {
                failure = CheckProbe(engine, probe);
                if (!failure.empty())
                    return;
            }
        }

        // Under SEH: a wrong offset can send a walk to what is no pointer.
        unsigned long CheckGuarded(const Engine& engine, std::string& failure)
        {
            __try
            {
                CheckAll(engine, failure);
                return 0;
            }
            __except (EXCEPTION_EXECUTE_HANDLER)
            {
                return GetExceptionCode();
            }
        }
    }

    std::string Run(const Engine& engine)
    {
        std::string failure;
        const unsigned long code = CheckGuarded(engine, failure);
        if (code)
            return "reading the game's functions faulted, exception " + Hex(code);
        return failure;
    }
}
