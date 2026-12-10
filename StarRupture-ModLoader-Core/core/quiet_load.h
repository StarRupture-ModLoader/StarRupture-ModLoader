#pragma once

#include <windows.h>

// LoadLibraryExW that fails quietly. Without this a corrupt or partly
// downloaded DLL puts a "Bad Image" box on the player's screen, and a missing
// dependency does the same. The error mode is this thread's alone and is put
// back afterwards; GetLastError() still tells why the load failed.
inline HMODULE LoadLibraryQuiet(const wchar_t* path, DWORD flags = 0)
{
    DWORD previous = 0;
    const BOOL changed = SetThreadErrorMode(GetThreadErrorMode() | SEM_FAILCRITICALERRORS, &previous);
    HMODULE module = nullptr;
    __try
    {
        module = LoadLibraryExW(path, nullptr, flags);
    }
    __finally
    {
        if (changed)
        {
            const DWORD error = GetLastError();
            SetThreadErrorMode(previous, nullptr);
            SetLastError(error);
        }
    }
    return module;
}
