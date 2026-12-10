#pragma once
// sr-aobscan --layout: a member stored in a SIMD register. FTransform keeps its
// Translation as a VectorRegister4Double (0x20 bytes in the PDB), while the
// game's reflection data declares an FVector (0x18), which is what the version
// map holds and what a reader of the member may touch. See layout.cpp.

#include <cstdint>
#include <cwctype>
#include <string>

namespace AobScan
{
	// VectorRegister4Float, VectorRegister4Double and the like.
	inline bool IsVectorRegisterType(const std::wstring& pdbType)
	{
		return pdbType.rfind(L"VectorRegister", 0) == 0;
	}

	// The struct a reflection constructor builds: "FVector" from
	// Z_Construct_UScriptStruct_FVector, plain or decorated. Empty for any
	// other symbol.
	inline std::string ReflectedStructName(const std::wstring& symbol)
	{
		constexpr wchar_t kPrefix[] = L"Z_Construct_UScriptStruct_";
		size_t at = symbol.find(kPrefix);
		if (at == std::wstring::npos)
			return {};
		std::string name;
		for (at += wcslen(kPrefix); at < symbol.size() && (iswalnum(symbol[at]) || symbol[at] == L'_'); ++at)
			name += static_cast<char>(symbol[at]);
		return name;
	}

	// The size to report for a member. A register member takes the size of the
	// type reflection declares for it; with none (reflectedSize 0), or one that
	// does not fit in the register, and for every other member, the PDB's size
	// stands.
	constexpr uint64_t MemberSize(bool vectorRegister, uint64_t pdbSize, uint64_t reflectedSize)
	{
		return vectorRegister && reflectedSize != 0 && reflectedSize <= pdbSize ? reflectedSize : pdbSize;
	}
}
