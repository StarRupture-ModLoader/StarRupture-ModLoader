#pragma once

#include "CoreUObject_classes.hpp"
#include <cstdint>

// ---------------------------------------------------------------------------
// GObjects walking, object lookup, and generic UFunction invocation
//
// Purpose: lets plugins enumerate live UObjects (by class name, by object
// name, or unfiltered) and call a UFunction on any of them via ProcessEvent,
// without the maintainer hand-writing a new hooks/game/<event>/ module for
// every callback a plugin might want.
//
// This is deliberately on-demand only -- every call here walks SDK::UObject::
// GObjects synchronously (tens of thousands of entries). There is NO hook
// into UObject construction/AddObject, so nothing fires live as objects
// spawn; callers must trigger a walk themselves and cache the result.
//
// Objects marked as garbage, being destroyed or found unreachable by the GC are
// skipped. The unreachable check needs a version object map row for the running
// build (object_liveness.h); without one such an object gets through.
//
// UFunction invocation has no parameter marshaling: this SDK dump does not
// expose a UFunction params-size field, so callers are responsible for
// knowing/building the exact native Params struct layout for whatever
// UFunction they call.
// ---------------------------------------------------------------------------

namespace Hooks::GObjectWalk
{
	// className/objectName are fixed buffers, not pointers -- WalkAllInto and
	// friends fill outArray and return, so nothing can point at a temporary
	// std::string that died at the end of the loop iteration that built it.
	struct ObjectInfo
	{
		SDK::UObject* object;      // never null when matched
		char          className[128];  // truncated if longer
		char          objectName[256]; // truncated if longer
		uint32_t      nameNumber;  // object->Name.Number -- UE's own instance disambiguator
		uint32_t      objectFlags; // raw EObjectFlags bits
		int32_t       objectIndex; // index into GObjects
	};

	// Filters layered on top of the dead-object skip in ShouldSkip, so callers never need to know raw EObjectFlags bit values.
	enum class LookupMode
	{
		Both,         // CDOs, archetypes, and live instances
		InstanceOnly, // skips ClassDefaultObject + ArchetypeObject
		CDOOnly,      // only ClassDefaultObject
	};

	// True once GObjects looks populated (mirrors Hooks::EngineInit::IsEngineInitialized()).
	bool IsReady();

	// Reads the running build's FUObjectItem::Unreachable row. Once, after
	// the version map is fixed (VersionFeed::ActivateCached) and before any
	// walk or plugin load.
	void ResolveUnreachableBit();

	// True for an object that must not be handed out or called into: marked as
	// garbage, being destroyed, or (on a build with a row) unreachable. Game
	// thread, for an object still in GObjects.
	bool IsDeadObject(const SDK::UObject* obj);

	// The FUObjectItem of a GObjects slot, or null (logged) when the slot is
	// out of range.
	SDK::FUObjectItem* GetUObjectItem(int32_t index);

	// The item's serial number, which tells two objects that used the same slot
	// apart. The engine allocates it on first use; an item that has none yet
	// gets one here.
	int32_t AllocateOrReadSerialNumber(SDK::FUObjectItem* item);

	// Fills outArray (capacity entries max) with every GObjects entry matching
	// mode, skipping null Object/Class and dead objects (IsDeadObject).
	// Returns the TOTAL match count, which may exceed capacity -- compare
	// against capacity to detect truncation. EXPENSIVE -- on-demand only.
	int WalkAllInto(LookupMode mode, ObjectInfo* outArray, int capacity);

	// Convenience filters layered on WalkAllInto. The name lookups compare FNames
	// when the loader has the engine's name lookup (SdkGlobals::FindName), else
	// strings; only the string compare finds a package by the last part of its
	// path. A wanted name with a '/', "None" or non-ASCII text always compares strings.
	int FindObjectsByClassNameInto(const char* className, LookupMode mode, ObjectInfo* outArray, int capacity);
	SDK::UObject* FindFirstObjectByName(const char* objectName); // match on the object's own name, first hit
	int FindObjectsByNameInto(const char* objectName, LookupMode mode, ObjectInfo* outArray, int capacity); // handles Name_N collisions

	// Looks up className::funcName via UClass::GetFunction and calls
	// object->ProcessEvent(fn, paramsBuffer). paramsBuffer must already match
	// the UFunction's native Params layout -- no marshaling, no size
	// validation. Returns false if object/class/function could not be resolved.
	bool InvokeUFunctionByName(SDK::UObject* object, const char* className,
		const char* funcName, void* paramsBuffer);

	// Resolve once, call many times, to avoid repeated name lookups in a loop
	// that is still caller-triggered, not engine-tick-triggered.
	SDK::UFunction* ResolveUFunction(const char* className, const char* funcName);
	bool InvokeResolvedUFunction(SDK::UObject* object, SDK::UFunction* fn, void* paramsBuffer);

	// One-shot dev/export pass (NOT exposed to plugins): walks GObjects once,
	// collects every distinct UClass name plus, for each, every UFunction
	// name found in its Children chain, and writes a flat text dump
	// ("ClassName.FunctionName" lines, classes with no functions get a bare
	// "ClassName" line) to outputPath. This raw dump is input to a manual
	// curation pass that builds a generated header of known-name constants
	// for plugin IDE autocomplete -- it is not itself shipped to plugins.
	// Returns entries written, -1 on file-open failure.
	int ExportKnownClassesAndFunctions(const char* outputPath);
}
