#pragma once

// Whether the loader opens its OS console, from the command line and
// modloader.ini [Console] ShowConsole. Header-only so a test can reach it.

#include <cwchar>

#include "core/command_line_log.h"

namespace ServerConsole
{
	// Whole switches only, so -consoleblah does not count. -noconsole wins over
	// the on switches and the ini.
	inline bool ShouldOpen(const wchar_t* cmdLine, bool showConsole)
	{
		const std::vector<std::wstring> tokens = CommandLineLog::Split(cmdLine);
		for (size_t i = 1; i < tokens.size(); ++i)
		{
			const wchar_t* token = tokens[i].c_str();
			if (_wcsicmp(token, L"-noconsole") == 0)
				return false;
			if (_wcsicmp(token, L"-console") == 0 ||
			    _wcsicmp(token, L"-mlconsole") == 0 ||
			    _wcsicmp(token, L"-modloaderconsole") == 0)
				showConsole = true;
		}
		return showConsole;
	}
}
