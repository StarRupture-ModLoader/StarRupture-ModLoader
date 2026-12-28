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

	// A wanted name as an FName, looked up once per call, so each object is
	// compared by two integers instead of by a string built from its name.
	// use = false: compare strings, as before.
	struct WantedName
	{
		bool     use = false;
		int32_t  index = 0;
		uint32_t number = 0;
	};

	// The wanted name is in no object's name: nothing can match.
	constexpr bool MatchesNothing(const WantedName& wanted)
	{
		return wanted.use && IsNoneName(wanted.index, wanted.number);
	}

	// Texts the name compare does not answer for, which stay on the string
	// compare: an empty text; a '/' (the string path cuts a package's name to
	// what follows it, an FName holds the whole path); non-ASCII characters;
	// and "None" or "None_<n>" (index 0 is also what a miss returns), in any case.
	constexpr bool KeepsStringCompare(std::string_view text)
	{
		if (text.empty())
			return true;
		for (const char c : text)
		{
			if (c == '/' || static_cast<unsigned char>(c) >= 0x80)
				return true;
		}

		const std::string_view base = SplitTrailingNumber(text).base;
		constexpr std::string_view none = "None";
		if (base.size() != none.size())
			return false;
		for (size_t i = 0; i < none.size(); ++i)
		{
			const char c = base[i] >= 'A' && base[i] <= 'Z' ? static_cast<char>(base[i] + ('a' - 'A')) : base[i];
			const char n = none[i] >= 'A' && none[i] <= 'Z' ? static_cast<char>(none[i] + ('a' - 'A')) : none[i];
			if (c != n)
				return false;
		}
		return true;
	}

	// The FName of a wanted text through `find`, which is the engine's find
	// call: find(text, &index, &number) fills the FName the engine has for the
	// text (it cuts a trailing "_<digits>" off the text itself, so the whole
	// text goes in) and gives index 0, number 0 when the pool has none. It
	// returns false when the engine's find is not available. One find call per
	// wanted name. use = false when the text stays on the string compare or
	// find is not available.
	template <typename FindFn>
	constexpr WantedName ResolveWantedName(std::string_view text, FindFn find)
	{
		WantedName wanted;
		if (KeepsStringCompare(text))
			return wanted;

		int32_t  index = 0;
		uint32_t number = 0;
		if (!find(text, &index, &number))
			return wanted;

		wanted.use = true;
		wanted.index = index;
		wanted.number = number;
		return wanted;
	}
}
