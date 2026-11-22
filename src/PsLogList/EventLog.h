// PsLogList event-log reading engine: the source and record-selection filters, the
// log clear, and the per-computer read loop (mirrors sub_140004D30). See
// analysis/PsLogList.md for the sub_ map.
//
// Trust contract (D-M14). Every batch ReadEventLog returns may come from a remote
// server, so the byte count, the size it asks for, and every record length are
// untrusted. The walk reads a record only after ParseRecord (EventMessage.h) has
// checked it against the batch.
#pragma once

#include "EventMessage.h"

namespace psloglist
{
    // Decide whether a record passes the source filter, mirroring sub_1400063A0.
    // -o keeps a record whose source matches one of the listed sources, -q drops it.
    // A token ending in '*' matches as a substring of the source name.
    [[nodiscard]] inline bool SourceMatches(const char* source, const Options& o)
    {
        const std::string* list = nullptr;
        bool negate = false;
        if (o.haveSourceInclude)
        {
            list = &o.sourceInclude;
            negate = false;
        }
        else if (o.haveSourceExclude)
        {
            list = &o.sourceExclude;
            negate = true;
        }
        else
        {
            return true;
        }

        bool matched = false;
        size_t start = 0;
        while (start <= list->size() && !matched)
        {
            const size_t comma = list->find(',', start);
            const std::string token =
                list->substr(start, comma == std::string::npos ? std::string::npos : comma - start);
            start = comma == std::string::npos ? list->size() + 1 : comma + 1;
            if (token.empty())
            {
                continue;
            }
            const size_t star = token.find('*');
            if (star == std::string::npos)
            {
                if (::_stricmp(source, token.c_str()) == 0)
                {
                    matched = true;
                }
            }
            else if (ContainsNoCase(source, token.substr(0, star)))
            {
                matched = true;
            }
        }
        return negate ? !matched : matched;
    }

    [[nodiscard]] inline bool PassesFilters(const RecordView& rec, const Options& o)
    {
        if (o.afterSet || o.beforeSet || o.cutoffSet)
        {
            const FILETIME recordTime = RecordLocalFileTime(rec.header.TimeGenerated);
            if (o.afterSet && ::CompareFileTime(&recordTime, &o.after) < 0)
            {
                return false;
            }
            if (o.beforeSet && ::CompareFileTime(&recordTime, &o.before) > 0)
            {
                return false;
            }
            if (o.cutoffSet && ::CompareFileTime(&recordTime, &o.cutoff) < 0)
            {
                return false;
            }
        }

        if (!o.typeFilter.empty())
        {
            const char first = TypeString(rec.header.EventType)[0];
            if (o.typeFilter.find(first) == std::string::npos)
            {
                return false;
            }
        }

        const int id = static_cast<int>(rec.header.EventID & 0xFFFF);
        if (!o.includeIds.empty())
        {
            if (std::find(o.includeIds.begin(), o.includeIds.end(), id) == o.includeIds.end())
            {
                return false;
            }
        }
        else if (!o.excludeIds.empty())
        {
            if (std::find(o.excludeIds.begin(), o.excludeIds.end(), id) != o.excludeIds.end())
            {
                return false;
            }
        }

        return SourceMatches(rec.source, o);
    }

    // Mirrors sub_140006300. The project never clears a log during validation.
    inline void ClearLog(HANDLE hEventLog, const char* machine, const std::string& logName)
    {
        if (::ClearEventLogA(hEventLog, nullptr))
        {
            std::printf("%s event log on %s cleared.\n", logName.c_str(), machine);
        }
        else
        {
            std::fprintf(stderr, "Error clearing %s event log on %s.\n", logName.c_str(), machine);
        }
    }

    inline void PrintReadError(const Options& o, const char* machine, DWORD error)
    {
        std::fflush(stdout);
        std::fprintf(stderr, "Error reading %s event log on %s:\n", o.logName.c_str(), machine);
        pstools::PrintSystemError(error);
    }

    [[nodiscard]] inline bool DumpEventLog(const char* machine, const Options& o)
    {
        const std::string local = pstools::LocalComputerName();
        const bool remote = machine[0] != '\0' && ::_stricmp(machine, local.c_str()) != 0;

        if (!o.oneLine)
        {
            std::printf("%s log on \\\\%s:\n", o.logName.c_str(), machine);
        }
        std::fflush(stdout);

        bool connected = false;
        if (remote && o.haveUser)
        {
            connected = pstools::RemoteConnect(machine, o.user.c_str(), o.password.c_str());
        }

        const std::wstring wideMachine = Widen(machine);
        std::string leafLog = o.logName;
        const size_t slash = leafLog.find_last_of('\\');
        if (slash != std::string::npos)
        {
            leafLog = leafLog.substr(slash + 1);
        }
        const EventLogGuard eventLog(::OpenEventLogW(wideMachine.c_str(), Widen(leafLog).c_str()));
        if (!eventLog)
        {
            std::fprintf(stderr, "Could not open %s event log on %s:\n", o.logName.c_str(), machine);
            pstools::PrintSystemError(::GetLastError());
            if (connected)
            {
                pstools::RemoteDisconnect(machine);
            }
            return false;
        }

        RegKeyGuard connectedRoot;
        HKEY root = HKEY_LOCAL_MACHINE;
        if (remote && ::RegConnectRegistryA(machine, HKEY_LOCAL_MACHINE, connectedRoot.put()) == ERROR_SUCCESS)
        {
            root = connectedRoot.get();
        }

        const std::string subKey = "System\\CurrentControlSet\\Services\\EventLog\\" + o.logName;
        RegKeyGuard logKey;
        const LSTATUS openStatus = ::RegOpenKeyExA(root, subKey.c_str(), 0, KEY_READ, logKey.put());
        if (openStatus != ERROR_SUCCESS)
        {
            std::fprintf(stderr, "Could not open the specified event log Registry key on %s:\n", machine);
            pstools::PrintSystemError(static_cast<DWORD>(openStatus));
            if (connected)
            {
                pstools::RemoteDisconnect(machine);
            }
            return false;
        }

        // The fallback key is the PrimaryModule subkey when the log declares one,
        // otherwise the log key itself, matching sub_140004D30.
        RegKeyGuard primaryKey;
        HKEY fallbackKey = logKey.get();
        const std::string primary = ReadRegString(logKey.get(), "PrimaryModule");
        if (!primary.empty() &&
            ::RegOpenKeyExA(logKey.get(), primary.c_str(), 0, KEY_READ, primaryKey.put()) == ERROR_SUCCESS)
        {
            fallbackKey = primaryKey.get();
        }

        std::vector<BYTE> buffer(kReadBuffer);
        const DWORD readFlags =
            EVENTLOG_SEQUENTIAL_READ | (o.oldestFirst ? EVENTLOG_FORWARDS_READ : EVENTLOG_BACKWARDS_READ);
        DWORD lastRecord = o.oldestFirst ? 0u : 0xFFFFFFFFu;
        int printed = 0;
        bool stop = false;
        bool readFailed = false;
        DumpCache cache;

        while (!stop)
        {
            DWORD read = 0;
            DWORD needed = 0;
            if (!::ReadEventLogA(eventLog.get(), readFlags, 0, buffer.data(), kReadBuffer, &read, &needed))
            {
                // The buffer is already the largest ReadEventLog takes, so a request
                // for more is an error, not a reason to allocate what the server asks.
                const DWORD error = ::GetLastError();
                if (error == ERROR_HANDLE_EOF)
                {
                    if (printed == 0)
                    {
                        std::fprintf(stderr, "No records in %s event log on %s.\n", o.logName.c_str(), machine);
                    }
                    break;
                }
                PrintReadError(o, machine, error);
                readFailed = true;
                break;
            }
            if (read == 0)
            {
                break;
            }

            const rews::ByteReader batch(buffer.data(), std::min<size_t>(read, buffer.size()));
            size_t offset = 0;
            while (offset < batch.Size())
            {
                RecordView rec;
                const RecordStatus status = ParseRecord(batch, offset, rec);
                if (status == RecordStatus::BadLength)
                {
                    // Without a sound length the next record cannot be found.
                    PrintReadError(o, machine, ERROR_INVALID_DATA);
                    readFailed = true;
                    stop = true;
                    break;
                }
                const DWORD recordNumber = rec.header.RecordNumber;
                if (o.oldestFirst)
                {
                    if (recordNumber < lastRecord)
                    {
                        stop = true;
                        break;
                    }
                }
                else if (recordNumber > lastRecord)
                {
                    stop = true;
                    break;
                }
                lastRecord = recordNumber;

                if (status == RecordStatus::Malformed)
                {
                    PrintReadError(o, machine, ERROR_INVALID_DATA);
                    readFailed = true;
                }
                else if (PassesFilters(rec, o))
                {
                    PrintRecord(cache, rec, o, machine, logKey.get(), fallbackKey);
                    ++printed;
                    if (o.maxRecords == printed)
                    {
                        stop = true;
                        break;
                    }
                }
                offset += rec.header.Length;
            }
        }

        // Clear only a log whose every record was read and shown. A read that failed
        // part way left records unseen, and clearing them would lose them (S-L12).
        if (o.clear && !readFailed)
        {
            ClearLog(eventLog.get(), machine, o.logName);
        }
        if (connected)
        {
            pstools::RemoteDisconnect(machine);
        }
        return !readFailed;
    }
} // namespace psloglist
