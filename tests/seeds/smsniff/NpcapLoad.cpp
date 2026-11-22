// Seed for smsniff (G3, I-9 and D-M12). The probe that showed Npcap still loads
// after HardenDllSearch() once AddSystemDllDirectory(L"Npcap") is called (78e50a3).
// Not built by run-tests. tests\integration\DllPlant\loadprobe.exe answers the
// simpler question of where a bare name resolves.
#include <windows.h>
#include <cstdio>
#include "common/DllSearch.h"
// mode 0: old smsniff sequence, cwd to the Npcap folder then a full-path load.
// mode 1: new policy only, same full-path load.
// mode 2: new policy plus AddSystemDllDirectory(L"Npcap"), as smsniff now does.
int wmain(int argc, wchar_t** argv)
{
    const int mode = argc > 1 ? _wtoi(argv[1]) : 0;
    const char* full = "C:\\Windows\\System32\\Npcap\\wpcap.dll";
    if (mode == 0)
    {
        ::SetCurrentDirectoryA("C:\\Windows\\System32\\Npcap");
    }
    if (mode >= 1)
    {
        HardenDllSearch();
    }
    if (mode >= 2)
    {
        AddSystemDllDirectory(L"Npcap");
    }
    HMODULE h = ::LoadLibraryA(full);
    const DWORD err = h ? 0 : ::GetLastError();
    wchar_t pk[MAX_PATH] = {};
    if (HMODULE p = ::GetModuleHandleW(L"Packet.dll"))
    {
        ::GetModuleFileNameW(p, pk, MAX_PATH);
    }
    const bool usable = h && ::GetProcAddress(h, "pcap_findalldevs");
    wprintf(L"mode=%d wpcap=%p err=%lu usable=%d packet=%s\n", mode, h, err, usable, pk);
}
