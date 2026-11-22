// PsInfo gathering: the per-computer driver that connects to the target registry,
// collects every field from the registry, memory, and the PDH uptime counter, and
// hands the result to the printer. Mirrors sub_140004D20, sub_140004E70,
// sub_1400035C0.
#pragma once

#include "InfoPrint.h"
#include "SubReports.h"

namespace psinfo
{
    // Strip the registry processor name: drop leading spaces, then truncate just
    // before the token that ends in "Hz". Mirrors the trim in sub_140004E70.
    [[nodiscard]] inline std::wstring TrimProcessorName(std::wstring name)
    {
        size_t start = 0;
        while (start < name.size() && name[start] == L' ')
        {
            ++start;
        }
        name.erase(0, start);
        const size_t hz = name.find(L"Hz");
        if (hz != std::wstring::npos)
        {
            size_t cut = hz;
            while (cut > 0 && name[cut] != L' ')
            {
                --cut;
            }
            name.resize(cut);
        }
        return name;
    }

    // Read the "System Up Time" performance counter for the target. Mirrors the
    // PDH path at the end of sub_140004E70. Returns seconds since boot.
    inline bool QueryUptime(const std::wstring& computer, long long& seconds)
    {
        PDH_HQUERY query = nullptr;
        if (::PdhOpenQueryW(nullptr, 0, &query) != ERROR_SUCCESS)
        {
            return false;
        }
        wchar_t path[MAX_PATH] = {};
        ::swprintf(path, std::size(path), L"\\\\%s\\System\\System Up Time", computer.c_str());
        PDH_HCOUNTER counter = nullptr;
        bool ok = false;
        if (::PdhAddCounterW(query, path, 0, &counter) == ERROR_SUCCESS &&
            ::PdhCollectQueryData(query) == ERROR_SUCCESS)
        {
            PDH_FMT_COUNTERVALUE value = {};
            if (::PdhGetFormattedCounterValue(counter, PDH_FMT_LARGE, nullptr, &value) == ERROR_SUCCESS)
            {
                seconds = value.largeValue;
                ok = true;
            }
        }
        ::PdhCloseQuery(query);
        return ok;
    }

    // Access for the hotfix sources. A 32-bit build under WOW64 reads them from
    // the 64-bit view, every other key from its own view, as the original's
    // IsWow64Process check in sub_140004E70 does.
    [[nodiscard]] inline REGSAM HotfixAccess()
    {
        BOOL wow64 = FALSE;
        if (::IsWow64Process(::GetCurrentProcess(), &wow64) && wow64)
        {
            return kRead | KEY_WOW64_64KEY;
        }
        return kRead;
    }

    // Wipe the progress line on stderr: a CR, one space short of the console
    // width of stdout, and a CR. With stdout redirected the width stays 0 and
    // only the two CRs are written. Mirrors sub_140002F80, which caches the
    // width once a query succeeds.
    inline void ClearProgressLine()
    {
        static SHORT width = 0;
        if (width == 0)
        {
            CONSOLE_SCREEN_BUFFER_INFO info = {};
            if (::GetConsoleScreenBufferInfo(::GetStdHandle(STD_OUTPUT_HANDLE), &info))
            {
                width = info.dwSize.X;
            }
        }
        const std::wstring blanks(width > 1 ? static_cast<size_t>(width - 1) : 0, L' ');
        std::fwprintf(stderr, L"\r%s\r", blanks.c_str());
    }

    inline bool Collect(const Options& opt, HKEY root, const std::wstring& computer, SystemData& d)
    {
        RegKey nt;
        if (!nt.Open(root, L"Software\\Microsoft\\Windows NT\\CurrentVersion", kRead))
        {
            return false;
        }
        const std::wstring csd = ReadString(nt.key, L"CSDVersion");
        if (!csd.empty())
        {
            d.csdVersion = csd;
        }
        d.subVersion = ReadString(nt.key, L"SubVersionNumber");
        d.buildNumber = ReadString(nt.key, L"CurrentBuildNumber");
        d.currentType = ReadString(nt.key, L"CurrentType");
        d.currentVersion = ReadString(nt.key, L"CurrentVersion");
        d.productName = ReadString(nt.key, L"ProductName");
        d.registeredOrg = ReadString(nt.key, L"RegisteredOrganization");
        d.registeredOwner = ReadString(nt.key, L"RegisteredOwner");
        d.systemRoot = ReadString(nt.key, L"SystemRoot");

        for (int i = 0; i < 10; ++i)
        {
            wchar_t sub[160] = {};
            ::swprintf(sub, std::size(sub),
                       L"SYSTEM\\CurrentControlSet\\Control\\Class\\"
                       L"{4D36E968-E325-11CE-BFC1-08002BE10318}\\00%02d",
                       i);
            RegKey video;
            if (video.Open(root, sub, kRead))
            {
                d.videoDriver = ReadString(video.key, L"DriverDesc");
                break;
            }
        }

        RegKey ie;
        if (ie.Open(root, L"Software\\Microsoft\\Internet Explorer\\Version Vector", kRead))
        {
            d.ieVersion = ReadString(ie.key, L"IE");
        }

        if (opt.hotfixes)
        {
            const REGSAM access = HotfixAccess();
            CollectUpdates(root, L"Software\\Microsoft\\Updates", d.hotfixList, access);
            CollectHotfixKeys(root, d.hotfixList, access);
            CollectIeVersions(root, d.hotfixList, access);
        }
        if (opt.software)
        {
            CollectSoftware(root, d.appList);
        }

        RegKey env;
        if (env.Open(root, L"System\\CurrentControlSet\\Control\\Session Manager\\Environment", kRead))
        {
            d.numProcessors = ReadString(env.key, L"number_of_processors");
            d.processorId = ReadString(env.key, L"processor_identifier");
        }

        RegKey po;
        if (po.Open(root, L"System\\CurrentControlSet\\Control\\ProductOptions", kRead))
        {
            d.productType = ReadString(po.key, L"ProductType");
            d.productSuite = ReadString(po.key, L"ProductSuite");
        }

        RegKey cpu;
        if (cpu.Open(root, L"Hardware\\Description\\System\\CentralProcessor\\0", kRead))
        {
            d.mhz = ReadDword(cpu.key, L"~MHz");
            d.processorName = TrimProcessorName(ReadString(cpu.key, L"ProcessorNameString"));
        }

        MEMORYSTATUSEX mem = {};
        mem.dwLength = sizeof(mem);
        ::GlobalMemoryStatusEx(&mem);
        d.totalPhys = mem.ullTotalPhys;

        ::swscanf_s(d.currentVersion.c_str(), L"%d.%d", &d.verMajor, &d.verMinor);

        if (opt.disks)
        {
            CollectVolumes(d.volumeList);
        }

        long long upSeconds = 0;
        if (QueryUptime(computer, upSeconds))
        {
            d.uptimeValid = true;
            d.days = upSeconds / 86400;
            d.hours = upSeconds % 86400 / 3600;
            d.minutes = upSeconds % 3600 / 60;
            d.seconds = upSeconds % 60;
        }
        return true;
    }

    // Open the registry root for the target: the local hive directly, or the
    // remote machine through RegConnectRegistry with optional impersonation.
    // Mirrors sub_1400035C0 for the remote path, which prints its own error
    // first. sub_140004D20 then wipes the progress line and prints the error
    // again under "Could not connect to".
    //
    // With -u, a failed LogonUserW or ImpersonateLoggedOnUser ends this computer
    // with the error, as the original does (S-L44). A wrong password still
    // passes here, because NEW_CREDENTIALS does not check it, and fails at
    // RegConnectRegistryW as before.
    inline bool ConnectRoot(const Options& opt, const std::wstring& computer, const std::wstring& local, HKEY& root,
                            bool& remote, rews::UniqueHandle& token, bool& impersonating)
    {
        if (::_wcsicmp(computer.c_str(), local.c_str()) == 0)
        {
            root = HKEY_LOCAL_MACHINE;
            remote = false;
            return true;
        }
        remote = true;
        if (opt.haveUser)
        {
            std::wstring domain = L".";
            std::wstring user = opt.user;
            const size_t slash = user.find(L'\\');
            if (slash != std::wstring::npos)
            {
                domain = user.substr(0, slash);
                user = user.substr(slash + 1);
            }
            if (!::LogonUserW(user.c_str(), domain.c_str(), opt.password.c_str(), LOGON32_LOGON_NEW_CREDENTIALS,
                              LOGON32_PROVIDER_WINNT50, token.put()) ||
                !::ImpersonateLoggedOnUser(token.get()))
            {
                const DWORD err = ::GetLastError();
                std::fwprintf(stderr, L"Cannot log on to %s:\n", computer.c_str());
                pstools::PrintSystemError(err);
                ClearProgressLine();
                std::fwprintf(stderr, L"Could not connect to %s:\n", computer.c_str());
                pstools::PrintSystemError(err);
                return false;
            }
            impersonating = true;
        }
        const std::wstring unc = L"\\\\" + computer;
        const LSTATUS st = ::RegConnectRegistryW(unc.c_str(), HKEY_LOCAL_MACHINE, &root);
        if (st != ERROR_SUCCESS)
        {
            std::fwprintf(stderr, L"Cannot connect to remote registry on %s:\n", computer.c_str());
            pstools::PrintSystemError(static_cast<DWORD>(st));
            ClearProgressLine();
            std::fwprintf(stderr, L"Could not connect to %s:\n", computer.c_str());
            pstools::PrintSystemError(static_cast<DWORD>(st));
            return false;
        }
        return true;
    }

    // The progress text follows sub_140004D20 and sub_140004E70: "Connecting to"
    // for a remote computer, wiped once connected, then "Querying information
    // for", wiped once the data is in. A failure wipes the line before its error
    // even under -c. Each progress print flushes stdout, as the original does.
    inline bool PerComputer(const char* computerA, const std::wstring& local)
    {
        const std::wstring computer = Widen(computerA);
        const bool isLocal = ::_wcsicmp(computer.c_str(), local.c_str()) == 0;
        if (!isLocal && !g_opt.csv)
        {
            std::fwprintf(stderr, L"\rConnecting to %s...", computer.c_str());
        }
        if (!isLocal)
        {
            std::fflush(stdout);
        }

        HKEY root = nullptr;
        bool remote = false;
        rews::UniqueHandle token;
        bool impersonating = false;
        const bool connected = ConnectRoot(g_opt, computer, local, root, remote, token, impersonating);
        if (connected && remote && !g_opt.csv)
        {
            ClearProgressLine();
        }
        if (connected && !g_opt.csv)
        {
            std::fwprintf(stderr, L"Querying information for %s...", computer.c_str());
        }
        if (connected)
        {
            std::fflush(stdout);
        }

        SystemData data;
        const bool ok = connected && Collect(g_opt, root, computer, data);
        const DWORD collectErr = ::GetLastError();

        if (connected && remote && root != nullptr)
        {
            ::RegCloseKey(root);
        }
        if (impersonating)
        {
            static_cast<void>(::RevertToSelf());
        }
        if (!connected)
        {
            return false;
        }

        if (!ok)
        {
            ClearProgressLine();
            std::fwprintf(stderr, L"Unable to query system information for %s:\n", computer.c_str());
            pstools::PrintSystemError(collectErr);
            return false;
        }
        if (!g_opt.csv)
        {
            ClearProgressLine();
        }

        PrintInfo(computer, data);
        return true;
    }
} // namespace psinfo
