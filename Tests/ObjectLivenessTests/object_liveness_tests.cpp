// Which object flags, and which FUObjectItem bit, keep an object from being
// handed out of GObjects; how a wanted name is split into an FName's index
// and number, and when two names are the same.

#include "hooks/game/gobject_walk/object_liveness.h"
#include "hooks/game/gobject_walk/object_name_match.h"

#include <cstdio>

using Hooks::GObjectWalk::IsDead;
using Hooks::GObjectWalk::IsUnreachable;
using Hooks::GObjectWalk::FoundName;
using Hooks::GObjectWalk::IsNoneName;
using Hooks::GObjectWalk::ResolveWantedName;
using Hooks::GObjectWalk::SameName;
using Hooks::GObjectWalk::SplitTrailingNumber;
using Hooks::GObjectWalk::UnreachableBit;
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
// a find call like the engine's. cuts = the find cuts a trailing number off
// the text itself, as FName(const wchar_t*, FNAME_Find) does.
template <bool Cuts>
static FoundName PoolFind(std::string_view text)
{
	uint32_t number = 0;
	if (Cuts)
	{
		const auto split = SplitTrailingNumber(text);
		text = split.base;
		number = split.number;
	}
	if (text == "Foo")
		return { 5, number };
	if (text == "Foo_12")
		return { 6, number };
	return { 0, 0 };
}

static void CheckResolved(const char* what, FoundName got, int32_t index, uint32_t number)
{
	Check(got.index == index && got.number == number, what);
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

	// A wanted name through a find that cuts the number itself (the engine's) and
	// through one that does not: the same answer either way.
	CheckResolved("cutting find: a bare name", ResolveWantedName("Foo", PoolFind<true>), 5, 0);
	CheckResolved("plain find: a bare name", ResolveWantedName("Foo", PoolFind<false>), 5, 0);
	CheckResolved("cutting find: a numbered name", ResolveWantedName("Foo_3", PoolFind<true>), 5, 4);
	CheckResolved("plain find: a numbered name", ResolveWantedName("Foo_3", PoolFind<false>), 5, 4);
	CheckResolved("cutting find: a base that ends in a number", ResolveWantedName("Foo_12_3", PoolFind<true>), 6, 4);
	CheckResolved("plain find: a base that ends in a number", ResolveWantedName("Foo_12_3", PoolFind<false>), 6, 4);
	CheckResolved("cutting find: the bare base that ends in a number", ResolveWantedName("Foo_12", PoolFind<true>), 5, 13);
	CheckResolved("plain find: the whole text is the pool entry", ResolveWantedName("Foo_12", PoolFind<false>), 6, 0);
	CheckResolved("cutting find: not in the pool", ResolveWantedName("Bar_3", PoolFind<true>), 0, 0);
	CheckResolved("plain find: not in the pool", ResolveWantedName("Bar_3", PoolFind<false>), 0, 0);
	CheckResolved("plain find: a number on a name not in the pool", ResolveWantedName("Foo_x_3", PoolFind<false>), 0, 0);
	CheckResolved("an empty text finds nothing", ResolveWantedName("", PoolFind<true>), 0, 0);
	// A find that answers a cut base with a number is not taken for the base.
	CheckResolved("a base that comes back numbered is not taken",
		ResolveWantedName("Foo_12_3", [](std::string_view text) { return text == "Foo_12" ? FoundName{ 6, 2 } : FoundName{ 0, 0 }; }), 0, 0);

	std::printf("%d failed\n", s_failed);
	return s_failed ? 1 : 0;
}
