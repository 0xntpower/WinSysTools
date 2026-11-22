// loadprobe.cpp -- which file does a bare LoadLibrary pick?
//
//   loadprobe.exe <dll-name> [--harden] [--peek]
//
// --harden first calls SetDefaultDllDirectories(SYSTEM32 | USER_DIRS), the
// policy HardenDllSearch() applies. --peek loads with DONT_RESOLVE_DLL_REFERENCES,
// so DllMain does not run and the chosen path can be printed even for a marker.
// Without --peek a planted marker.dll fires. dll-plant.ps1 -SelfTest uses it to
// show the harness catches an unhardened load and passes a hardened one. It also
// answers questions such as where wpcap.dll or NmApi.dll resolve after the
// hardening (I-9, D-M12).
// Prints: loadprobe dll=<name> hardened=<0|1> loaded=<path|none> err=<code>
#include <windows.h>
#include <cstdio>
#include <string>

int wmain(int argc, wchar_t** argv)
{
    if (argc < 2)
    {
        std::fwprintf(stderr, L"usage: loadprobe.exe <dll-name> [--harden] [--peek]\n");
        return 2;
    }
    bool harden = false;
    bool peek = false;
    for (int i = 2; i < argc; ++i)
    {
        harden = harden || std::wstring(argv[i]) == L"--harden";
        peek = peek || std::wstring(argv[i]) == L"--peek";
    }
    if (harden && !::SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32 | LOAD_LIBRARY_SEARCH_USER_DIRS))
    {
        std::wprintf(L"loadprobe dll=%ls error=SetDefaultDllDirectories %lu\n", argv[1], ::GetLastError());
        return 2;
    }
    const HMODULE h = ::LoadLibraryExW(argv[1], nullptr, peek ? DONT_RESOLVE_DLL_REFERENCES : 0);
    const DWORD err = h != nullptr ? 0 : ::GetLastError();
    wchar_t path[MAX_PATH * 2] = {};
    if (h != nullptr && ::GetModuleFileNameW(h, path, static_cast<DWORD>(std::size(path))) == 0)
    {
        path[0] = L'?';
    }
    std::wprintf(L"loadprobe dll=%ls hardened=%d loaded=%ls err=%lu\n", argv[1], harden ? 1 : 0, h != nullptr ? path : L"none", err);
    return 0;
}
