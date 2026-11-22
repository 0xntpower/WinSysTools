// DllSearch.h -- process-wide DLL search policy for tools that run elevated.
//
// /DEPENDENTLOADFLAG in Directory.Build.targets covers only the static imports.
// A runtime LoadLibrary by bare name still searches the exe folder, the current
// directory and PATH, so a DLL planted beside an elevated tool would run with
// admin rights. HardenDllSearch() limits every later load to System32 plus the
// folders added with AddSystemDllDirectory(). Call it first in the entry point,
// before anything can load a DLL.
//
// Neither call has a useful failure path for the caller. If the policy cannot be
// set the process keeps the default search order, which is what the original uses.
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <string>

inline void HardenDllSearch()
{
    ::SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32 | LOAD_LIBRARY_SEARCH_USER_DIRS);
}

// Add a System32 subfolder (admin-owned, for example L"Npcap") to the search list,
// so a driver package installed there can find its own DLLs. Does nothing when the
// folder is absent.
inline void AddSystemDllDirectory(const wchar_t* subdir)
{
    wchar_t sys[MAX_PATH] = {};
    const UINT n = ::GetSystemDirectoryW(sys, MAX_PATH);
    if (n == 0 || n >= MAX_PATH)
    {
        return;
    }
    const std::wstring dir = std::wstring(sys) + L"\\" + subdir;
    if (::GetFileAttributesW(dir.c_str()) != INVALID_FILE_ATTRIBUTES)
    {
        ::AddDllDirectory(dir.c_str());
    }
}
