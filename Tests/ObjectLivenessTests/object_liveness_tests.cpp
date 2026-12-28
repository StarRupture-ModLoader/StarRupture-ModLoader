// Which object flags, and which FUObjectItem bit, keep an object from being
// handed out of GObjects; how a wanted name is split into an FName's index
// and number, which wanted names the name compare answers for, and when two
// names are the same.

#include "hooks/game/gobject_walk/object_liveness.h"
#include "hooks/game/gobject_walk/object_name_match.h"

#include <cstdio>

using Hooks::GObjectWalk::IsDead;
using Hooks::GObjectWalk::IsUnreachable;
using Hooks::GObjectWalk::IsNoneName;
using Hooks::GObjectWalk::KeepsStringCompare;
using Hooks::GObjectWalk::MatchesNothing;
using Hooks::GObjectWalk::ResolveWantedName;
using Hooks::GObjectWalk::SameName;
using Hooks::GObjectWalk::SplitTrailingNumber;
using Hooks::GObjectWalk::UnreachableBit;
using Hooks::GObjectWalk::WantedName;
using Flags = SDK::EObjectFlags;

static int s_failed = 0;

static void Check(bool ok, const char* what)
{
	if (!ok)
		++s_failed;
	std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
}

// The text must split into exactly this base and number.
static void CheckSplit(const char* text, const char* base, uint32_t number)
{
	const auto split = SplitTrailingNumber(text);
	const bool ok = split.base == base && split.number == number;
	if (!ok)
		++s_failed;
	std::printf("%s split \"%s\" -> \"%.*s\", %u (want \"%s\", %u)\n", ok ? "ok  " : "FAIL", text,
		static_cast<int>(split.base.size()), split.base.data(), split.number, base, number);
}

// A name pool with two entries, "Foo" (index 5) and "Foo_12" (index 6), behind
// a find call like the engine's: it cuts a trailing number off the text itself,
// as FName(const wchar_t*, FNAME_Find) does, and counts its calls.
static int s_finds = 0;

static bool PoolFind(std::string_view text, int32_t* index, uint32_t* number)
{
	++s_finds;
	const auto split = SplitTrailingNumber(text);
	*number = split.number;
	if (split.base == "Foo")
		*index = 5;
	else if (split.base == "Foo_12")
		*index = 6;
	else
		*index = 0, *number = 0;
	return true;
}

static bool NoFind(std::string_view, int32_t*, uint32_t*)
{
	++s_finds;
	return false;
}

// The wanted text must resolve to this (use, index, number) and take this many find calls.
static void CheckResolved(const char* what, const char* text, bool use, int32_t index, uint32_t number, int finds)
{
	s_finds = 0;
	const WantedName got = ResolveWantedName(text, PoolFind);
	Check(got.use == use && got.index == index && got.number == number && s_finds == finds, what);
}

static Flags Both(Flags a, Flags b)
{
	return static_cast<Flags>(static_cast<uint32_t>(a) | static_cast<uint32_t>(b));
}

int main()
{
	Check(!IsDead(Flags::NoFlags), "no flags is live");
	Check(!IsDead(Flags::ClassDefaultObject), "a class default object is live");
	Check(!IsDead(Both(Flags::Public, Flags::Transactional)), "ordinary flags are live");
	Check(IsDead(Flags::BeginDestroyed), "BeginDestroyed is dead");
	Check(IsDead(Flags::FinishDestroyed), "FinishDestroyed is dead");
	Check(IsDead(Flags::MirroredGarbage), "marked as garbage is dead");
	Check(IsDead(Both(Flags::Public, Flags::MirroredGarbage)), "garbage among other flags is dead");

	// The bit as a version map row places it: mask 0x10 of byte 0xB.
	const UnreachableBit row{ 0xB, 0x10 };
	const UnreachableBit noRow{};
	unsigned char item[24] = {};
	Check(!IsUnreachable(item, row), "a clear bit is reachable");
	item[0xB] = 0x10;
	Check(IsUnreachable(item, row), "the row's bit set is unreachable");
	Check(!IsUnreachable(item, noRow), "with no row nothing is unreachable");
	item[0xB] = 0xEF;
	item[0xA] = 0x10;
	Check(!IsUnreachable(item, row), "no other bit of the byte, and no other byte, counts");
	Check(!IsUnreachable(nullptr, row), "a missing item is not unreachable");

	// A trailing _<digits> is the instance number, stored as the value plus one.
	CheckSplit("Foo", "Foo", 0);
	CheckSplit("Foo_0", "Foo", 1);
	CheckSplit("Foo_1", "Foo", 2);
	CheckSplit("Foo_42", "Foo", 43);
	CheckSplit("Foo_12_3", "Foo_12", 4);
	CheckSplit("Foo_C_7", "Foo_C", 8);
	CheckSplit("A_999999999", "A", 1000000000);
	// What the engine keeps whole.
	CheckSplit("Foo_01", "Foo_01", 0);
	CheckSplit("Foo_00", "Foo_00", 0);
	CheckSplit("Foo_", "Foo_", 0);
	CheckSplit("_5", "_5", 0);
	CheckSplit("_", "_", 0);
	CheckSplit("Foo_5x", "Foo_5x", 0);
	CheckSplit("Foo_x5", "Foo_x5", 0);
	CheckSplit("Foo_-5", "Foo_-5", 0);
	CheckSplit("Foo_1000000000", "Foo_1000000000", 0);
	CheckSplit("Foo_12345678901234567890", "Foo_12345678901234567890", 0);
	CheckSplit("", "", 0);
	CheckSplit("123", "123", 0);

	// Two names are the same only when index and number both agree.
	Check(SameName(7, 0, 7, 0), "same index and number is the same name");
	Check(SameName(7, 3, 7, 3), "same index and a shared instance number is the same name");
	Check(!SameName(7, 0, 7, 1), "same index, another number is not");
	Check(!SameName(7, 2, 7, 0), "an object with a number does not match a bare name");
	Check(!SameName(7, 0, 8, 0), "another index is not");
	Check(!SameName(8, 1, 7, 1), "another index with the same number is not");
	Check(IsNoneName(0, 0), "index 0, number 0 is the find miss");
	Check(!IsNoneName(0, 1), "index 0 with a number is not a miss");
	Check(!IsNoneName(5, 0), "any other index is not a miss");

	// A wanted name through the engine's find, which cuts the number itself: one
	// find call per name, a hit or a miss.
	CheckResolved("a bare name", "Foo", true, 5, 0, 1);
	CheckResolved("a numbered name", "Foo_3", true, 5, 4, 1);
	CheckResolved("a base that ends in a number", "Foo_12_3", true, 6, 4, 1);
	CheckResolved("the bare base that ends in a number", "Foo_12", true, 5, 13, 1);
	CheckResolved("not in the pool: found nothing", "Bar", true, 0, 0, 1);
	CheckResolved("a numbered name not in the pool: one find, no second try on the base", "Bar_3", true, 0, 0, 1);
	CheckResolved("a number on a base not in the pool", "Foo_x_3", true, 0, 0, 1);
	CheckResolved("starts with None but is another name", "Nonesuch_3", true, 0, 0, 1);
	CheckResolved("ends in None but is another name", "Foo_None", true, 0, 0, 1);
	CheckResolved("None with other text before the number", "None_x", true, 0, 0, 1);

	// Texts that stay on the string compare never call the find.
	CheckResolved("an empty text", "", false, 0, 0, 0);
	CheckResolved("a package path", "/Game/Maps/Foo", false, 0, 0, 0);
	CheckResolved("a slash after a name", "Foo/Bar_3", false, 0, 0, 0);
	CheckResolved("a script path", "/Script/Engine", false, 0, 0, 0);
	CheckResolved("non-ASCII text", "Fo\xC3\xB6", false, 0, 0, 0);
	CheckResolved("a non-ASCII byte alone", "\x80", false, 0, 0, 0);
	CheckResolved("None", "None", false, 0, 0, 0);
	CheckResolved("none in lower case", "none", false, 0, 0, 0);
	CheckResolved("NONE in upper case", "NONE", false, 0, 0, 0);
	CheckResolved("None with an instance number", "None_5", false, 0, 0, 0);
	CheckResolved("None_0", "None_0", false, 0, 0, 0);
	Check(KeepsStringCompare("Foo/Bar") && KeepsStringCompare("") && KeepsStringCompare("None_7"), "the string-compare gate says so");
	Check(!KeepsStringCompare("Foo") && !KeepsStringCompare("Foo_12_3") && !KeepsStringCompare("Nonesuch"), "an ordinary name passes the gate");

	// No find in this build: the string compare, and no object is ruled out.
	s_finds = 0;
	const WantedName unavailable = ResolveWantedName("Foo_3", NoFind);
	Check(!unavailable.use && s_finds == 1, "no find available: the string compare");
	Check(!MatchesNothing(unavailable), "no find available: nothing is ruled out");

	// A name the pool has none of matches no object; a found name or the string compare does not.
	Check(MatchesNothing(ResolveWantedName("Bar_3", PoolFind)), "a name not in the pool matches nothing");
	Check(!MatchesNothing(ResolveWantedName("Foo_3", PoolFind)), "a name in the pool can match");
	Check(!MatchesNothing(ResolveWantedName("None", PoolFind)), "the string-compare texts are never ruled out");

	std::printf("%d failed\n", s_failed);
	return s_failed ? 1 : 0;
}
