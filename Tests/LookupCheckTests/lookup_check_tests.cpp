// The function lookup self-test against a stand-in engine: objects laid out by
// the SDK's headers, holding what a healthy game holds for the functions it
// looks up, then each way it can come out wrong. The engine's real objects are
// not covered here.

#include "CoreUObject_classes.hpp"

#include "core/lookup_check.h"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

static int s_checks = 0;
static int s_failed = 0;

static void Check(bool ok, const char* what, const std::string& got)
{
	++s_checks;
	if (!ok)
	{
		++s_failed;
		std::printf("FAIL %s (got \"%s\")\n", what, got.c_str());
	}
}

// ---------------------------------------------------------------------------
// Fake engine
// ---------------------------------------------------------------------------
constexpr size_t   kParmsSizeOffset = 0xB6;
constexpr uint32_t kNative            = 0x00000400;
constexpr uint32_t kBlueprintCallable = 0x04000000;
constexpr uint64_t kParm              = 0x80;

struct Param
{
	int32_t  offset;
	int32_t  size;
	uint64_t flags = kParm;
};

struct World
{
	std::vector<std::string>             names{ "None" };
	std::map<std::string, SDK::UStruct*> classes;
	SDK::UClass*                         functionType;
	SDK::UClass*                         otherType;

	// Zeroed, as the fields a test does not set stay. Nothing is freed.
	template <class T>
	static T* Make()
	{
		return static_cast<T*>(std::calloc(1, sizeof(T)));
	}

	void Name(SDK::FName& name, const std::string& text)
	{
		const int32_t id = static_cast<int32_t>(names.size());
		names.push_back(text);
		std::memcpy(&name, &id, sizeof(id));
	}

	SDK::UClass* Class(const std::string& name, const std::string& path, SDK::UStruct* super)
	{
		SDK::UClass* type = Make<SDK::UClass>();
		Name(type->Name, name);
		type->SuperStruct = super;
		if (!path.empty())
			classes[path] = type;
		return type;
	}

	// Adds a function at the head of the owner's Children.
	SDK::UFunction* Function(SDK::UStruct* owner, const std::string& name, const std::vector<Param>& params,
		uint16_t parmsSize, uint32_t flags = kNative | kBlueprintCallable)
	{
		SDK::UFunction* function = Make<SDK::UFunction>();
		Name(function->Name, name);
		function->Class = functionType;
		function->Outer = owner;
		function->FunctionFlags = static_cast<SDK::EFunctionFlags>(flags);
		std::memcpy(reinterpret_cast<uint8_t*>(function) + kParmsSizeOffset, &parmsSize, sizeof(parmsSize));
		SDK::FField** tail = &function->ChildProperties;
		for (const Param& param : params)
		{
			SDK::FProperty* property = Make<SDK::FProperty>();
			property->ArrayDim      = 1;
			property->ElementSize   = param.size;
			property->Offset        = param.offset;
			property->PropertyFlags = param.flags;
			*tail = property;
			tail = &property->Next;
		}
		function->Next = owner->Children;
		owner->Children = function;
		return function;
	}

	World()
	{
		functionType = Make<SDK::UClass>();
		functionType->CastFlags = SDK::EClassCastFlags::Function;
		otherType = Make<SDK::UClass>();

		SDK::UClass* actor = Class("Actor", "Engine.Actor", nullptr);
		SDK::UClass* pawn = Class("Pawn", "", actor);
		Class("Character", "Engine.Character", pawn);
		SDK::UClass* interfaceClass = Class("Interface", "", nullptr);
		SDK::UClass* tags = Class("GameplayTagAssetInterface", "GameplayTags.GameplayTagAssetInterface", interfaceClass);

		Function(actor, "K2_GetActorLocation", { { 0, 0x18 } }, 0x18);
		Function(actor, "K2_DestroyActor", {}, 0);
		Function(pawn, "IsPawnControlled", { { 0, 1 } }, 1);
		Function(tags, "HasMatchingGameplayTag", { { 0, 8 }, { 8, 1 } }, 9);
	}

	SDK::UStruct* At(const std::string& path) { return classes.at(path); }

	SDK::UFunction* FirstFunction(const std::string& path)
	{
		return static_cast<SDK::UFunction*>(At(path)->Children);
	}

	std::string Run()
	{
		return LookupCheck::Run({
			[this](const char* path) -> const SDK::UStruct*
			{
				const auto it = classes.find(path);
				return it == classes.end() ? nullptr : it->second;
			},
			[this](const SDK::FName& name)
			{
				int32_t id = 0;
				std::memcpy(&id, &name, sizeof(id));
				return names.at(static_cast<size_t>(id));
			} });
	}
};

static void Expect(World& world, const char* what, const std::string& text)
{
	const std::string got = world.Run();
	Check(got.find(text) != std::string::npos, what, got);
}

// The function IsPawnControlled, which Pawn declares.
static SDK::UFunction* PawnFunction(World& world)
{
	return static_cast<SDK::UFunction*>(world.At("Engine.Character")->SuperStruct->Children);
}

int main()
{
	{
		World world;
		const std::string got = world.Run();
		Check(got.empty(), "a healthy game passes", got);
	}
	{
		World world;
		for (std::string& name : world.names)
			for (char& c : name)
				c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
		const std::string got = world.Run();
		Check(got.empty(), "names spelled in another case pass", got);
	}
	{
		World world;
		// A local, as a Blueprint function has, is no part of the block.
		SDK::FProperty* local = World::Make<SDK::FProperty>();
		local->ArrayDim = 1;
		local->ElementSize = 8;
		local->Offset = 0x40;
		world.FirstFunction("GameplayTags.GameplayTagAssetInterface")->ChildProperties->Next->Next = local;
		const std::string got = world.Run();
		Check(got.empty(), "a property that is no parameter does not count", got);
	}
	{
		World world;
		world.classes.erase("GameplayTags.GameplayTagAssetInterface");
		Expect(world, "a class that is not found", "class GameplayTags.GameplayTagAssetInterface not found");
	}
	{
		World world;
		SDK::UStruct* character = world.At("Engine.Character");
		character->SuperStruct = character->SuperStruct->SuperStruct;
		Expect(world, "a super chain without the declaring class", "Engine.Character does not lead to Pawn");
	}
	{
		World world;
		SDK::UStruct* character = world.At("Engine.Character");
		character->SuperStruct = character;
		Expect(world, "a super chain that loops ends", "Engine.Character does not lead to Pawn");
	}
	{
		World world;
		world.At("GameplayTags.GameplayTagAssetInterface")->SuperStruct = nullptr;
		Expect(world, "an interface class with no Interface above it",
			"GameplayTagAssetInterface does not derive from Interface");
	}
	{
		World world;
		world.At("Engine.Actor")->Children = nullptr;
		Expect(world, "a class with no functions", "Actor.K2_GetActorLocation not found");
	}
	{
		World world;
		// The wanted function is behind another one; Next no longer leads to it.
		SDK::UFunction* first = world.FirstFunction("Engine.Actor");
		first->Next = first;
		Expect(world, "a Children chain that loops ends", "Actor.K2_GetActorLocation not found");
	}
	{
		World world;
		PawnFunction(world)->Class = world.otherType;
		Expect(world, "a field that is not a function", "Pawn.IsPawnControlled not found");
	}
	{
		World world;
		PawnFunction(world)->Outer = world.At("Engine.Actor");
		Expect(world, "a function owned by another class", "Pawn.IsPawnControlled is not owned by Pawn");
	}
	{
		World world;
		PawnFunction(world)->FunctionFlags = static_cast<SDK::EFunctionFlags>(kNative);
		Expect(world, "a function without its flags", "Pawn.IsPawnControlled has function flags 0x400");
	}
	{
		World world;
		uint8_t* function = reinterpret_cast<uint8_t*>(world.FirstFunction("Engine.Actor")->Next);
		const uint16_t moved = 1;
		std::memcpy(function + kParmsSizeOffset, &moved, sizeof(moved));
		Expect(world, "a moved ParmsSize",
			"Actor.K2_GetActorLocation has ParmsSize 0x1 but its parameters end at 0x18");
	}
	{
		World world;
		PawnFunction(world)->ChildProperties = nullptr;
		std::memset(reinterpret_cast<uint8_t*>(PawnFunction(world)) + kParmsSizeOffset, 0, sizeof(uint16_t));
		Expect(world, "parameters that cannot be read", "has ParmsSize 0x0 but its parameters end at 0x0");
	}
	{
		World world;
		world.At("Engine.Actor")->Children = reinterpret_cast<SDK::UField*>(static_cast<uintptr_t>(8));
		Expect(world, "a pointer that is none", "faulted, exception 0xC0000005");
	}

	std::printf("%d checks, %d failed\n", s_checks, s_failed);
	return s_failed ? 1 : 0;
}
