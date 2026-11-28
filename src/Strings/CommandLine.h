// Strings argument parse: the switch matcher, the argv strip for -nobanner and
// -accepteula, and the EULA registry gate (mirrors sub_140002160, sub_140002400).
#pragma once

#include "StringsUtil.h"

#include "../common/Eula.h"

#include <cstdio>
#include <cstring>

namespace strings
{
    [[nodiscard]] inline bool ArgEquals(const char* arg, const char* dash, const char* slash) noexcept
    {
        return _stricmp(arg, dash) == 0 || _stricmp(arg, slash) == 0;
    }

    // Remove the first argument that matches either spelling of a switch, closing
    // the gap in argv and shrinking argc, the way the original strips -nobanner
    // and -accepteula before the main parse.
    [[nodiscard]] inline bool StripSwitch(int& argc, char** argv, const char* dash, const char* slash)
    {
        for (int i = 1; i < argc; ++i)
        {
            if (ArgEquals(argv[i], dash, slash))
            {
                for (int j = i; j < argc - 1; ++j)
                {
                    argv[j] = argv[j + 1];
                }
                --argc;
                return true;
            }
        }
        return false;
    }

    // Confirm EULA acceptance through the shared gate (A-M3). -accepteula or a prior
    // run both let the tool run unattended and write
    // HKCU\Software\Sysinternals\Strings\EulaAccepted. Only that key is read and only
    // a nonzero REG_DWORD counts. A first run with neither prints the accept notice
    // on stderr and stops.
    [[nodiscard]] inline bool EnsureEula(bool acceptedOnCommandLine)
    {
        rews::eula::Descriptor d;
        d.appKey = L"Software\\Sysinternals\\Strings";
        d.title = L"Strings";
        d.checks = rews::eula::Checks::AppOnly;
        d.view = 0;
        d.requireDword = true;
        d.record = rews::eula::Record::Always;
        d.prompt = rews::eula::Prompt::ConsoleNotice;
        return rews::eula::EnsureAccepted(d, nullptr, acceptedOnCommandLine);
    }
} // namespace strings
