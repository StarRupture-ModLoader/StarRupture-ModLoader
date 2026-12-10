#pragma once
// sr-aobscan --layout: the PDB's spelling of a template class whose arguments are enums.
// See layout.cpp.

#include <cctype>
#include <string>

namespace AobScan
{
	// The PDB writes an enum template argument with its keyword, "TClassMap<enum EClassRepNodeMapping>",
	// where a key says "TClassMap<EClassRepNodeMapping>". This is name with "enum " put before each
	// top-level argument that is a plain type name. An argument that already starts with enum, class
	// or struct, a builtin type, a pointer or reference, a number, or a template of its own is left
	// alone. A name with no template arguments comes back unchanged.
	inline std::string WithEnumTemplateArgs(const std::string& name)
	{
		const auto word = [](const std::string& text, size_t at) {
			size_t end = at;
			while (end < text.size() && (isalnum(static_cast<unsigned char>(text[end])) || text[end] == '_'))
				++end;
			return text.substr(at, end - at);
		};
		// Whether an argument is a type name that "enum " can stand before.
		const auto isEnumName = [&](const std::string& arg) {
			if (arg.empty() || !(isalpha(static_cast<unsigned char>(arg[0])) || arg[0] == '_' || arg[0] == ':'))
				return false;
			if (arg.find_first_of("<*&") != std::string::npos)
				return false;
			static const char* const kLeftAlone[] = {
				"enum", "class", "struct", "union", "const", "volatile",
				"int", "unsigned", "signed", "short", "long", "char", "wchar_t", "char8_t", "char16_t", "char32_t",
				"bool", "float", "double", "void", "__int8", "__int16", "__int32", "__int64",
			};
			const std::string first = word(arg, 0);
			for (const char* keyword : kLeftAlone)
				if (first == keyword)
					return false;
			return true;
		};

		std::string out;
		size_t copied = 0, argStart = 0;
		int depth = 0;
		const auto endArg = [&](size_t end) {
			size_t start = argStart;
			while (start < end && isspace(static_cast<unsigned char>(name[start])))
				++start;
			size_t stop = end;
			while (stop > start && isspace(static_cast<unsigned char>(name[stop - 1])))
				--stop;
			if (isEnumName(name.substr(start, stop - start)))
			{
				out.append(name, copied, start - copied);
				out += "enum ";
				copied = start;
			}
		};
		for (size_t i = 0; i < name.size(); ++i)
		{
			if (name[i] == '<')
			{
				if (++depth == 1)
					argStart = i + 1;
			}
			else if (name[i] == ',' && depth == 1)
			{
				endArg(i);
				argStart = i + 1;
			}
			else if (name[i] == '>' && depth > 0 && --depth == 0)
				endArg(i);
		}
		out.append(name, copied, std::string::npos);
		return out;
	}
}
