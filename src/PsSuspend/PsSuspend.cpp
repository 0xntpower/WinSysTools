// PsSuspend -- suspends or resumes a process by PID or name, on the local machine
// or a remote one. Source-accurate C++20 console reconstruction of Sysinternals
// pssuspend64.exe v1.08. main is sub_140005B30. The argument parse, the local and
// remote engine, and the result reporting live in the headers beside this file.
// The shared banner, EULA gate, error printer, and remote connect come from
// ../common/PsTools.h, reused read only. See analysis/PsSuspend.md for the sub_ map.

#include "../common/AnsiArgs.h"
#include "../common/Wipe.h"
#include "CommandLine.h"
#include "Report.h"
#include "SuspendEngine.h"

namespace
{
    // Banner fields. Name, version and description are the original's version-resource
    // values, so banner line one matches it. The last two slots carry the recreation
    // credit in place of the copyright and company lines.
    constexpr pstools::Banner kBanner{
        "PsSuspend",
        "1.08",
        "Process Suspender",
        "Independent source-accurate recreation of PsSuspend by Sysinternals, through reverse engineering and "
        "rewritten in modern C++20.",
        "Author: 0xntpower",
    };

    // The EULA app name, matching HKCU\Software\Sysinternals\PsSuspend.
    constexpr char kApp[] = "PsSuspend";
} // namespace

// The tool body keeps the original's ANSI argv. wmain narrows it without best
// fit and refuses an argument the code page cannot hold (B-M5).
static int AnsiMain(int argc, char** argv)
{
    using namespace pssuspend;

    const bool noBanner = pstools::StripFlag(argc, argv, "-nobanner", "/nobanner");
    pstools::PrintBanner(kBanner, noBanner);

    const bool acceptFlag = pstools::StripFlag(argc, argv, "-accepteula", "/accepteula");
    if (!pstools::AcceptEula(kApp, acceptFlag))
    {
        std::fprintf(stderr, "Eula declined.\n\n");
        return 1;
    }

    Options o;
    const rews::WipeOnExit<std::string> wipePassword{o.password};
    if (!Parse(argc, argv, o))
    {
        PrintUsage();
        return -1;
    }

    // A remote target that is really the local machine runs the local path, the
    // same test sub_140005B30 makes before choosing the service worker.
    const std::string local = pstools::LocalComputerName();
    const bool isRemote = o.haveComputer && ::_stricmp(o.computer.c_str(), local.c_str()) != 0;

    // -u without -p prompts for a hidden password, as the original does.
    if (o.haveUser && !o.havePassword)
    {
        o.password = pstools::PromptHiddenPassword();
        o.havePassword = true;
    }

    if (isRemote)
    {
        int count = 0;
        if (!RemoteAct(o, count))
        {
            return -1;
        }
        ReportRemoteSuccess(o, count);
        return 0;
    }

    int count = 0;
    const DWORD err = LocalAct(o, count);
    if (err == 0)
    {
        ReportLocalSuccess(o, count);
        return 0;
    }
    return ReportLocalFailure(o, err);
}

int wmain(int argc, wchar_t** argv)
{
    return rews::RunAnsiMain(argc, argv, AnsiMain);
}
