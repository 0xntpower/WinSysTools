// PsLogList shared base: the Win32 and CRT includes, the tool constants, the RAII
// guards for the event-log and registry handles, the parsed Options struct, and the
// generic string helpers. See analysis/PsLogList.md for the sub_ map.
#pragma once

#include "../common/ByteReader.h"
#include "../common/PsTools.h"
#include "../common/UniqueHandle.h"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace psloglist
{
    // ReadEventLog takes at most 0x7FFFF bytes per call. Reading that much at once
    // costs about 40 reads (RPCs when remote) for a 41k-record log where the
    // original's 0x4000 took about 1,300 (C-L1). A server that claims a record
    // needs more is not believed (S-M8).
    constexpr DWORD kReadBuffer = 0x7FFFF;
    constexpr int kMaxIdList = 10;       // -i / -e accept up to ten ids
    constexpr DWORD kFormatBuffer = 260; // GetDateFormat / GetTimeFormat buffer
    constexpr int kHexBytesPerLine = 16; // -x data dump width
    constexpr size_t kMaxInserts = 99;   // FormatMessage inserts run from %1 to %99
    constexpr DWORD kAccountBuffer = 257; // UNLEN + 1, one LookupAccountSid call fits a normal name

    // Seconds between the 1601 FILETIME epoch and the 1970 Unix epoch, and the
    // 100ns ticks per second, used to turn an event record's time_t into a FILETIME.
    constexpr unsigned long long kUnixEpochInFiletimeSeconds = 11644473600ULL;
    constexpr unsigned long long kTicksPerSecond = 10000000ULL;
    constexpr unsigned long long kTicksPerDay = 864000000000ULL;
    constexpr unsigned long long kTicksPerHour = 36000000000ULL;
    constexpr unsigned long long kTicksPerMinute = 600000000ULL;

    struct EventLogTraits
    {
        using Handle = HANDLE;
        [[nodiscard]] static Handle Empty() noexcept
        {
            return nullptr;
        }
        static void Close(Handle h) noexcept
        {
            ::CloseEventLog(h);
        }
    };

    using EventLogGuard = rews::UniqueResource<EventLogTraits>;
    using RegKeyGuard = rews::UniqueHKey;

    struct Options
    {
        std::string logName = "System"; // the account argument, default System
        std::string computerList;       // \\computer, comma list, or @file
        std::string user;               // -u value
        std::string password;           // -p value, entered at the prompt when omitted
        bool haveUser = false;
        bool havePassword = false;
        bool computerSpecified = false;

        bool oneLine = false; // -s
        char delimiter = ','; // -t
        bool haveDelim = false;

        int maxRecords = -1;      // -n
        bool oldestFirst = false; // -r

        bool extended = false; // -x
        bool clear = false;    // -c

        std::vector<int> includeIds; // -i
        std::vector<int> excludeIds; // -e

        std::string sourceInclude; // -o
        bool haveSourceInclude = false;
        std::string sourceExclude; // -q
        bool haveSourceExclude = false;

        std::string typeFilter; // -f, uppercased

        bool cutoffSet = false; // -d / -h / -m produce a single cutoff
        FILETIME cutoff = {};
        bool afterSet = false; // -a
        FILETIME after = {};
        bool beforeSet = false; // -b
        FILETIME before = {};
    };

    [[nodiscard]] inline std::wstring Widen(const std::string& s)
    {
        if (s.empty())
        {
            return std::wstring();
        }
        const int needed = ::MultiByteToWideChar(CP_ACP, 0, s.c_str(), -1, nullptr, 0);
        if (needed <= 0)
        {
            return std::wstring();
        }
        std::wstring result(static_cast<size_t>(needed), L'\0');
        ::MultiByteToWideChar(CP_ACP, 0, s.c_str(), -1, result.data(), needed);
        if (!result.empty() && result.back() == L'\0')
        {
            result.pop_back();
        }
        return result;
    }

    // Case-insensitive substring test, standing in for the original's sub_1400017C0.
    [[nodiscard]] inline bool ContainsNoCase(const char* haystack, const std::string& needle)
    {
        if (needle.empty())
        {
            return true;
        }
        const size_t nlen = needle.size();
        for (const char* p = haystack; *p != '\0'; ++p)
        {
            if (::_strnicmp(p, needle.c_str(), nlen) == 0)
            {
                return true;
            }
        }
        return false;
    }
} // namespace psloglist
