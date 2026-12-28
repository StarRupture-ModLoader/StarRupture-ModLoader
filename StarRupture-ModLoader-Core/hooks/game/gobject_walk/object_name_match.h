#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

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

	// What the one-time check of the by-name lookup found.
	enum class NameCheck
	{
		ByName,     // every sample name came back as the object's own name
		NoRow,      // no find available: no version map row and no pattern match
		NotFound,   // a sample name came back as none, or the find gave no answer
		Mismatch,   // a sample name came back as another name
		NoSample    // the object array gave no usable name to try
	};

	// A live object's name as the string compare reads it, and the FName the
	// object itself carries.
	struct NameSample
	{
		std::string text;
		int32_t     index = 0;
		uint32_t    number = 0;
	};

	// The words the log line uses for a result.
	constexpr const char* NameCheckReason(NameCheck result)
	{
		switch (result)
		{
		case NameCheck::ByName:   return "every sample name matched";
		case NameCheck::NoRow:    return "no row or pattern for the name lookup";
		case NameCheck::NotFound: return "a known name was not found by the name lookup";
		case NameCheck::Mismatch: return "the name lookup gave another name than the object's own";
		case NameCheck::NoSample: return "no name to check the name lookup with";
		}
		return "";
	}

	// Does `find` give each sample text back as the FName its object carries?
	// available = the find exists in this build. Anything but a full match
	// (also no samples at all) is a reason to stay on the string compare.
	template <typename FindFn>
	NameCheck CheckByNameLookup(bool available, const std::vector<NameSample>& samples, FindFn find)
	{
		if (!available)
			return NameCheck::NoRow;
		if (samples.empty())
			return NameCheck::NoSample;

		for (const NameSample& sample : samples)
		{
			int32_t  index = 0;
			uint32_t number = 0;
			if (!find(std::string_view(sample.text), &index, &number) || index == 0)
				return NameCheck::NotFound;
			if (!SameName(sample.index, sample.number, index, number))
				return NameCheck::Mismatch;
		}
		return NameCheck::ByName;
	}

	// Which way the lookups compare for the session: unknown until the check
	// has run, then by name or by text for good. The check runs once, on the
	// game thread; any other thread compares text until it has passed.
	class NameCompareMode
	{
	public:
		// True = compare by name. check() returns the NameCheck result.
		template <typename CheckFn>
		bool UseByName(bool onGameThread, CheckFn check)
		{
			const int state = m_state.load(std::memory_order_acquire);
			if (state != kUnknown)
				return state == kByName;
			if (!onGameThread)
				return false;

			const bool byName = check() == NameCheck::ByName;
			m_state.store(byName ? kByName : kText, std::memory_order_release);
			return byName;
		}

	private:
		static constexpr int kUnknown = 0;
		static constexpr int kByName = 1;
		static constexpr int kText = 2;
		std::atomic<int> m_state{ kUnknown };
	};
}
