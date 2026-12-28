#include "pch.h"
#include "gobject_walk.h"
#include "object_liveness.h"
#include "object_name_match.h"
#include "core/sdk_globals.h"
#include "logging/logger.h"
#include "hooks/game/engine_init/engine_init.h"
#include "memory_scanner/version_map.h"
#include "utils/game_thread_dispatch.h"
#include "plugins/plugin_interface.h"
#include "Basic.hpp"
#include <atomic>
#include <fstream>
#include <unordered_map>
#include <string>
#include <vector>
#include <cstring>

namespace Hooks::GObjectWalk
{
	bool IsReady()
	{
		return Hooks::EngineInit::IsEngineInitialized();
	}

	// Offset of SerialNumber within FUObjectItem; not exposed by this SDK
	// dump (Basic.hpp collapses it into Pad_8). Verified via IDA Local
	// Types against this game's binary -- see the delegate hook's file header.
	constexpr size_t kSerialNumberOffset = 0x10;

	// Mirrors TUObjectArray::GetByIndex's chunk math (Basic.hpp) but
	// returns the FUObjectItem* instead of ->Object, so we can reach the
	// raw SerialNumber bytes that aren't named in this SDK's struct.
	SDK::FUObjectItem* GetUObjectItem(int32_t index)
	{
		auto* arr = SDK::UObject::GObjects.GetTypedPtr();
		if (!arr)
		{
			ModLoaderLogger::LogError(L"[GObjectWalk] GetUObjectItem: GObjects.GetTypedPtr() returned null");
			return nullptr;
		}
		if (index < 0 || index >= arr->NumElements)
		{
			ModLoaderLogger::LogError(L"[GObjectWalk] GetUObjectItem: index %d out of range (NumElements=%d)", index, arr->NumElements);
			return nullptr;
		}

		const int32_t chunkIndex = index / SDK::TUObjectArray::ElementsPerChunk;
		const int32_t inChunkIdx = index % SDK::TUObjectArray::ElementsPerChunk;
		if (chunkIndex >= arr->NumChunks)
		{
			ModLoaderLogger::LogError(L"[GObjectWalk] GetUObjectItem: chunkIndex %d >= NumChunks %d", chunkIndex, arr->NumChunks);
			return nullptr;
		}

		SDK::FUObjectItem* chunkPtr = arr->GetDecrytedObjPtr()[chunkIndex];
		if (!chunkPtr)
		{
			ModLoaderLogger::LogError(L"[GObjectWalk] GetUObjectItem: null chunk pointer at chunkIndex %d", chunkIndex);
			return nullptr;
		}

		return &chunkPtr[inChunkIdx];
	}

	// Real UE FWeakObjectPtr::Get() treats ObjectSerialNumber == 0 as "this
	// weak pointer was never assigned" and returns null WITHOUT checking the
	// array -- confirmed live: the engine's own Broadcast() never reached our
	// spliced FScriptDelegate because the host object's FUObjectItem had
	// never had a serial number lazily allocated (nothing had taken a weak
	// ptr to it before). The real engine's FUObjectArray::AllocateSerialNumber
	// allocates a fresh nonzero serial ON FIRST USE and writes it back into
	// the live FUObjectItem -- we replicate that here with our own counter.
	// Uniqueness only needs to hold per-slot (the engine matches by
	// {ObjectIndex, ObjectSerialNumber} together), so a separate counter
	// pool from the engine's own is fine as long as we never hand out the
	// same value twice for the same slot.
	int32_t AllocateOrReadSerialNumber(SDK::FUObjectItem* item)
	{
		static std::atomic<int32_t> s_nextSerial{ 0x10000000 }; // pool well clear of the engine's own small serials

		auto* serialSlot = reinterpret_cast<volatile LONG*>(reinterpret_cast<uint8_t*>(item) + kSerialNumberOffset);

		LONG current = *serialSlot;
		if (current != 0)
			return current;

		LONG candidate = s_nextSerial.fetch_add(1);
		LONG prev = InterlockedCompareExchange(serialSlot, candidate, 0);
		return (prev == 0) ? candidate : prev;
	}

	void ResolveUnreachableBit()
	{
		// One bit of the native FUObjectItem::Flags, which reflection does not
		// describe, so only the version object map's row for this build places it.
		VersionMap::FieldRequest request = VersionMap::LoaderFieldRequest("FUObjectItem::Unreachable", sizeof(uint8_t), -1);
		request.flags     = PLUGIN_FIELD_NATIVE | PLUGIN_FIELD_BITFIELD;
		request.builtCL   = 0;
		request.plainType = true;   // the row stands even when reflection cannot be read
		VersionMap::FieldValue value;
		std::string error;
		if (VersionMap::SelectField("ModLoader", request, VersionMap::RunningExe(), value, error))
		{
			// plainType leaves the row unbounded by reflection, and the feed is fetched, so
			// hold it to what it names: one bit of a byte inside the item.
			const bool oneBit = value.boolMask != 0 && (value.boolMask & (value.boolMask - 1)) == 0;
			if (oneBit && value.offset >= 0 && value.offset < static_cast<int32_t>(sizeof(SDK::FUObjectItem)))
				g_unreachableBit.store({ value.offset, value.boolMask }, std::memory_order_relaxed);
			else
				ModLoaderLogger::LogWarn(L"[GObjectWalk] FUObjectItem::Unreachable row is not one bit inside the item (offset %d, mask 0x%X): unreachable objects are not skipped", value.offset, static_cast<unsigned>(value.boolMask));
		}
		else
			ModLoaderLogger::LogInfo(L"[GObjectWalk] Unreachable objects are not skipped on this build (%S)", error.c_str());
	}

	bool IsDeadObject(const SDK::UObject* obj)
	{
		if (IsDead(obj->Flags))
			return true;

		const UnreachableBit bit = g_unreachableBit.load(std::memory_order_relaxed);
		if (!bit.mask)
			return false;

		// The same chunk math as GetUObjectItem, which logs a bad index.
		auto* arr = SDK::UObject::GObjects.GetTypedPtr();
		if (!arr || obj->Index < 0 || obj->Index >= arr->NumElements)
			return false;

		const int32_t chunkIndex = obj->Index / SDK::TUObjectArray::ElementsPerChunk;
		if (chunkIndex >= arr->NumChunks)
			return false;
		const SDK::FUObjectItem* chunk = arr->GetDecrytedObjPtr()[chunkIndex];
		return chunk && IsUnreachable(&chunk[obj->Index % SDK::TUObjectArray::ElementsPerChunk], bit);
	}

	static bool ShouldSkip(SDK::UObject* obj)
	{
		return !obj || !obj->Class || IsDeadObject(obj);
	}

	static bool PassesLookupMode(SDK::UObject* obj, LookupMode mode)
	{
		const bool isCDO = obj->Flags & SDK::EObjectFlags::ClassDefaultObject;
		const bool isArchetype = obj->Flags & SDK::EObjectFlags::ArchetypeObject;

		switch (mode)
		{
		case LookupMode::InstanceOnly:
			return !isCDO && !isArchetype;
		case LookupMode::CDOOnly:
			return isCDO;
		case LookupMode::Both:
		default:
			return true;
		}
	}

#if defined(MODLOADER_DEV_BUILD)
	// A handful of live objects from the object array, each with its name as the
	// string compare reads it and the FName the object carries. Names the name
	// compare does not answer for (see KeepsStringCompare), packages (their
	// string name is cut at a '/') and repeats are left out. Game thread, and
	// nothing outlives the call.
	static std::vector<NameSample> CollectNameSamples()
	{
		constexpr int32_t kWanted = 8;
		constexpr int32_t kSearch = 64;   // objects tried from each of the evenly spaced starting points

		std::vector<NameSample> samples;
		const int32_t num = SDK::UObject::GObjects->Num();
		for (int32_t k = 0; k < kWanted && num > 0; ++k)
		{
			const int32_t start = static_cast<int32_t>(static_cast<int64_t>(num) * k / kWanted);
			for (int32_t i = start; i < num && i < start + kSearch; ++i)
			{
				SDK::UObject* obj = SDK::UObject::GObjects->GetByIndex(i);
				if (ShouldSkip(obj) || !obj->Outer)
					continue;

				const int32_t  index = obj->Name.ComparisonIndex;
				const uint32_t number = obj->Name.Number;
				bool repeat = false;
				for (const NameSample& taken : samples)
					repeat = repeat || SameName(taken.index, taken.number, index, number);
				if (repeat)
					continue;

				std::string text = obj->GetName();
				if (KeepsStringCompare(text))
					continue;

				samples.push_back({ std::move(text), index, number });
				break;
			}
		}
		return samples;
	}

	// The one-time check of the by-name lookup (see CheckByNameLookup), and the
	// one log line that says which way the session compares.
	static NameCheck RunNameCheck()
	{
		const std::vector<NameSample> samples = CollectNameSamples();
		const NameCheck result = CheckByNameLookup(SdkGlobals::FindNameAvailable(), samples, SdkGlobals::FindName);
		if (result == NameCheck::ByName)
			ModLoaderLogger::LogInfo(L"[GObjectWalk] Object lookups by name compare names (checked on %d known names)", static_cast<int>(samples.size()));
		else
			ModLoaderLogger::LogInfo(L"[GObjectWalk] Object lookups by name compare text: %S", NameCheckReason(result));
		return result;
	}

	static NameCompareMode s_nameCompare;
#endif

	// The wanted name as an FName (see ResolveWantedName): the engine's find
	// lookup answers for it, or the string compare stays. The lookup is used
	// only once the check has passed; off the game thread before that, and
	// in builds without the lookup, the string compare stays.
	static WantedName ResolveWanted(const char* text)
	{
#if defined(MODLOADER_DEV_BUILD)
		if (!s_nameCompare.UseByName(GameThreadDispatch::IsGameThread(), RunNameCheck))
			return WantedName{};
		return ResolveWantedName(text, SdkGlobals::FindName);
#else
		(void)text;
		return WantedName{};
#endif
	}

	// Case-insensitive either way: the FName index is the name pool's
	// case-insensitive slot. Comparing FNames does not match a package by its
	// short name ("Foo" for "/Game/Maps/Foo"), which the string compare does.
	static bool NameIs(const SDK::UObject* obj, const char* text, const WantedName& wanted)
	{
		if (wanted.use)
			return SameName(obj->Name.ComparisonIndex, obj->Name.Number, wanted.index, wanted.number);
		return _stricmp(obj->GetName().c_str(), text) == 0;
	}

	static void FillInfo(ObjectInfo& info, SDK::UObject* obj, const std::string& className,
		const std::string& objectName, int32_t index)
	{
		info.object = obj;
		strncpy_s(info.className, className.c_str(), _TRUNCATE);
		strncpy_s(info.objectName, objectName.c_str(), _TRUNCATE);
		info.nameNumber = obj->Name.Number;
		info.objectFlags = static_cast<uint32_t>(obj->Flags);
		info.objectIndex = index;
	}

	int WalkAllInto(LookupMode mode, ObjectInfo* outArray, int capacity)
	{
		if (!IsReady())
			return 0;

		int matched = 0;
		const int32_t num = SDK::UObject::GObjects->Num();

		for (int32_t i = 0; i < num; ++i)
		{
			SDK::UObject* obj = SDK::UObject::GObjects->GetByIndex(i);
			if (ShouldSkip(obj) || !PassesLookupMode(obj, mode))
				continue;

			if (outArray && matched < capacity)
			{
				std::string className = obj->Class->GetName();
				std::string objectName = obj->GetName();
				FillInfo(outArray[matched], obj, className, objectName, i);
			}

			++matched;
		}

		return matched;
	}

	int FindObjectsByClassNameInto(const char* className, LookupMode mode, ObjectInfo* outArray, int capacity)
	{
		if (!className || !IsReady())
			return 0;

		const WantedName wanted = ResolveWanted(className);
		if (MatchesNothing(wanted))
			return 0;

		int matched = 0;
		const int32_t num = SDK::UObject::GObjects->Num();

		for (int32_t i = 0; i < num; ++i)
		{
			SDK::UObject* obj = SDK::UObject::GObjects->GetByIndex(i);
			if (ShouldSkip(obj) || !PassesLookupMode(obj, mode))
				continue;

			if (!NameIs(obj->Class, className, wanted))
				continue;

			if (outArray && matched < capacity)
			{
				std::string objClassName = obj->Class->GetName();
				std::string objectName = obj->GetName();
				FillInfo(outArray[matched], obj, objClassName, objectName, i);
			}

			++matched;
		}

		return matched;
	}

	SDK::UObject* FindFirstObjectByName(const char* objectName)
	{
		if (!objectName || !IsReady())
			return nullptr;

		const WantedName wanted = ResolveWanted(objectName);
		if (MatchesNothing(wanted))
			return nullptr;

		const int32_t num = SDK::UObject::GObjects->Num();
		for (int32_t i = 0; i < num; ++i)
		{
			SDK::UObject* obj = SDK::UObject::GObjects->GetByIndex(i);
			if (ShouldSkip(obj))
				continue;

			if (NameIs(obj, objectName, wanted))
				return obj;
		}

		return nullptr;
	}

	int FindObjectsByNameInto(const char* objectName, LookupMode mode, ObjectInfo* outArray, int capacity)
	{
		if (!objectName || !IsReady())
			return 0;

		const WantedName wanted = ResolveWanted(objectName);
		if (MatchesNothing(wanted))
			return 0;

		int matched = 0;
		const int32_t num = SDK::UObject::GObjects->Num();

		for (int32_t i = 0; i < num; ++i)
		{
			SDK::UObject* obj = SDK::UObject::GObjects->GetByIndex(i);
			if (ShouldSkip(obj) || !PassesLookupMode(obj, mode))
				continue;

			if (!NameIs(obj, objectName, wanted))
				continue;

			if (outArray && matched < capacity)
			{
				std::string thisObjectName = obj->GetName();
				std::string className = obj->Class->GetName();
				FillInfo(outArray[matched], obj, className, thisObjectName, i);
			}

			++matched;
		}

		return matched;
	}

	SDK::UFunction* ResolveUFunction(const char* className, const char* funcName)
	{
		if (!className || !funcName)
			return nullptr;

		// Not FindClassFast: it stops at the first class of that name, dead or not.
		SDK::UClass* cls = nullptr;
		const WantedName wanted = ResolveWanted(className);
		const int32_t num = SDK::UObject::GObjects->Num();
		for (int32_t i = 0; i < num && !cls && !MatchesNothing(wanted); ++i)
		{
			SDK::UObject* obj = SDK::UObject::GObjects->GetByIndex(i);
			if (obj && obj->Class && obj->HasTypeFlag(SDK::EClassCastFlags::Class) && !ShouldSkip(obj) && NameIs(obj, className, wanted))
				cls = static_cast<SDK::UClass*>(obj);
		}
		if (!cls)
		{
			ModLoaderLogger::LogWarn(L"[GObjectWalk] ResolveUFunction: class '%S' not found", className);
			return nullptr;
		}

		SDK::UFunction* fn = cls->GetFunction(className, funcName);
		if (!fn || IsDeadObject(fn))
		{
			ModLoaderLogger::LogWarn(L"[GObjectWalk] ResolveUFunction: '%S::%S' not found", className, funcName);
			return nullptr;
		}

		return fn;
	}

	bool InvokeResolvedUFunction(SDK::UObject* object, SDK::UFunction* fn, void* paramsBuffer)
	{
		if (!object || !fn)
			return false;

		object->ProcessEvent(fn, paramsBuffer);
		return true;
	}

	bool InvokeUFunctionByName(SDK::UObject* object, const char* className, const char* funcName, void* paramsBuffer)
	{
		if (!object)
			return false;

		SDK::UFunction* fn = ResolveUFunction(className, funcName);
		if (!fn)
			return false;

		object->ProcessEvent(fn, paramsBuffer);
		return true;
	}

	int ExportKnownClassesAndFunctions(const char* outputPath)
	{
		if (!outputPath || !IsReady())
			return -1;

		std::ofstream out(outputPath, std::ios::out | std::ios::trunc);
		if (!out.is_open())
		{
			ModLoaderLogger::LogError(L"[GObjectWalk] ExportKnownClassesAndFunctions: failed to open '%S'", outputPath);
			return -1;
		}

		// Each UClass appears exactly once in GObjects, so walk only the
		// functions it directly declares (cls->Children) -- NOT the
		// SuperStruct chain, since every ancestor class is itself a separate
		// UClass entry in GObjects and contributes its own functions when
		// visited on its own iteration. Walking SuperStruct here would
		// duplicate every inherited function once per descendant class.
		std::unordered_map<std::string, bool> emitted;
		int written = 0;

		const int32_t num = SDK::UObject::GObjects->Num();
		for (int32_t i = 0; i < num; ++i)
		{
			SDK::UObject* obj = SDK::UObject::GObjects->GetByIndex(i);
			if (ShouldSkip(obj))
				continue;

			if (!obj->IsA(SDK::EClassCastFlags::Class))
				continue;

			auto* cls = static_cast<SDK::UClass*>(obj);
			std::string className = cls->GetName();

			bool wroteAnyFunction = false;
			for (SDK::UField* field = cls->Children; field; field = field->Next)
			{
				if (!field->HasTypeFlag(SDK::EClassCastFlags::Function))
					continue;

				std::string funcName = field->GetName();
				std::string line = className + "." + funcName;

				if (emitted.find(line) != emitted.end())
					continue;
				emitted[line] = true;

				out << line << "\n";
				++written;
				wroteAnyFunction = true;
			}

			if (!wroteAnyFunction && emitted.find(className) == emitted.end())
			{
				emitted[className] = true;
				out << className << "\n";
				++written;
			}
		}

		out.close();
		ModLoaderLogger::LogInfo(L"[GObjectWalk] ExportKnownClassesAndFunctions: wrote %d entries to '%S'", written, outputPath);
		return written;
	}
}
