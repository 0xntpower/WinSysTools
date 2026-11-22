// PsService: a service viewer and controller over the Service Control Manager.
// Source-accurate C++20 console reconstruction of PsService64.exe v2.26. The RE
// map (sub_ addresses per routine) and validation evidence are in
// analysis/PsService.md. The shared banner, EULA gate, and system-error printer
// come from ../common/PsTools.h, reused read-only.

#include "CommandLine.h"
#include "ServiceCommands.h"

#include "../common/Wipe.h"

#include <clocale>

namespace
{
    constexpr pstools::Banner kBanner{
        "PsService",
        "2.26",
        "Service information and configuration utility",
        "Independent source-accurate recreation of PsService by Sysinternals, through reverse engineering and "
        "rewritten in modern C++20.",
        "Author: 0xntpower",
    };

    constexpr char kApp[] = "PsService";
} // namespace

int wmain(int argc, wchar_t** argv)
{
    using namespace psservice;

    std::setlocale(LC_ALL, "");

    const bool noBanner = pstools::StripFlag(argc, argv, L"-nobanner", L"/nobanner");
    pstools::PrintBanner(kBanner, noBanner);

    const bool acceptFlag = pstools::StripFlag(argc, argv, L"-accepteula", L"/accepteula");
    if (!pstools::AcceptEula(kApp, acceptFlag))
    {
        std::fprintf(stderr, "Eula declined.\n\n");
        return 1;
    }

    const HMODULE advapi = ::GetModuleHandleW(L"advapi32.dll");
    g_queryServiceConfig2W = reinterpret_cast<QueryServiceConfig2WFn>(
        reinterpret_cast<void*>(::GetProcAddress(advapi, "QueryServiceConfig2W")));

    CommandLine cmd;
    const rews::WipeOnExit<std::wstring> wipePassword(cmd.password); // S-M22
    if (!ParseCommandLine(argc, argv, cmd))
    {
        PrintUsage(argv[0], 0);
        return -1;
    }

    if (cmd.haveUser && !cmd.havePassword)
    {
        cmd.password = pstools::PromptHiddenPasswordW();
        cmd.havePassword = true;
    }

    const std::wstring local = pstools::LocalComputerNameW();
    bool remote = false;
    if (cmd.haveMachine && cmd.machine.size() > 2)
    {
        remote = ::_wcsicmp(cmd.machine.c_str() + 2, local.c_str()) != 0;
    }

    if (!remote)
    {
        ScHandle scm(::OpenSCManagerW(nullptr, L"ServicesActive", kScmAccess));
        if (!scm)
        {
            std::wprintf(L"Unable to access Service Control Manager:\n");
            pstools::PrintSystemError(::GetLastError());
            return -1;
        }
        g_machine = L"\\\\" + local;
        return Dispatch(scm.get(), cmd.code, cmd.args, argv[0]) ? 0 : 1;
    }

    const std::wstring bareName = cmd.machine.substr(2);
    if (cmd.haveUser)
    {
        if (!pstools::RemoteConnect(bareName.c_str(), cmd.user.c_str(), cmd.password.c_str()))
        {
            std::wprintf(L"Unable to connect to %s:\n", cmd.machine.c_str());
            pstools::PrintSystemError(::GetLastError());
            return -1;
        }
    }

    g_machine = cmd.machine;
    ScHandle scm(::OpenSCManagerW(cmd.machine.c_str(), L"ServicesActive", kScmAccess));
    if (scm)
    {
        const bool ok = Dispatch(scm.get(), cmd.code, cmd.args, argv[0]);
        if (cmd.haveUser)
        {
            pstools::RemoteDisconnect(bareName.c_str());
        }
        return ok ? 0 : 1;
    }

    std::wprintf(L"Unable to access Service Control Manager on %s:\n", g_machine.c_str());
    pstools::PrintSystemError(::GetLastError());
    if (cmd.haveUser)
    {
        pstools::RemoteDisconnect(bareName.c_str());
    }
    return -1;
}
