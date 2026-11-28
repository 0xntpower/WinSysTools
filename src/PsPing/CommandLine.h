// PsPing argument parser and mode resolution (sub_140009B60): the switch grammar,
// the histogram spec, and the destination/request-size rules that pick the mode.
#pragma once

#include "Usage.h"

#include <algorithm>
#include <cctype>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace psping
{
    // Parse an unsigned decimal with an optional trailing unit letter already
    // uppercased by the caller. Returns false on a non-numeric token.
    [[nodiscard]] inline bool ParseUnsigned(const char* s, unsigned& value, char& unit)
    {
        char* end = nullptr;
        const unsigned long v = std::strtoul(s, &end, 10);
        if (end == s)
        {
            return false;
        }
        value = static_cast<unsigned>(v);
        unit = (*end != '\0') ? *end : '\0';
        return true;
    }

    [[nodiscard]] inline bool WantsArg(int argc, int i)
    {
        return i + 1 < argc;
    }

    // The argument after -h is a histogram spec only when it is not empty and
    // holds nothing but digits, dots and commas (sub_140009630). Anything else,
    // a destination such as 127.0.0.1:80 included, is left for the next round.
    [[nodiscard]] inline bool IsHistogramSpec(const char* arg)
    {
        if (arg == nullptr || arg[0] == '\0')
        {
            return false;
        }
        for (const char* p = arg; *p != '\0'; ++p)
        {
            if (*p != ',' && *p != '.' && (*p < '0' || *p > '9'))
            {
                return false;
            }
        }
        return true;
    }

    // Append the values of a histogram spec: one number read at the start, then
    // one after each comma, stopping at the first place no number starts
    // (the swscanf "%f" and wcschr loop of sub_140009B60).
    inline void AppendHistogramValues(const char* arg, std::vector<float>& values)
    {
        const char* p = arg;
        while (p != nullptr && *p != '\0')
        {
            char* end = nullptr;
            const float f = std::strtof(p, &end);
            if (end == p)
            {
                break;
            }
            values.push_back(f);
            p = std::strchr(p, ',');
            if (p != nullptr)
            {
                ++p;
            }
        }
    }

    // The (int) cast the original applies to a bucket count. cvttss2si gives
    // INT_MIN for a value out of range, so this does too instead of leaving it
    // undefined.
    [[nodiscard]] inline int TruncateToInt(float f)
    {
        constexpr float kIntLimit = 2147483648.0f;
        if (!(f >= -kIntLimit && f < kIntLimit))
        {
            return INT_MIN;
        }
        return static_cast<int>(f);
    }

    // Returns true when the command line is well formed and the caller should run.
    // On a usage error it prints the matching usage and returns false. Mirrors the
    // switch grammar and the mode resolution of sub_140009B60.
    [[nodiscard]] inline bool ParseArguments(int argc, char** argv, Options& options, int& exitCode)
    {
        exitCode = -1;
        bool bandwidth = false;
        bool receive = false;
        int family94 = 0;
        std::vector<float> histogramSpec;

        for (int i = 1; i < argc; ++i)
        {
            const char* a = argv[i];
            if (a[0] != '-' && a[0] != '/')
            {
                // A second destination is a usage error, and the argument right
                // after a destination is skipped unread: sub_140009B60 steps its
                // index once in this branch and once more in the loop.
                if (options.haveDest)
                {
                    PrintUsage(-1);
                    return false;
                }
                std::string host;
                std::string port;
                SplitHostPort(a, host, port);
                options.destHost = host;
                options.destPort = port;
                options.haveDest = true;
                ++i;
                continue;
            }

            for (int c = 1; a[c] != '\0'; ++c)
            {
                const char sw = static_cast<char>(std::toupper(static_cast<unsigned char>(a[c])));
                bool consumedNext = false;
                switch (sw)
                {
                case '4':
                    if (family94 != 0)
                    {
                        PrintUsage(-1);
                        return false;
                    }
                    family94 = 2;
                    options.family = AF_INET;
                    break;
                case '6':
                    if (family94 != 0)
                    {
                        PrintUsage(-1);
                        return false;
                    }
                    family94 = 3;
                    options.family = AF_INET6;
                    break;
                case '?':
                {
                    int mode = -1;
                    if (WantsArg(argc, i))
                    {
                        const char n = static_cast<char>(std::toupper(static_cast<unsigned char>(argv[i + 1][0])));
                        if (n == 'B')
                        {
                            mode = static_cast<int>(Mode::BandwidthSend);
                        }
                        else if (n == 'I')
                        {
                            mode = static_cast<int>(Mode::Icmp);
                        }
                        else if (n == 'L')
                        {
                            mode = static_cast<int>(Mode::LatencySend);
                        }
                        else if (n == 'T')
                        {
                            mode = static_cast<int>(Mode::TcpPing);
                        }
                    }
                    PrintUsage(mode);
                    return false;
                }
                case 'B':
                    bandwidth = true;
                    break;
                case 'F':
                    options.firewall = true;
                    break;
                case 'H':
                    // Every -h adds to one sorted list: the spec's values, or the
                    // default count of 20 when no spec follows. A list that is one
                    // value below 1 is a usage error.
                    if (WantsArg(argc, i) && IsHistogramSpec(argv[i + 1]))
                    {
                        AppendHistogramValues(argv[i + 1], histogramSpec);
                        std::stable_sort(histogramSpec.begin(), histogramSpec.end());
                        consumedNext = true;
                        if (histogramSpec.size() == 1 && TruncateToInt(histogramSpec.front()) == 0)
                        {
                            PrintUsage(-1);
                            return false;
                        }
                    }
                    else
                    {
                        histogramSpec.push_back(static_cast<float>(kDefaultBuckets));
                    }
                    break;
                case 'I':
                    if (!WantsArg(argc, i) || options.intervalMs != -1)
                    {
                        PrintUsage(-1);
                        return false;
                    }
                    options.intervalMs = std::atoi(argv[i + 1]);
                    consumedNext = true;
                    break;
                case 'L':
                {
                    if (!WantsArg(argc, i) || options.reqSize != 0)
                    {
                        PrintUsage(-1);
                        return false;
                    }
                    unsigned v = 0;
                    char unit = '\0';
                    if (!ParseUnsigned(argv[i + 1], v, unit))
                    {
                        PrintUsage(-1);
                        return false;
                    }
                    const char u = static_cast<char>(std::toupper(static_cast<unsigned char>(unit)));
                    if (u == 'K')
                    {
                        v *= 1024;
                    }
                    else if (u == 'M')
                    {
                        v *= 1024 * 1024;
                    }
                    options.reqSize = v;
                    consumedNext = true;
                    break;
                }
                case 'N':
                {
                    if (!WantsArg(argc, i) || options.count != kDefaultCount)
                    {
                        PrintUsage(-1);
                        return false;
                    }
                    unsigned v = 0;
                    char unit = '\0';
                    if (!ParseUnsigned(argv[i + 1], v, unit))
                    {
                        PrintUsage(-1);
                        return false;
                    }
                    const char u = static_cast<char>(std::toupper(static_cast<unsigned char>(unit)));
                    options.count = static_cast<int>(v);
                    if (u == 'S' || u == 'M' || u == 'H')
                    {
                        options.seconds = true;
                        if (u == 'M')
                        {
                            options.count *= 60;
                        }
                        else if (u == 'H')
                        {
                            options.count *= 3600;
                        }
                    }
                    consumedNext = true;
                    break;
                }
                case 'Q':
                    options.quiet = true;
                    break;
                case 'R':
                    receive = true;
                    break;
                case 'S':
                {
                    if (!WantsArg(argc, i))
                    {
                        PrintUsage(-1);
                        return false;
                    }
                    options.serverSpec = argv[i + 1];
                    consumedNext = true;
                    break;
                }
                case 'T':
                    options.count = -1;
                    break;
                case 'U':
                    options.udp = true;
                    break;
                case 'W':
                    if (!WantsArg(argc, i) || options.warmup != -1)
                    {
                        PrintUsage(-1);
                        return false;
                    }
                    options.warmup = std::atoi(argv[i + 1]);
                    consumedNext = true;
                    break;
                default:
                    PrintUsage(-1);
                    return false;
                }
                if (consumedNext)
                {
                    ++i;
                    break;
                }
            }
        }

        options.bandwidth = bandwidth;
        options.receive = receive;

        // One value is a bucket count, more are bucket bounds (sub_140008390).
        // An empty list, from a spec with no number in it, draws no histogram.
        if (!histogramSpec.empty())
        {
            options.histogram = true;
            if (histogramSpec.size() == 1)
            {
                options.buckets = TruncateToInt(histogramSpec.front());
            }
            else
            {
                options.customBounds = histogramSpec;
            }
        }

        // Mode resolution (sub_140009B60 tail).
        const bool haveServer = !options.serverSpec.empty();
        const bool havePort = options.haveDest && !options.destPort.empty();

        if (!havePort && !haveServer)
        {
            if (!options.haveDest)
            {
                PrintUsage(-1);
                return false;
            }
            options.mode = Mode::Icmp;
            if (options.reqSize == 0)
            {
                options.reqSize = kDefaultIcmpSize;
            }
            else if (options.reqSize > kMaxIcmpSize)
            {
                std::printf("\n\nRequest size must be < 64000\n\n");
                return false;
            }
            if (options.warmup == -1)
            {
                options.warmup = 1;
            }
        }
        else if (haveServer && !options.haveDest)
        {
            options.mode = Mode::Server;
        }
        else if (options.reqSize == 0)
        {
            if (bandwidth)
            {
                std::printf("Bandwidth test requires a request size.\n\n");
                return false;
            }
            options.mode = Mode::TcpPing;
            if (options.warmup == -1)
            {
                options.warmup = 1;
            }
        }
        else
        {
            if (bandwidth)
            {
                options.mode = receive ? Mode::BandwidthRecv : Mode::BandwidthSend;
            }
            else
            {
                options.mode = receive ? Mode::LatencyRecv : Mode::LatencySend;
            }
            if (options.warmup == -1)
            {
                options.warmup = 5;
            }
        }

        // Interval resolution for the ping modes (sub_140009B60 tail): an unset
        // interval becomes one second, -i 0 becomes the fast one-millisecond
        // path, otherwise the value is seconds converted to milliseconds.
        if (options.intervalMs == -1)
        {
            options.intervalMs = kDefaultIntervalMs;
        }
        else if (options.intervalMs == 0)
        {
            options.intervalMs = kFastIntervalMs;
        }
        else
        {
            options.intervalMs *= 1000;
        }
        return true;
    }
} // namespace psping
