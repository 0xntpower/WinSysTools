// PsLogList: dumps the records of an event log on a local or remote NT system
// through the classic ReadEventLog API, resolving each record's message from the
// source's registered message DLLs. Source-accurate C++20 console reconstruction of
// Sysinternals psloglist64.exe v2.82. The RE map (sub_ addresses per routine) and
// validation evidence are in analysis/PsLogList.md. The shared PsTools front end
// (banner, EULA gate, alternate credentials, system-error printer, local identity,
// hidden password prompt, target iteration) comes from ../common/PsTools.h, reused
// read-only.

#include "CommandLine.h"
#include "EventLog.h"
#include "Usage.h"

#include "../common/AnsiArgs.h"
#include "../common/Wipe.h"

namespace
{
    // Banner fields. Name, version and description are the original's version-resource
    // values, so banner line one matches it. The last two slots carry the recreation
    // credit in place of the copyright and company lines.
    constexpr pstools::Banner kBanner{
        "PsLoglist",
        "2.82",
        "local and remote event log viewer",
        "Independent source-accurate recreation of PsLoglist by Sysinternals, through reverse engineering and "
        "rewritten in modern C++20.",
        "Author: 0xntpower",
    };

    // The EULA app name is the version-resource InternalName, matching
    // HKCU\Software\Sysinternals\PsLoglist.
    constexpr char kApp[] = "PsLoglist";
} // namespace

static int AnsiMain(int argc, char** argv)
{
    using namespace psloglist;

    const bool noBanner = pstools::StripFlag(argc, argv, "-nobanner", "/nobanner");
    pstools::PrintBanner(kBanner, noBanner);

    const bool acceptFlag = pstools::StripFlag(argc, argv, "-accepteula", "/accepteula");
    if (!pstools::AcceptEula(kApp, acceptFlag))
    {
        std::fprintf(stderr, "Eula declined.\n\n");
        return 1;
    }

    Options options;
    const rews::WipeOnExit<std::string> wipePassword(options.password);
    if (!ParseCommandLine(argc, argv, options))
    {
        PrintUsage();
        return -1;
    }

    if (options.haveUser && !options.havePassword)
    {
        options.password = pstools::PromptHiddenPassword();
        options.havePassword = true;
    }

    if (options.computerList.empty())
    {
        options.computerList = pstools::LocalComputerName();
    }

    const bool ok = pstools::ForEachComputer(options.computerList, true,
                                             [&options](const char* computer)
                                             {
                                                 return DumpEventLog(computer, options);
                                             });
    return ok ? 0 : 1;
}

// The ANSI body is entered through wmain, so an argument the code page cannot hold
// is refused instead of being best-fit mapped into another one (B-M5).
int wmain(int argc, wchar_t** argv)
{
    return rews::RunAnsiMain(argc, argv, AnsiMain);
}
