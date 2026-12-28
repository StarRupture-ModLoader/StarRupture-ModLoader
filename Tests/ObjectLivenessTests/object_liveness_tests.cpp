// Which object flags, and which FUObjectItem bit, keep an object from being
// handed out of GObjects; how a wanted name is split into an FName's index
// and number, which wanted names the name compare answers for, and when two
// names are the same.

#include "hooks/game/gobject_walk/object_liveness.h"
#include "hooks/game/gobject_walk/object_name_match.h"

#include <cstdio>

using Hooks::GObjectWalk::CheckByNameLookup;
using Hooks::GObjectWalk::IsDead;
using Hooks::GObjectWalk::NameCheck;
using Hooks::GObjectWalk::NameCheckReason;
using Hooks::GObjectWalk::NameCompareMode;
using Hooks::GObjectWalk::NameSample;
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

	// The one-time check of the by-name lookup. The pool in these tests knows
	// Foo (index 7), Bar (index 9) and Foo_3 as Foo with number 4.
	const auto goodFind = [](std::string_view text, int32_t* index, uint32_t* number)
	{
		++s_finds;
		const auto split = SplitTrailingNumber(text);
		*index = split.base == "Foo" ? 7 : split.base == "Bar" ? 9 : 0;
		*number = *index ? split.number : 0;
		return true;
	};
	const std::vector<NameSample> samples = { { "Foo", 7, 0 }, { "Bar", 9, 0 }, { "Foo_3", 7, 4 } };

	s_finds = 0;
	Check(CheckByNameLookup(true, samples, goodFind) == NameCheck::ByName && s_finds == 3, "a correct lookup passes the check, one find per sample");

	std::vector<NameSample> wrong = samples;
	wrong[1].index = 10;
	Check(CheckByNameLookup(true, wrong, goodFind) == NameCheck::Mismatch, "a wrong answer for one sample is a mismatch");
	wrong = samples;
	wrong[2].number = 5;
	Check(CheckByNameLookup(true, wrong, goodFind) == NameCheck::Mismatch, "a wrong instance number is a mismatch");

	const auto nullFind = [](std::string_view, int32_t* index, uint32_t* number) { *index = 0; *number = 0; return true; };
	Check(CheckByNameLookup(true, samples, nullFind) == NameCheck::NotFound, "a none answer is not found");
	const auto noAnswer = [](std::string_view, int32_t*, uint32_t*) { return false; };
	Check(CheckByNameLookup(true, samples, noAnswer) == NameCheck::NotFound, "no answer from the find is not found");
	const auto nullFor2nd = [](std::string_view text, int32_t* index, uint32_t* number)
	{
		*index = text == "Bar" ? 0 : text == "Foo" ? 7 : 7; *number = text == "Foo_3" ? 4 : 0; return true;
	};
	Check(CheckByNameLookup(true, samples, nullFor2nd) == NameCheck::NotFound, "a none answer for one sample is not found");

	s_finds = 0;
	Check(CheckByNameLookup(false, samples, goodFind) == NameCheck::NoRow && s_finds == 0, "no row: no find is tried");
	Check(CheckByNameLookup(true, {}, goodFind) == NameCheck::NoSample, "zero samples is no sample");
	Check(CheckByNameLookup(false, {}, goodFind) == NameCheck::NoRow, "no row wins over no sample");
	Check(std::string(NameCheckReason(NameCheck::Mismatch)) != NameCheckReason(NameCheck::NotFound)
		&& std::string(NameCheckReason(NameCheck::NoRow)) != NameCheckReason(NameCheck::NoSample), "the reasons read differently");

	// The mode: the check runs once, on the game thread, however many calls follow.
	{
		NameCompareMode mode;
		int runs = 0;
		const auto pass = [&] { ++runs; return CheckByNameLookup(true, samples, goodFind); };
		Check(!mode.UseByName(false, pass) && runs == 0, "off the game thread before the check: text, no check");
		bool all = true;
		for (int i = 0; i < 1000; ++i)
			all = all && mode.UseByName(i % 2 == 0, pass);
		Check(all && runs == 1, "a correct lookup ends in by-name, the check ran once over 1000 calls");
		Check(mode.UseByName(false, pass) && runs == 1, "other threads use by-name once it has passed");
	}
	{
		NameCompareMode mode;
		int runs = 0;
		const auto fail = [&] { ++runs; return CheckByNameLookup(true, wrong, goodFind); };
		bool any = false;
		for (int i = 0; i < 1000; ++i)
			any = any || mode.UseByName(true, fail);
		Check(!any && runs == 1, "a failed check ends in text for good, the check ran once");
	}
	{
		NameCompareMode mode;
		const auto noRow = [&] { return CheckByNameLookup(false, samples, goodFind); };
		Check(!mode.UseByName(true, noRow) && !mode.UseByName(true, [] { return NameCheck::ByName; }), "no row: text for the session");
	}

	std::printf("%d failed\n", s_failed);
	return s_failed ? 1 : 0;
}
