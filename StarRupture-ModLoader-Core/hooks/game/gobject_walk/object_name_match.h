#pragma once

#include <cstdint>
#include <string_view>

namespace Hooks::GObjectWalk
{
	// A wanted name cut the way the engine cuts an FName's text: a trailing
	// "_<digits>" is the instance number, and the FName stores Number as that
	// value plus one. number 0 = the text has no instance number.
	struct NameSplit
	{
		std::string_view base;
		uint32_t         number;
	};

	// Splits at the LAST '_'. The suffix must be one to nine digits, with no
	// leading zero unless it is exactly "0" (the engine keeps "Foo_01" whole),
	// and the base must not be empty. "Foo_0" -> ("Foo", 1); "Foo_12_3" ->
	// ("Foo_12", 4); "Foo", "Foo_", "Foo_01", "_5" and ten or more digits stay
	// whole with number 0.
	constexpr NameSplit SplitTrailingNumber(std::string_view text)
	{
		const size_t underscore = text.rfind('_');
		if (underscore == std::string_view::npos || underscore == 0)
			return { text, 0 };

		const std::string_view digits = text.substr(underscore + 1);
		if (digits.empty() || digits.size() > 9)
			return { text, 0 };
		if (digits.size() > 1 && digits[0] == '0')
			return { text, 0 };

		uint32_t value = 0;
		for (const char c : digits)
		{
			if (c < '0' || c > '9')
				return { text, 0 };
			value = value * 10 + static_cast<uint32_t>(c - '0');
		}
		return { text.substr(0, underscore), value + 1 };
	}

	// Two FNames are the same name when index and number both agree. The index
	// is the engine's case-insensitive name-pool slot, so the compare ignores
	// case like the string compare it replaces.
	constexpr bool SameName(int32_t objIndex, uint32_t objNumber, int32_t wantIndex, uint32_t wantNumber)
	{
		return objIndex == wantIndex && objNumber == wantNumber;
	}

	// What FName::FName(const wchar_t*, FNAME_Find) hands back for a name that
	// is not in the pool: index 0 and number 0, the same as "None".
	constexpr bool IsNoneName(int32_t index, uint32_t number)
	{
		return index == 0 && number == 0;
	}

	struct FoundName
	{
		int32_t  index;
		uint32_t number;
	};

	// The FName of a wanted text through `find`, which is the engine's find
	// call: find(text) returns the FName for the text, index 0 and number 0
	// when the pool has none. The engine cuts a trailing "_<digits>" off the
	// text itself, so the whole text goes first; only when that finds nothing
	// is the suffix cut here and the base looked up on its own, which covers a
	// find that does not cut. Nothing found in either way = none. The base is
	// taken only as a plain name (number 0): an engine that had cut it again
	// would have found the whole text already.
	template <typename FindFn>
	constexpr FoundName ResolveWantedName(std::string_view wanted, FindFn find)
	{
		const FoundName whole = find(wanted);
		if (!IsNoneName(whole.index, whole.number))
			return whole;

		const NameSplit split = SplitTrailingNumber(wanted);
		if (split.number == 0)
			return { 0, 0 };

		const FoundName base = find(split.base);
		if (IsNoneName(base.index, base.number) || base.number != 0)
			return { 0, 0 };
		return { base.index, split.number };
	}
}
