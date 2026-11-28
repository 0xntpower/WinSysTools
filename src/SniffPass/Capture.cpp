// Capture.cpp -- backend probing and adapter enumeration. The WinPcap probe mirrors
// sub_140010A10 in the original: load wpcap.dll, resolve every pcap entry point, and
// treat the backend as usable only when the whole set resolves. The Network Monitor
// backends follow the same pattern against npptools.dll and NmApi.dll. The function
// pointer types are declared inline so no capture SDK is needed to build.
//
// No entry point here is ever called. Resolving a symbol only proves the driver is
// present. Starting a real capture would mean reading live packets, which this
// recreation never does.
#include "Capture.h"
#include <windows.h>
#include <iphlpapi.h>
#include <shlobj.h>

namespace
{
    // Require that every name in the list resolves in an already loaded module.
    bool AllProcsPresent(HMODULE h, const char* const* procs, int count)
    {
        if (!h) return false;
        bool ok = true;
        for (int i = 0; i < count && ok; ++i)
            if (!::GetProcAddress(h, procs[i])) ok = false;
        ::FreeLibrary(h);
        return ok;
    }

    // A bare-name load. HardenDllSearch() runs first in wWinMain, so this searches
    // System32 and the folders added with AddDllDirectory only, never the exe folder,
    // the current directory or PATH. The original's LoadLibraryA searched all of those.
    bool AllProcsPresent(const wchar_t* dll, const char* const* procs, int count)
    {
        return AllProcsPresent(::LoadLibraryW(dll), procs, count);
    }

    bool WinPcapAvailable()
    {
        static const char* const procs[] = {
            "pcap_findalldevs_ex", "pcap_freealldevs", "pcap_open", "pcap_close",
            "pcap_next_ex", "pcap_loop", "pcap_compile", "pcap_setfilter",
            "pcap_freecode", "pcap_next", "pcap_findalldevs", "pcap_open_live",
            "pcap_open_offline", "pcap_dispatch",
        };
        return AllProcsPresent(L"wpcap.dll", procs, (int)(sizeof(procs) / sizeof(procs[0])));
    }

    bool NetMon3Available()
    {
        static const char* const procs[] = {
            "NmApiInitialize", "NmApiClose", "NmConfigAdapter", "NmGetAdapter",
            "NmGetAdapterCount", "NmOpenCaptureEngine", "NmStartCapture", "NmStopCapture",
            "NmGetRawFrame", "NmGetRawFrameLength", "NmCloseHandle", "NmGetFrame",
            "NmGetFrameCount", "NmOpenCaptureFile",
        };
        constexpr int count = static_cast<int>(sizeof(procs) / sizeof(procs[0]));
        if (AllProcsPresent(L"NmApi.dll", procs, count)) return true;
        // Network Monitor 3.x installs NmApi.dll in its own folder, which the original
        // reached through PATH. The hardened search no longer looks there (D-M12), so the
        // default install folder is tried by full path. Program Files is admin-owned, and
        // the DLL's own dependencies resolve from that folder and System32 only.
        const std::wstring path = NetMon3DefaultPath();
        if (path.empty()) return false;
        return AllProcsPresent(::LoadLibraryExW(path.c_str(), nullptr,
                                                LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32),
                               procs, count);
    }

    bool NetMonAvailable()
    {
        static const char* const procs[] = {
            "CreateNPPInterface", "DestroyBlob", "GetNetworkInfoFromBlob", "GetNPPBlobTable",
        };
        return AllProcsPresent(L"npptools.dll", procs, (int)(sizeof(procs) / sizeof(procs[0])));
    }

    std::wstring fromAnsi(const char* s)
    {
        if (!s || !*s) return {};
        int n = ::MultiByteToWideChar(CP_ACP, 0, s, -1, nullptr, 0);
        std::wstring w(n ? n - 1 : 0, L'\0');
        if (n > 1) ::MultiByteToWideChar(CP_ACP, 0, s, -1, w.data(), n);
        return w;
    }
}

std::wstring NetMon3DefaultPath()
{
    PWSTR folder = nullptr;
    std::wstring path;
    if (SUCCEEDED(::SHGetKnownFolderPath(FOLDERID_ProgramFiles, KF_FLAG_DEFAULT, nullptr, &folder)) && folder)
        path = std::wstring(folder) + L"\\Microsoft Network Monitor 3\\NmApi.dll";
    ::CoTaskMemFree(folder);
    return path;
}

std::vector<Adapter> EnumerateAdapters()
{
    std::vector<Adapter> out;
    HMODULE h = ::LoadLibraryW(L"iphlpapi.dll");
    if (!h) return out;

    // The real IP_ADAPTER_INFO from <iphlpapi.h> (I-1). The function is still resolved
    // at run time, as the original does, so no import library is needed.
    auto getInfo = reinterpret_cast<decltype(&::GetAdaptersInfo)>(::GetProcAddress(h, "GetAdaptersInfo"));
    if (getInfo)
    {
        ULONG size = 0;
        if (getInfo(nullptr, &size) == ERROR_BUFFER_OVERFLOW && size > 0)
        {
            std::vector<BYTE> buf(size);
            auto* info = reinterpret_cast<IP_ADAPTER_INFO*>(buf.data());
            if (getInfo(info, &size) == NO_ERROR)
            {
                for (auto* p = info; p; p = p->Next)
                {
                    Adapter a;
                    a.name = fromAnsi(p->AdapterName);
                    a.description = fromAnsi(p->Description);
                    out.push_back(std::move(a));
                }
            }
        }
    }
    ::FreeLibrary(h);
    return out;
}

bool IsBackendAvailable(int method)
{
    switch (method)
    {
    case CAP_RAW:     return true;                 // WS2_32 raw sockets, no driver needed
    case CAP_WINPCAP: return WinPcapAvailable();
    case CAP_NETMON:  return NetMonAvailable();
    case CAP_NETMON3: return NetMon3Available();
    default:          return false;
    }
}

const wchar_t* CaptureMethodName(int method)
{
    switch (method)
    {
    case CAP_RAW:     return L"Raw Sockets";
    case CAP_WINPCAP: return L"WinPcap Packet Capture Driver";
    case CAP_NETMON:  return L"Network Monitor Driver";
    case CAP_NETMON3: return L"Network Monitor Driver 3.x";
    default:          return L"Unknown";
    }
}
