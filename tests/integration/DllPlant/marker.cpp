// marker.cpp -- benign planted-DLL marker (T-H3 for S-H3 and S-L41).
//
// dll-plant.ps1 copies marker.dll under the name a tool loads (version.dll,
// VssApi.dll, wpcap.dll, ...) beside the tool and into its current folder. When
// any process loads it, DllMain writes loaded.marker beside the DLL, holding the
// full path of the loading exe, and then refuses the load. It exports nothing
// and does nothing else. A marker file after a run means the tool loaded a DLL
// from a folder it must not search.
#include <windows.h>
#include <string>

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, LPVOID)
{
    if (reason != DLL_PROCESS_ATTACH)
    {
        return TRUE;
    }
    wchar_t exe[MAX_PATH * 2] = {};
    const DWORD exeLen = ::GetModuleFileNameW(nullptr, exe, static_cast<DWORD>(std::size(exe)));
    wchar_t dll[MAX_PATH * 2] = {};
    const DWORD dllLen = ::GetModuleFileNameW(self, dll, static_cast<DWORD>(std::size(dll)));
    if (dllLen == 0 || dllLen >= std::size(dll))
    {
        return FALSE;
    }
    std::wstring marker(dll, dllLen);
    const size_t slash = marker.find_last_of(L'\\');
    marker = (slash == std::wstring::npos ? std::wstring() : marker.substr(0, slash + 1)) + L"loaded.marker";
    const HANDLE f = ::CreateFileW(marker.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f != INVALID_HANDLE_VALUE)
    {
        DWORD written = 0;
        (void)::WriteFile(f, exe, exeLen * static_cast<DWORD>(sizeof(wchar_t)), &written, nullptr);
        ::CloseHandle(f);
    }
    return FALSE;
}
