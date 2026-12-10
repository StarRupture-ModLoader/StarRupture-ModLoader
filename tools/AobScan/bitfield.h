#pragma once
// sr-aobscan --layout: where a bitfield member, or an enum-named bit of a flags
// member, sits in the byte that holds it.
// See layout.cpp.

#include <bit>
#include <cstdint>

namespace AobScan
{
	struct BitfieldPlace
	{
		bool     inOneByte = false;
		uint64_t offset    = 0;  // the byte that holds the field
		uint32_t mask      = 0;  // the field's bits within that byte
	};

	// A bitfield of len bits that starts at bit (counted from the storage unit at
	// memberOffset) and stays inside one byte can be described the way
	// FBoolProperty describes a bool: that byte and a mask. A wider field, or one
	// that crosses a byte boundary, cannot.
	constexpr BitfieldPlace PlaceBitfield(uint64_t memberOffset, uint64_t bit, uint64_t len)
	{
		if (len < 1 || bit % 8 + len > 8)
			return {};
		return { true, memberOffset + bit / 8, ((1u << len) - 1u) << (bit % 8) };
	}

	// The bit an enum value names inside a flags member of memberSize bytes at
	// memberOffset, as the byte that holds it. The value must be exactly one bit
	// of the member. A signed enum's top bit arrives sign-extended.
	constexpr BitfieldPlace PlaceFlag(uint64_t memberOffset, uint64_t memberSize, uint64_t value)
	{
		if (memberSize < 1 || memberSize > 8)
			return {};
		if (memberSize < 8)
			value &= (1ull << (memberSize * 8)) - 1;
		if (!std::has_single_bit(value))
			return {};
		return PlaceBitfield(memberOffset, static_cast<uint64_t>(std::countr_zero(value)), 1);
	}
}
