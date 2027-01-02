// sr-aobscan <game.exe> --layout <keys.txt>: the offset, size and bool mask of
// each key, read from the class records in the PDB that ships next to the exe.
//
// A key is "Class::Member" or "Class" (the class's size), in Dumper-7 naming,
// one per line; blank lines and lines starting with '#' are skipped. A member
// is looked up in the class first and then in its base classes, with the base
// offsets added, so an inherited member resolves through the derived class.
// A bitfield bool is reported the way FBoolProperty describes it: the byte that
// holds the bit, size 1, and the bit's mask within that byte. So is a bitfield of
// several bits that stays inside one byte; the mask then covers all its bits. A
// plain C++ bool has mask 0xFF, as its FBoolProperty does.
//
// Where reflection names a thing differently from C++, the C++ name is tried
// too, in this order:
//   * A member: the exact name; then ignoring case, as FName compares
//     (UniqueID / UniqueId); then with "_DEPRECATED" appended, which the
//     reflected name of a deprecated property drops; then, for a name ending in
//     "_<n>", without that suffix and in the same case, which Dumper-7 adds to a
//     member whose name collides with another identifier (Outer_0 for Outer).
//     A plugin's field request (FieldFromPdb) takes only the name and the
//     "_DEPRECATED" form, ignoring case, as the loader's reflection reader
//     does: the PDB must not accept a name the game refuses (an "_<n>" form).
//   * A class: the exact name; then the template behind one of the engine's
//     math aliases (FVector is UE::Math::TVector<double>, FVector3f is
//     UE::Math::TVector<float>); then, for
//     Dumper-7's "Owner_Function" parameter struct, the struct UnrealHeaderTool
//     generated for it, "Owner_eventFunction_Parms", splitting at each '_' in
//     turn, since the owner's name may hold one.
//
// A few keys name one bit of a flags member instead of a member of their own
// (kFlagBits). The member's offset and the enumerator that names the bit are
// both read from the PDB, and the answer has the bitfield's shape. A plugin's
// field request does not take such a key: reflection does not describe it.
//
// Results: OK; NOTYPE (no class of that name with a body, or no enum of the
// flag's type); AMBIGUOUS (more than one class of that name, laid out
// differently, or enums that give the flag different values); NOMEMBER (the
// class and its bases have no data member of that name; for a flag, no plain
// flags member or no such enumerator); BITFIELD (the member is a bitfield wider than 8 bits or
// crossing a byte boundary, which FBoolProperty cannot describe, or the flag
// is not one bit of its member); BADKEY.
//
// A member the PDB types as a vector register (FTransform's Translation) is
// sized as the exe's reflection data declares it (an FVector, 0x18): the PDB
// names the generated property record, and the record in the exe names the
// struct. Without that record the register's size stands.
//
// A key that resolves to a parameter struct also reports "parmsEnd" in the JSON:
// where its last data member ends, as the size is padded past it.
//
// Output is the keys as given and numbers only. Type and member names are read
// from the PDB to find the keys and are never printed: the PDB is not ours to
// publish.
#include "layout.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "bitfield.h"
#include "pdb.h"
#include "plugin_scan.h"
#include "template_name.h"
#include "vector_register.h"
#include "memory_scanner/version_map.h"

#include <oaidl.h> // VARIANT, which WIN32_LEAN_AND_MEAN leaves out of Windows.h

namespace
{
	// cvconst.h, which ships with DIA rather than with the Windows SDK.
	constexpr DWORD kSymTagData      = 7;
	constexpr DWORD kSymTagUDT       = 11;
	constexpr DWORD kSymTagEnum      = 12;
	constexpr DWORD kSymTagBaseType  = 16;
	constexpr DWORD kSymTagBaseClass = 18;
	constexpr DWORD kDataIsMember    = 7;
	constexpr DWORD kBtBool          = 10;
	constexpr int   kMaxBaseDepth    = 32;

	// The engine's math aliases (Engine/Source/Runtime/Core/Public/Math/MathFwd.h).
	constexpr struct { const char* alias; const wchar_t* type; } kMathAliases[] = {
		{ "FBox",      L"UE::Math::TBox<double>" },
		{ "FBox2D",    L"UE::Math::TBox2<double>" },
		{ "FMatrix",   L"UE::Math::TMatrix<double>" },
		{ "FPlane",    L"UE::Math::TPlane<double>" },
		{ "FQuat",     L"UE::Math::TQuat<double>" },
		{ "FRotator",  L"UE::Math::TRotator<double>" },
		{ "FSphere",   L"UE::Math::TSphere<double>" },
		{ "FTransform", L"UE::Math::TTransform<double>" },
		{ "FVector",   L"UE::Math::TVector<double>" },
		{ "FVector2D", L"UE::Math::TVector2<double>" },
		{ "FVector4",  L"UE::Math::TVector4<double>" },
		{ "FBox3f",    L"UE::Math::TBox<float>" },
		{ "FBox2f",    L"UE::Math::TBox2<float>" },
		{ "FMatrix44f", L"UE::Math::TMatrix<float>" },
		{ "FPlane4f",  L"UE::Math::TPlane<float>" },
		{ "FQuat4f",   L"UE::Math::TQuat<float>" },
		{ "FRotator3f", L"UE::Math::TRotator<float>" },
		{ "FSphere3f", L"UE::Math::TSphere<float>" },
		{ "FTransform3f", L"UE::Math::TTransform<float>" },
		{ "FVector3f", L"UE::Math::TVector<float>" },
		{ "FVector2f", L"UE::Math::TVector2<float>" },
		{ "FVector4f", L"UE::Math::TVector4<float>" },
		{ "FBox3d",    L"UE::Math::TBox<double>" },
		{ "FBox2d",    L"UE::Math::TBox2<double>" },
		{ "FMatrix44d", L"UE::Math::TMatrix<double>" },
		{ "FPlane4d",  L"UE::Math::TPlane<double>" },
		{ "FQuat4d",   L"UE::Math::TQuat<double>" },
		{ "FRotator3d", L"UE::Math::TRotator<double>" },
		{ "FSphere3d", L"UE::Math::TSphere<double>" },
		{ "FTransform3d", L"UE::Math::TTransform<double>" },
		{ "FVector3d", L"UE::Math::TVector<double>" },
		{ "FVector2d", L"UE::Math::TVector2<double>" },
		{ "FVector4d", L"UE::Math::TVector4<double>" },
	};

	// A key that names one bit of a class's flags member: the bit is the value
	// of an enumerator.
	struct FlagBit
	{
		const char*    key;
		const char*    member;
		const wchar_t* enumType;
		const wchar_t* enumerator;
	};
	constexpr FlagBit kFlagBits[] = {
		{ "FUObjectItem::Unreachable", "Flags", L"EInternalObjectFlags", L"Unreachable" },
	};

	// Any address works: the exe is not mapped, DbgHelp reads it from disk.
	constexpr DWORD64 kModuleBase = 0x140000000;

	struct Key
	{
		std::string text;
		std::string className;
		std::string member;  // empty: the class's size
	};

	struct Answer
	{
		const char* result   = "BADKEY";
		uint64_t    offset   = 0;
		uint64_t    size     = 0;
		uint32_t    boolMask = 0;
		DWORD       type     = 0;  // the member's PDB type
		bool        parms    = false;  // the class is a parameter struct found by its function's name
		uint64_t    parmsEnd = 0;      // where its last data member ends, before the padding
	};

	// FindClass's answer: the matching class records, and whether they are UHT's parameter struct.
	struct ClassMatch
	{
		std::vector<DWORD> ids;
		bool               parms = false;
	};

	std::wstring Widen(const std::string& s)
	{
		if (s.empty())
			return {};
		const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
		std::wstring out(static_cast<size_t>(n), L'\0');
		MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
		return out;
	}

	// The 8 bytes at rva of the exe file, and the base address its pointers assume.
	bool ReadExePointer(const std::wstring& exePath, uint64_t rva, uint64_t& value, uint64_t& imageBase)
	{
		std::ifstream in(exePath, std::ios::binary);
		const auto read = [&in](uint64_t at, auto& out) {
			return static_cast<bool>(in.seekg(static_cast<std::streamoff>(at)).read(reinterpret_cast<char*>(&out), sizeof(out)));
		};
		IMAGE_DOS_HEADER   dos{};
		IMAGE_NT_HEADERS64 nt{};
		if (!read(0, dos) || !read(static_cast<uint64_t>(dos.e_lfanew), nt))
			return false;
		imageBase = nt.OptionalHeader.ImageBase;
		const uint64_t sections = static_cast<uint64_t>(dos.e_lfanew) + offsetof(IMAGE_NT_HEADERS64, OptionalHeader)
			+ nt.FileHeader.SizeOfOptionalHeader;
		for (WORD i = 0; i < nt.FileHeader.NumberOfSections; ++i)
		{
			IMAGE_SECTION_HEADER section{};
			if (!read(sections + i * sizeof(section), section))
				return false;
			if (rva >= section.VirtualAddress && rva - section.VirtualAddress + sizeof(value) <= section.SizeOfRawData)
				return read(section.PointerToRawData + (rva - section.VirtualAddress), value);
		}
		return false;
	}

	class Types
	{
	public:
		Types(HANDLE session, DWORD64 base, const std::wstring& exePath)
			: session_(session), base_(base), exePath_(exePath) {}

		// The struct the exe's reflection data declares for owner's struct
		// property `member`; empty when it has no record of one. The record is
		// the FStructPropertyParams that UnrealHeaderTool generates.
		std::string ReflectedStruct(const std::string& owner, const std::string& member) const
		{
			const std::wstring record = Widen("Z_Construct_UScriptStruct_" + owner + "_Statics::NewProp_" + member);
			SYMBOL_INFOW info{};
			info.SizeOfStruct = sizeof(info);
			info.MaxNameLen   = 1;
			if (!SymFromNameW(session_, record.c_str(), &info) || info.Address < base_)
				return {};

			const std::vector<DWORD> params = Classes(L"UECodeGen_Private::FStructPropertyParams");
			Answer constructor;
			if (params.empty() || !Member(params[0], L"ScriptStructFunc", constructor, true))
				return {};

			uint64_t pointer = 0, imageBase = 0;
			if (!ReadExePointer(exePath_, info.Address - base_ + constructor.offset, pointer, imageBase) || pointer < imageBase)
				return {};

			std::vector<uint8_t> buf(sizeof(SYMBOL_INFOW) + MAX_SYM_NAME * sizeof(WCHAR));
			auto* function = reinterpret_cast<SYMBOL_INFOW*>(buf.data());
			function->SizeOfStruct = sizeof(SYMBOL_INFOW);
			function->MaxNameLen   = MAX_SYM_NAME;
			DWORD64 displacement = 0;
			if (!SymFromAddrW(session_, base_ + (pointer - imageBase), &displacement, function) || displacement != 0)
				return {};
			return AobScan::ReflectedStructName(function->Name);
		}

		bool Get(DWORD id, IMAGEHLP_SYMBOL_TYPE_INFO what, void* out) const
		{
			return SymGetTypeInfo(session_, base_, id, what, out) != FALSE;
		}

		DWORD Tag(DWORD id) const
		{
			DWORD tag = 0;
			return Get(id, TI_GET_SYMTAG, &tag) ? tag : 0;
		}

		uint64_t Length(DWORD id) const
		{
			ULONG64 length = 0;
			return Get(id, TI_GET_LENGTH, &length) ? length : 0;
		}

		std::wstring Name(DWORD id) const
		{
			WCHAR* name = nullptr;
			if (!Get(id, TI_GET_SYMNAME, &name) || !name)
				return {};
			std::wstring out(name);
			LocalFree(name);
			return out;
		}

		std::vector<DWORD> Children(DWORD id) const
		{
			DWORD count = 0;
			if (!Get(id, TI_GET_CHILDRENCOUNT, &count) || count == 0)
				return {};
			std::vector<uint8_t> buf(sizeof(TI_FINDCHILDREN_PARAMS) + count * sizeof(ULONG));
			auto* params  = reinterpret_cast<TI_FINDCHILDREN_PARAMS*>(buf.data());
			params->Count = count;
			params->Start = 0;
			if (!Get(id, TI_FINDCHILDREN, params))
				return {};
			return std::vector<DWORD>(params->ChildId, params->ChildId + count);
		}

		// Every type record of this tag named exactly name; a class record only
		// if it has a body.
		std::vector<DWORD> Named(const std::wstring& name, DWORD tag) const
		{
			struct Context
			{
				const std::wstring* name;
				DWORD               tag;
				std::vector<DWORD>  found;
			} ctx{ &name, tag, {} };
			SymEnumTypesByNameW(session_, base_, name.c_str(),
				[](PSYMBOL_INFOW s, ULONG, PVOID user) -> BOOL {
					auto* c = static_cast<Context*>(user);
					if (s->Tag == c->tag && (s->Tag != kSymTagUDT || s->Size != 0)
						&& std::wstring(s->Name, wcsnlen(s->Name, s->NameLen)) == *c->name)
						c->found.push_back(s->TypeIndex);
					return TRUE;
				}, &ctx);
			return ctx.found;
		}

		// Every class record named exactly name that has a body. Several records
		// laid out the same (one per translation unit's view) count as one.
		std::vector<DWORD> Classes(const std::wstring& name) const
		{
			return Distinct(Named(name, kSymTagUDT));
		}

		// Every class record named "Outer::name" that has a body, name ending in
		// "_Parms". A wildcard lookup walks the whole type stream, so the first
		// call indexes every nested "_Parms" record in one pass and later calls
		// read the index.
		std::vector<DWORD> NestedParms(const std::wstring& name) const
		{
			if (!parmsIndexed_)
			{
				parmsIndexed_ = true;
				SymEnumTypesByNameW(session_, base_, L"*::*_Parms",
					[](PSYMBOL_INFOW s, ULONG, PVOID user) -> BOOL {
						const std::wstring n(s->Name, wcsnlen(s->Name, s->NameLen));
						const size_t sep = n.rfind(L"::");
						if (s->Tag == kSymTagUDT && s->Size != 0 && sep != std::wstring::npos)
							(*static_cast<std::map<std::wstring, std::vector<DWORD>>*>(user))[n.substr(sep + 2)].push_back(s->TypeIndex);
						return TRUE;
					}, &parms_);
			}
			const auto it = parms_.find(name);
			return it == parms_.end() ? std::vector<DWORD>{} : Distinct(it->second);
		}

		// The value of enumerator `name` in the enum named exactly `enumName`.
		// "OK", or NOTYPE, NOMEMBER or AMBIGUOUS as the results above.
		const char* EnumValue(const std::wstring& enumName, const std::wstring& name, uint64_t& value) const
		{
			const std::vector<DWORD> enums = Named(enumName, kSymTagEnum);
			if (enums.empty())
				return "NOTYPE";

			bool seen = false;
			for (DWORD id : enums)
				for (DWORD child : Children(id))
				{
					VARIANT v{};
					if (Name(child) != name || !Get(child, TI_GET_VALUE, &v))
						continue;
					uint64_t read = 0;
					switch (v.vt)
					{
					case VT_I1: case VT_I2: case VT_I4: case VT_INT:
						read = static_cast<uint64_t>(static_cast<int64_t>(v.vt == VT_I1 ? v.cVal : v.vt == VT_I2 ? v.iVal : v.lVal));
						break;
					case VT_UI1: read = v.bVal; break;
					case VT_UI2: read = v.uiVal; break;
					case VT_UI4: case VT_UINT: read = v.ulVal; break;
					case VT_I8: case VT_UI8: read = v.ullVal; break;
					default: continue;
					}
					if (seen && read != value)
						return "AMBIGUOUS";
					value = read;
					seen = true;
				}
			return seen ? "OK" : "NOMEMBER";
		}

		// Where the last data member of the class ends. The class's size is padded past it.
		uint64_t DataEnd(DWORD udt) const
		{
			uint64_t end = 0;
			for (DWORD child : Children(udt))
			{
				DWORD kind = 0, offset = 0, type = 0;
				if (Tag(child) != kSymTagData || !Get(child, TI_GET_DATAKIND, &kind) || kind != kDataIsMember)
					continue;
				Get(child, TI_GET_OFFSET, &offset);
				Get(child, TI_GET_TYPEID, &type);
				end = std::max<uint64_t>(end, offset + Length(type));
			}
			return end;
		}

		// Finds member in the class or its bases, by the name rules above; offset is
		// from the start of the class.
		bool Member(DWORD udt, const std::wstring& member, Answer& out, bool exact = false) const
		{
			const std::wstring deprecated = member + L"_DEPRECATED";
			if (exact)
				return Find(udt, [&](const std::wstring& n) {
					return _wcsicmp(n.c_str(), member.c_str()) == 0 || _wcsicmp(n.c_str(), deprecated.c_str()) == 0; }, 0, 0, out);
			if (Find(udt, [&](const std::wstring& n) { return n == member; }, 0, 0, out)
			    || Find(udt, [&](const std::wstring& n) { return _wcsicmp(n.c_str(), member.c_str()) == 0; }, 0, 0, out)
			    || Find(udt, [&](const std::wstring& n) { return _wcsicmp(n.c_str(), deprecated.c_str()) == 0; }, 0, 0, out))
				return true;
			// Dumper-7's suffix is _0, _1, ...: no leading zero, and the base keeps its case.
			const size_t sep = member.rfind(L'_');
			if (sep == std::wstring::npos || sep == 0 || sep + 1 == member.size()
			    || member.find_first_not_of(L"0123456789", sep + 1) != std::wstring::npos
			    || (member[sep + 1] == L'0' && sep + 2 != member.size()))
				return false;
			const std::wstring renamed = member.substr(0, sep);
			return Find(udt, [&](const std::wstring& n) { return n == renamed; }, 0, 0, out);
		}

	private:
		std::vector<DWORD> Distinct(const std::vector<DWORD>& all) const
		{
			std::vector<DWORD> found;
			for (DWORD id : all)
			{
				bool seen = false;
				for (DWORD f : found)
					seen = seen || SameLayout(f, id);
				if (!seen)
					found.push_back(id);
			}
			return found;
		}

		template <typename Match>
		bool Find(DWORD udt, const Match& match, uint64_t baseOffset, int depth, Answer& out) const
		{
			const std::vector<DWORD> children = Children(udt);
			for (DWORD child : children)
			{
				DWORD kind = 0;
				if (Tag(child) != kSymTagData || !Get(child, TI_GET_DATAKIND, &kind) || kind != kDataIsMember
				    || !match(Name(child)))
					continue;
				DWORD offset = 0, type = 0;
				Get(child, TI_GET_OFFSET, &offset);
				Get(child, TI_GET_TYPEID, &type);
				DWORD bit = 0;
				if (Get(child, TI_GET_BITPOSITION, &bit))
				{
					// FBoolProperty describes the bits of one byte only.
					const AobScan::BitfieldPlace place = AobScan::PlaceBitfield(baseOffset + offset, bit, Length(child));
					if (!place.inOneByte)
					{
						out.result = "BITFIELD";
						return true;
					}
					out.offset   = place.offset;
					out.size     = 1;
					out.boolMask = place.mask;
				}
				else
				{
					DWORD baseType = 0;
					out.offset   = baseOffset + offset;
					out.size     = Length(type);
					out.type     = type;
					out.boolMask = Tag(type) == kSymTagBaseType && Get(type, TI_GET_BASETYPE, &baseType)
					               && baseType == kBtBool ? 0xFF : 0;
				}
				out.result = "OK";
				return true;
			}
			if (depth >= kMaxBaseDepth)
				return false;
			for (DWORD child : children)
			{
				if (Tag(child) != kSymTagBaseClass)
					continue;
				DWORD offset = 0, type = 0;
				Get(child, TI_GET_OFFSET, &offset);
				Get(child, TI_GET_TYPEID, &type);
				if (Find(type, match, baseOffset + offset, depth + 1, out))
					return true;
			}
			return false;
		}

		// Same size and the same data members at the same offsets.
		bool SameLayout(DWORD a, DWORD b) const
		{
			if (a == b)
				return true;
			if (Length(a) != Length(b))
				return false;
			const std::vector<DWORD> ca = Children(a), cb = Children(b);
			if (ca.size() != cb.size())
				return false;
			for (size_t i = 0; i < ca.size(); ++i)
			{
				DWORD oa = 0, ob = 0;
				Get(ca[i], TI_GET_OFFSET, &oa);
				Get(cb[i], TI_GET_OFFSET, &ob);
				if (Tag(ca[i]) != Tag(cb[i]) || oa != ob || Name(ca[i]) != Name(cb[i]))
					return false;
			}
			return true;
		}

		HANDLE  session_;
		DWORD64 base_;
		std::wstring exePath_;
		mutable bool parmsIndexed_ = false;
		mutable std::map<std::wstring, std::vector<DWORD>> parms_;
	};

	bool ReadKeys(const wchar_t* path, std::vector<Key>& keys)
	{
		std::ifstream in(path, std::ios::binary);
		if (!in)
			return false;
		std::string line;
		bool first = true;
		while (std::getline(in, line))
		{
			// Windows PowerShell 5.1 writes UTF-8 with a byte-order mark.
			if (first && line.compare(0, 3, "\xEF\xBB\xBF") == 0)
				line.erase(0, 3);
			first = false;
			while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t'))
				line.pop_back();
			size_t start = line.find_first_not_of(" \t");
			if (start == std::string::npos || line[start] == '#')
				continue;
			Key key;
			key.text = line.substr(start);
			const size_t sep = key.text.find("::");
			key.className = key.text.substr(0, sep);
			if (sep != std::string::npos)
				key.member = key.text.substr(sep + 2);
			keys.push_back(std::move(key));
		}
		return true;
	}

	// The class for a Dumper-7 name, or UHT's parameter struct for "Owner_Function".
	ClassMatch FindClass(const Types& types, const std::string& name)
	{
		std::vector<DWORD> found = types.Classes(Widen(name));
		if (found.empty() && name.find('<') != std::string::npos)
		{
			const std::string spelled = AobScan::WithEnumTemplateArgs(name);
			if (spelled != name)
				found = types.Classes(Widen(spelled));
		}
		for (const auto& math : kMathAliases)
			if (found.empty() && name == math.alias)
				found = types.Classes(math.type);
		// The owner's own name may hold a '_', so every split is tried, first to last.
		for (size_t sep = name.find('_'); found.empty() && sep != std::string::npos; sep = name.find('_', sep + 1))
		{
			if (sep == 0 || sep + 1 == name.size())
				continue;
			const std::wstring parms = Widen(name.substr(0, sep) + "_event" + name.substr(sep + 1) + "_Parms");
			// UHT leaves an event's struct at file scope and nests a function's in its Z_Construct_..._Statics.
			found = types.Classes(parms);
			if (found.empty())
				found = types.NestedParms(parms);
			if (!found.empty())
				return { std::move(found), true };
		}
		return { std::move(found), false };
	}

	Answer ResolveFlagBit(const Types& types, DWORD udt, const FlagBit& flag)
	{
		Answer answer;
		Answer member;
		if (!types.Member(udt, Widen(flag.member), member, true) || strcmp(member.result, "OK") != 0 || member.boolMask != 0)
		{
			answer.result = "NOMEMBER";
			return answer;
		}
		uint64_t value = 0;
		answer.result = types.EnumValue(flag.enumType, flag.enumerator, value);
		if (strcmp(answer.result, "OK") != 0)
			return answer;
		const AobScan::BitfieldPlace place = AobScan::PlaceFlag(member.offset, member.size, value);
		if (!place.inOneByte)
		{
			answer.result = "BITFIELD";
			return answer;
		}
		answer.offset   = place.offset;
		answer.size     = 1;
		answer.boolMask = place.mask;
		return answer;
	}

	// byName: FindClass's answers so far. A lookup by name walks the PDB's type records.
	// exactMember: the member rule of a plugin's field request (above).
	Answer Resolve(const Types& types, const Key& key, std::map<std::string, ClassMatch>& byName,
		bool exactMember = false)
	{
		Answer answer;
		if (key.className.empty() || (key.text.find("::") != std::string::npos && key.member.empty()))
			return answer;
		auto cached = byName.find(key.className);
		if (cached == byName.end())
			cached = byName.emplace(key.className, FindClass(types, key.className)).first;
		const std::vector<DWORD>& classes = cached->second.ids;
		if (classes.empty())
		{
			answer.result = "NOTYPE";
			return answer;
		}
		if (classes.size() > 1)
		{
			answer.result = "AMBIGUOUS";
			return answer;
		}
		if (key.member.empty())
		{
			answer.result = "OK";
			answer.size   = types.Length(classes[0]);
			if (cached->second.parms)
			{
				answer.parms    = true;
				answer.parmsEnd = types.DataEnd(classes[0]);
			}
			return answer;
		}
		if (!types.Member(classes[0], Widen(key.member), answer, exactMember))
		{
			if (!exactMember)
				for (const FlagBit& flag : kFlagBits)
					if (key.text == flag.key)
						return ResolveFlagBit(types, classes[0], flag);
			answer.result = "NOMEMBER";
		}
		else if (answer.type != 0 && AobScan::IsVectorRegisterType(types.Name(answer.type)))
		{
			const std::string reflected = types.ReflectedStruct(key.className, key.member);
			uint64_t reflectedSize = 0;
			if (!reflected.empty())
			{
				const std::vector<DWORD> found = FindClass(types, reflected).ids;
				if (found.size() == 1)
					reflectedSize = types.Length(found[0]);
			}
			answer.size = AobScan::MemberSize(true, answer.size, reflectedSize);
		}
		return answer;
	}
}

namespace AobScan
{
	int ScanLayout(const wchar_t* exePath, const wchar_t* keysPath, bool json)
	{
		std::vector<Key> keys;
		if (!ReadKeys(keysPath, keys) || keys.empty())
		{
			fprintf(stderr, "sr-aobscan: %ls: cannot read the key list, or it has no keys\n", keysPath);
			return kExitBadInput;
		}

		using Clock = std::chrono::steady_clock;
		const auto start  = Clock::now();
		const auto session = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(0x5354));
		const bool loaded  = LoadMatchedPdb(session, exePath, kModuleBase, 0);
		const auto loadedAt = Clock::now();
		if (!loaded)
		{
			SymCleanup(session);
			fprintf(stderr, "sr-aobscan: %ls: no matching PDB next to the exe\n", exePath);
			return kExitBadInput;
		}

		const Types types(session, kModuleBase, exePath);
		std::vector<Answer> answers;
		answers.reserve(keys.size());
		std::map<std::string, ClassMatch> classes;
		size_t ok = 0;
		for (const Key& key : keys)
		{
			answers.push_back(Resolve(types, key, classes));
			if (strcmp(answers.back().result, "OK") == 0)
				++ok;
		}
		SymCleanup(session);
		const auto doneAt = Clock::now();
		const auto ms = [](Clock::duration d) {
			return static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(d).count());
		};

		if (json)
		{
			printf("{\n  \"summary\": { \"keys\": %zu, \"ok\": %zu, \"failing\": %zu, \"loadMs\": %lld, \"resolveMs\": %lld },\n"
			       "  \"keys\": [\n", keys.size(), ok, keys.size() - ok, ms(loadedAt - start), ms(doneAt - loadedAt));
			for (size_t i = 0; i < keys.size(); ++i)
			{
				const Answer& a = answers[i];
				printf("    { \"key\": \"%s\", \"result\": \"%s\"", JsonEscape(keys[i].text).c_str(), a.result);
				if (strcmp(a.result, "OK") == 0)
				{
					if (!keys[i].member.empty())
						printf(", \"offset\": %llu", static_cast<unsigned long long>(a.offset));
					printf(", \"size\": %llu", static_cast<unsigned long long>(a.size));
					if (a.parms)
						printf(", \"parmsEnd\": %llu", static_cast<unsigned long long>(a.parmsEnd));
					if (!keys[i].member.empty())
						printf(", \"boolMask\": %u", a.boolMask);
				}
				printf(" }%s\n", i + 1 < keys.size() ? "," : "");
			}
			printf("  ]\n}\n");
		}
		else
		{
			printf("%-10s %-64s %8s %8s %4s\n", "RESULT", "KEY", "OFFSET", "SIZE", "MASK");
			for (size_t i = 0; i < keys.size(); ++i)
			{
				const Answer& a = answers[i];
				if (strcmp(a.result, "OK") != 0)
					printf("%-10s %s\n", a.result, keys[i].text.c_str());
				else if (keys[i].member.empty())
					printf("%-10s %-64s %8s %8llX\n", a.result, keys[i].text.c_str(), "-", static_cast<unsigned long long>(a.size));
				else
					printf("%-10s %-64s %8llX %8llX %4X\n", a.result, keys[i].text.c_str(),
						static_cast<unsigned long long>(a.offset), static_cast<unsigned long long>(a.size), a.boolMask);
			}
			printf("%zu keys: %zu OK, %zu failing; PDB load %lld ms, lookups %lld ms\n",
				keys.size(), ok, keys.size() - ok, ms(loadedAt - start), ms(doneAt - loadedAt));
		}
		return ok == keys.size() ? kExitOk : kExitFailed;
	}
}


namespace
{
	std::wstring g_fieldExe;

	// The PDB session --plugin's field requests read, opened on first use.
	struct FieldSession
	{
		HANDLE session = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(0x5355));
		bool   loaded  = false;
		std::unique_ptr<Types> types;
		std::map<std::string, ClassMatch> classes;
	};

	FieldSession* OpenFieldSession()
	{
		static FieldSession* opened = [] {
			auto* s = new FieldSession;
			s->loaded = !g_fieldExe.empty() && AobScan::LoadMatchedPdb(s->session, g_fieldExe, kModuleBase, 0);
			if (s->loaded)
				s->types = std::make_unique<Types>(s->session, kModuleBase, g_fieldExe);
			fprintf(stderr, "sr-aobscan: field requests read %s\n",
				s->loaded ? "the exe's PDB" : "nothing: no matching PDB next to the exe");
			return s;
		}();
		return opened;
	}

	VersionMap::LiveField FieldFromPdb(const std::string& className, const std::string& member)
	{
		VersionMap::LiveField live;
		FieldSession* s = OpenFieldSession();
		if (!s->loaded)
		{
			live.error = "no PDB to read the layout from";
			return live;
		}
		// The PDB has no packages: /Script/<Module>.<Name> is looked up by Name.
		std::string name = className;
		if (name.rfind("/Script/", 0) == 0 && name.find('.') != std::string::npos)
			name = name.substr(name.rfind('.') + 1);
		const Key key{ member.empty() ? name : name + "::" + member, name, member };
		const Answer a = Resolve(*s->types, key, s->classes, true);
		if (strcmp(a.result, "OK") != 0)
		{
			live.error = std::string(a.result) + " in the PDB";
			return live;
		}
		live.offset   = static_cast<int32_t>(a.offset);
		live.size     = static_cast<uint32_t>(a.size);
		live.isBool   = a.boolMask != 0;
		live.boolMask = static_cast<uint8_t>(a.boolMask);
		return live;
	}
}

namespace AobScan
{
	void UseLayoutForFields(const wchar_t* exePath)
	{
		g_fieldExe = exePath ? exePath : L"";
		VersionMap::SetLiveFieldSource(FieldFromPdb);
	}
}
