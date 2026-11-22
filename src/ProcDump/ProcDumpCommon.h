// ProcDump shared primitives: the Config and Target records, the dump-type enum,
// the exit codes, and the narrow, switch and timestamp helpers. Handles are the
// common UniqueHandle types. See analysis/ProcDump.md for the sub_ map.
#pragma once

#include "../common/UniqueHandle.h"

#include <windows.h>
#include <aclapi.h>
#include <dbghelp.h>
#include <sddl.h>
#include <tlhelp32.h>
#include <psapi.h>

#include <algorithm>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <string>
#include <vector>

namespace procdump
{
    constexpr int kDefaultSeconds = 10;

    // Exit codes as the original's main returns them: 1 when the EULA is
    // declined, -1 for a usage or parse error, -2 when the target cannot be
    // found or opened (sub_14000BB00). A completed run returns the dump count.
    constexpr int kExitEulaDeclined = 1;
    constexpr int kExitUsage = -1;
    constexpr int kExitTarget = -2;

    // -md (Callback) is not reproduced: the original loads the named DLL into
    // itself and lets it pick the memory. The recreation rejects the switch with
    // usage rather than writing a different dump than the one asked for.
    enum class DumpType
    {
        Mini = 0,
        Full = 1,
        Triage = 2,
        MiniPlus = 3,
        Custom = 4
    };

    struct Config
    {
        DumpType type = DumpType::Mini;
        bool typeChosen = false;
        DWORD customMask = 0;

        int count = 1;                 // -n
        int seconds = kDefaultSeconds; // -s

        bool cpuAbove = false; // -c
        bool cpuBelow = false; // -cl
        int cpuThreshold = 0;
        bool singleCore = false; // -u

        bool memAbove = false; // -m
        bool memBelow = false; // -ml
        int commitThresholdMb = 0;

        bool onException = false; // -e
        bool firstChance = false; // -e 1
        bool breakpoints = false; // -b

        bool hung = false;      // -h
        bool terminate = false; // -t

        bool overwrite = false; // -o
        bool wait = false;      // -w

        std::wstring target;
        std::wstring dumpArg;
        bool hasDumpArg = false;
    };

    struct Target
    {
        DWORD pid = 0;
        std::wstring name;      // base name, on-disk case preserved
        std::wstring imagePath; // full image path
    };

    // Narrow conversion for byte-faithful console output. The original is a
    // Unicode app writing narrow bytes to a redirected stdout, which for the
    // ASCII names and paths here is identical.
    [[nodiscard]] inline std::string Narrow(const std::wstring& wide)
    {
        if (wide.empty())
        {
            return {};
        }
        const int needed =
            WideCharToMultiByte(CP_ACP, 0, wide.c_str(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
        std::string out(static_cast<size_t>(needed), '\0');
        WideCharToMultiByte(CP_ACP, 0, wide.c_str(), static_cast<int>(wide.size()), out.data(), needed, nullptr,
                            nullptr);
        return out;
    }

    [[nodiscard]] inline bool ArgEquals(const wchar_t* arg, const wchar_t* dash) noexcept
    {
        if (_wcsicmp(arg, dash) == 0)
        {
            return true;
        }
        // The original accepts both the '-' and '/' spellings of every switch.
        if (arg[0] == L'/' && dash[0] == L'-')
        {
            return _wcsicmp(arg + 1, dash + 1) == 0;
        }
        return false;
    }

    // Remove the first argv entry matching the switch, shifting the rest down.
    [[nodiscard]] inline bool StripSwitch(int& argc, wchar_t** argv, const wchar_t* dash)
    {
        for (int i = 1; i < argc; ++i)
        {
            if (ArgEquals(argv[i], dash))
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

    [[nodiscard]] inline std::string TimeStamp()
    {
        SYSTEMTIME st{};
        GetLocalTime(&st);
        char buf[16] = {};
        std::snprintf(buf, sizeof(buf), "[%02d:%02d:%02d]", st.wHour, st.wMinute, st.wSecond);
        return buf;
    }
} // namespace procdump
