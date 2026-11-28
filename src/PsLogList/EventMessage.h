// PsLogList message formatting and record output: the record parser, the
// message-DLL resolution, the SID lookup, and the one-record formatter. See
// analysis/PsLogList.md for the sub_ map.
//
// Trust contract (D-M14). A record may come from a remote log whose server the
// user does not control, so every length, offset and count in it is untrusted.
// ParseRecord checks each one against the record before anything reads through
// it, and the rest of the tool reads a record only through the RecordView it
// returns. Text from a record is printed with C0 controls masked (S-L8).
#pragma once

#include "LogListUtil.h"

#include "../common/Format.h"

namespace psloglist
{
    [[nodiscard]] inline const char* TypeString(WORD eventType)
    {
        if ((eventType & EVENTLOG_ERROR_TYPE) != 0)
        {
            return "ERROR";
        }
        if ((eventType & EVENTLOG_WARNING_TYPE) != 0)
        {
            return "WARNING";
        }
        if ((eventType & EVENTLOG_INFORMATION_TYPE) != 0)
        {
            return "INFORMATION";
        }
        if ((eventType & EVENTLOG_AUDIT_SUCCESS) != 0)
        {
            return "SUCCESS AUDIT";
        }
        if ((eventType & EVENTLOG_AUDIT_FAILURE) != 0)
        {
            return "FAILURE AUDIT";
        }
        return "UNKNOWN TYPE";
    }

    [[nodiscard]] inline FILETIME RecordLocalFileTime(DWORD timeGenerated)
    {
        const unsigned long long ticks =
            (static_cast<unsigned long long>(timeGenerated) + kUnixEpochInFiletimeSeconds) * kTicksPerSecond;
        FILETIME utc = {};
        utc.dwLowDateTime = static_cast<DWORD>(ticks);
        utc.dwHighDateTime = static_cast<DWORD>(ticks >> 32);
        FILETIME local = {};
        ::FileTimeToLocalFileTime(&utc, &local);
        return local;
    }

    inline void FormatRecordDateTime(DWORD timeGenerated, char* dateStr, char* timeStr)
    {
        const FILETIME local = RecordLocalFileTime(timeGenerated);
        SYSTEMTIME systemTime = {};
        ::FileTimeToSystemTime(&local, &systemTime);
        ::GetTimeFormatA(LOCALE_USER_DEFAULT, 0, &systemTime, nullptr, timeStr, kFormatBuffer);
        ::GetDateFormatA(LOCALE_USER_DEFAULT, 0, &systemTime, nullptr, dateStr, kFormatBuffer);
    }

    // One record whose every field was checked to lie inside it.
    struct RecordView
    {
        EVENTLOGRECORD header = {};       // a copy, so a misaligned record reads fine
        const char* source = "";          // terminated inside the record
        const char* computer = "";        // terminated inside the record
        std::vector<const char*> strings; // NumStrings entries, each terminated inside the record
        PSID sid = nullptr;               // a valid SID inside the record, or nullptr when there is none
        std::span<const std::byte> data;  // the DataLength bytes, inside the record
    };

    enum class RecordStatus
    {
        Ok,
        Malformed, // the record's length is sound but a field in it is not, so it can be skipped
        BadLength  // the record does not fit the batch, so the next one cannot be found
    };

    // The NUL-terminated string at off inside rec, or nullptr when it is not
    // terminated before the record ends.
    [[nodiscard]] inline const char* StringAt(const rews::ByteReader& rec, size_t off)
    {
        const auto tail = rec.From(off);
        if (!tail || tail->empty())
        {
            return nullptr;
        }
        const char* s = reinterpret_cast<const char*>(tail->data());
        return ::strnlen(s, tail->size()) < tail->size() ? s : nullptr;
    }

    // Parse the record at offset inside one ReadEventLog batch (S-M8).
    [[nodiscard]] inline RecordStatus ParseRecord(const rews::ByteReader& batch, size_t offset, RecordView& out)
    {
        out = RecordView{};
        const auto header = batch.At<EVENTLOGRECORD>(offset);
        if (!header || header->Length < sizeof(EVENTLOGRECORD))
        {
            return RecordStatus::BadLength;
        }
        const auto bytes = batch.Slice(offset, header->Length);
        if (!bytes)
        {
            return RecordStatus::BadLength;
        }
        out.header = *header;
        const rews::ByteReader rec(*bytes);

        const char* source = StringAt(rec, sizeof(EVENTLOGRECORD));
        if (source == nullptr)
        {
            return RecordStatus::Malformed;
        }
        const char* computer = StringAt(rec, sizeof(EVENTLOGRECORD) + std::strlen(source) + 1);
        if (computer == nullptr)
        {
            return RecordStatus::Malformed;
        }

        std::vector<const char*> strings;
        strings.reserve(header->NumStrings);
        size_t next = header->StringOffset;
        for (WORD i = 0; i < header->NumStrings; ++i)
        {
            const char* s = StringAt(rec, next);
            if (s == nullptr)
            {
                return RecordStatus::Malformed;
            }
            strings.push_back(s);
            next += std::strlen(s) + 1;
        }

        PSID sid = nullptr;
        if (header->UserSidLength != 0)
        {
            const auto sidBytes = rec.Slice(header->UserSidOffset, header->UserSidLength);
            if (!sidBytes || sidBytes->size() < ::GetSidLengthRequired(0))
            {
                return RecordStatus::Malformed;
            }
            sid = const_cast<std::byte*>(sidBytes->data());
            if (!::IsValidSid(sid) || ::GetLengthSid(sid) > sidBytes->size())
            {
                return RecordStatus::Malformed;
            }
        }

        std::span<const std::byte> data;
        if (header->DataLength != 0)
        {
            const auto dataBytes = rec.Slice(header->DataOffset, header->DataLength);
            if (!dataBytes)
            {
                return RecordStatus::Malformed;
            }
            data = *dataBytes;
        }

        out.source = source;
        out.computer = computer;
        out.strings = std::move(strings);
        out.sid = sid;
        out.data = data;
        return RecordStatus::Ok;
    }

    // Append record text with C0 controls other than tab, CR and LF shown as '.'.
    // The text came from the log, so an escape sequence in it must not reach the
    // console as one (S-L8).
    inline void AppendText(std::string& out, std::string_view text)
    {
        for (const char c : text)
        {
            const bool control = static_cast<unsigned char>(c) < 0x20 && c != '\t' && c != '\r' && c != '\n';
            out.push_back(control ? '.' : c);
        }
    }

    // Read a raw string value. The caller expands environment variables, matching
    // the split between sub_1400089D0 and sub_140004AA0 in the original.
    [[nodiscard]] inline std::string ReadRegString(HKEY key, const char* valueName)
    {
        if (key == nullptr)
        {
            return std::string();
        }
        DWORD size = 0;
        if (::RegQueryValueExA(key, valueName, nullptr, nullptr, nullptr, &size) != ERROR_SUCCESS || size == 0)
        {
            return std::string();
        }
        std::vector<char> buffer(size + 1, '\0');
        if (::RegQueryValueExA(key, valueName, nullptr, nullptr, reinterpret_cast<LPBYTE>(buffer.data()), &size) !=
            ERROR_SUCCESS)
        {
            return std::string();
        }
        return std::string(buffer.data());
    }

    [[nodiscard]] inline std::string ExpandPath(const std::string& token)
    {
        // The WinMgmtr.Dll special case the original handles in sub_140004AA0.
        if (::_stricmp(token.c_str(), "WinMgmtr.Dll") == 0)
        {
            char systemDir[MAX_PATH] = {};
            const UINT n = ::GetSystemDirectoryA(systemDir, static_cast<UINT>(std::size(systemDir)));
            if (n != 0 && n < std::size(systemDir))
            {
                return std::string(systemDir) + "\\Wbem\\WinMgmtr.Dll";
            }
        }
        const DWORD needed = ::ExpandEnvironmentStringsA(token.c_str(), nullptr, 0);
        if (needed == 0)
        {
            return token;
        }
        std::vector<char> buffer(needed, '\0');
        const DWORD written = ::ExpandEnvironmentStringsA(token.c_str(), buffer.data(), needed);
        if (written == 0 || written > needed)
        {
            return token;
        }
        return std::string(buffer.data());
    }

    // ponytail: the original keeps a global module cache (sub_140008560) so a DLL is
    // mapped once across every record. A process-lifetime cache here does the same.
    [[nodiscard]] inline HMODULE LoadMessageModule(const std::string& path)
    {
        static std::vector<std::pair<std::string, HMODULE>> cache;
        for (const auto& entry : cache)
        {
            if (::_stricmp(entry.first.c_str(), path.c_str()) == 0)
            {
                return entry.second;
            }
        }
        const HMODULE module = ::LoadLibraryExA(path.c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE);
        if (module != nullptr)
        {
            cache.emplace_back(path, module);
        }
        return module;
    }

    // Split a semicolon-separated EventMessageFile/ParameterMessageFile value into
    // expanded, loaded module handles.
    [[nodiscard]] inline std::vector<HMODULE> LoadModuleList(const std::string& value)
    {
        std::vector<HMODULE> modules;
        size_t start = 0;
        while (start <= value.size())
        {
            const size_t semi = value.find(';', start);
            const std::string token = value.substr(start, semi == std::string::npos ? std::string::npos : semi - start);
            if (!token.empty())
            {
                const HMODULE module = LoadMessageModule(ExpandPath(token));
                modules.push_back(module);
            }
            if (semi == std::string::npos)
            {
                break;
            }
            start = semi + 1;
        }
        return modules;
    }

    // The message modules of one event source.
    struct SourceModules
    {
        std::vector<HMODULE> message;
        std::vector<HMODULE> parameter;
    };

    // What one dump resolves once and reuses for every record (C-H2, C-M2). A log
    // holds a few dozen sources and SIDs across tens of thousands of records, and
    // against a remote target each lookup is an RPC.
    struct DumpCache
    {
        std::unordered_map<std::string, SourceModules> sources;
        std::unordered_map<std::string, std::optional<std::pair<std::string, std::string>>> accounts;
    };

    // The source's modules, read from its registry key on first use. The fallback
    // key is the log's PrimaryModule key or the log key itself (sub_140004D30).
    [[nodiscard]] inline const SourceModules& ModulesForSource(DumpCache& cache, HKEY logKey, HKEY fallbackKey,
                                                              const char* source)
    {
        const auto [it, fresh] = cache.sources.try_emplace(source);
        if (fresh)
        {
            RegKeyGuard sourceKey;
            if (::RegOpenKeyExA(logKey, source, 0, KEY_READ, sourceKey.put()) != ERROR_SUCCESS)
            {
                sourceKey.reset();
            }
            std::string messageFiles = ReadRegString(sourceKey.get(), "EventMessageFile");
            if (messageFiles.empty())
            {
                messageFiles = ReadRegString(fallbackKey, "EventMessageFile");
            }
            std::string parameterFiles = ReadRegString(sourceKey.get(), "ParameterMessageFile");
            if (parameterFiles.empty())
            {
                parameterFiles = ReadRegString(fallbackKey, "ParameterMessageFile");
            }
            it->second.message = LoadModuleList(messageFiles);
            it->second.parameter = LoadModuleList(parameterFiles);
        }
        return it->second;
    }

    // Format one message id against the first module that resolves it, returning a
    // LocalAlloc buffer or nullptr.
    [[nodiscard]] inline rews::UniqueLocal FormatFromModules(const std::vector<HMODULE>& modules, DWORD messageId,
                                                             DWORD flags, DWORD_PTR* args)
    {
        for (const HMODULE module : modules)
        {
            if (module == nullptr)
            {
                continue;
            }
            char* buffer = nullptr;
            const DWORD count = ::FormatMessageA(flags, module, messageId, 0, reinterpret_cast<LPSTR>(&buffer), 0,
                                                 reinterpret_cast<va_list*>(args));
            rews::UniqueLocal owned(buffer);
            if (count != 0 && owned)
            {
                return owned;
            }
        }
        return rews::UniqueLocal();
    }

    // Replace every %%n reference in an insertion string with the resolved parameter
    // message, mirroring the inner loop of sub_140006A20. A parameter message gets
    // no inserts, so its own %n tokens stay as text (S-M9, S-L18).
    [[nodiscard]] inline std::string ExpandParameters(const char* text, const std::vector<HMODULE>& paramModules)
    {
        constexpr DWORD kParameterFlags =
            FORMAT_MESSAGE_FROM_HMODULE | FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_IGNORE_INSERTS;
        std::string out;
        const char* p = text;
        for (;;)
        {
            const char* marker = std::strstr(p, "%%");
            if (marker == nullptr)
            {
                out.append(p);
                break;
            }
            out.append(p, marker);
            const char* digits = marker + 2;
            DWORD id = 0;
            bool any = false;
            while (*digits >= '0' && *digits <= '9')
            {
                id = id * 10 + static_cast<DWORD>(*digits - '0');
                ++digits;
                any = true;
            }
            const rews::UniqueLocal resolved =
                any ? FormatFromModules(paramModules, id & 0xFFFF, kParameterFlags, nullptr) : rews::UniqueLocal();
            if (resolved)
            {
                out.append(static_cast<const char*>(resolved.get()));
            }
            else
            {
                out.append(marker, digits);
            }
            p = digits;
        }
        return out;
    }

    // Collapse the message's embedded line breaks the way sub_140006A20 does before
    // return. In one-line mode tab, CR, and LF all become spaces. In full mode a
    // lone LF that is not part of a CRLF pair becomes a space.
    inline void NormalizeMessage(std::string& msg, bool oneLine)
    {
        const size_t len = msg.size();
        if (oneLine)
        {
            for (char& c : msg)
            {
                if (c == '\t' || c == '\n' || c == '\r')
                {
                    c = ' ';
                }
            }
            return;
        }
        for (size_t i = 0; i < len; ++i)
        {
            const char c = msg[i];
            const bool prevCr = i >= 1 && msg[i - 1] == '\r';
            const bool prev2Cr = i >= 2 && msg[i - 2] == '\r';
            const bool nextCr = i + 1 < len && msg[i + 1] == '\r';
            if (c == '\r' && prev2Cr)
            {
                if (i + 1 < len)
                {
                    msg[i + 1] = ' ';
                }
                msg[i] = ' ';
            }
            else if (c == '\n' && !nextCr && !prevCr)
            {
                msg[i] = ' ';
            }
        }
    }

    // The literal "%1" to "%99" texts that fill the insert slots a record does not
    // supply, so FormatMessage never reads past the strings it was given (S-M9).
    [[nodiscard]] inline const std::vector<std::string>& InsertPlaceholders()
    {
        static const std::vector<std::string> placeholders = []
        {
            std::vector<std::string> v;
            v.reserve(kMaxInserts);
            for (size_t i = 1; i <= kMaxInserts; ++i)
            {
                v.push_back("%" + std::to_string(i));
            }
            return v;
        }();
        return placeholders;
    }

    // Resolve the record's message. Sets available to whether a message DLL produced
    // output. When it did not, the returned string is the insertion strings joined
    // with spaces, which the caller presents under Insertion strings.
    [[nodiscard]] inline std::string FormatEventMessage(DumpCache& cache, HKEY logKey, HKEY fallbackKey,
                                                        const RecordView& rec, bool oneLine, bool& available)
    {
        constexpr DWORD kEventFlags =
            FORMAT_MESSAGE_FROM_HMODULE | FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_ARGUMENT_ARRAY;
        available = false;

        const SourceModules& modules = ModulesForSource(cache, logKey, fallbackKey, rec.source);

        const size_t numStrings = rec.strings.size();
        std::vector<std::string> expandedStore(numStrings);
        std::vector<DWORD_PTR> args(std::max(numStrings, kMaxInserts), 0);
        for (size_t i = 0; i < numStrings; ++i)
        {
            if (std::strstr(rec.strings[i], "%%") != nullptr)
            {
                expandedStore[i] = ExpandParameters(rec.strings[i], modules.parameter);
                args[i] = reinterpret_cast<DWORD_PTR>(expandedStore[i].c_str());
            }
            else
            {
                args[i] = reinterpret_cast<DWORD_PTR>(rec.strings[i]);
            }
        }
        const std::vector<std::string>& placeholders = InsertPlaceholders();
        for (size_t i = numStrings; i < kMaxInserts; ++i)
        {
            args[i] = reinterpret_cast<DWORD_PTR>(placeholders[i].c_str());
        }

        std::string result;
        const rews::UniqueLocal formatted =
            FormatFromModules(modules.message, rec.header.EventID, kEventFlags, args.data());
        if (formatted)
        {
            available = true;
            result.assign(static_cast<const char*>(formatted.get()));
        }
        else
        {
            for (size_t i = 0; i < numStrings; ++i)
            {
                result.append(reinterpret_cast<const char*>(args[i]));
                result.push_back(' ');
            }
            // The original closes the joined insertion strings with a newline
            // (sub_140006A20), which NormalizeMessage then folds into a space.
            result.push_back('\n');
        }

        NormalizeMessage(result, oneLine);
        return result;
    }

    // Resolve a SID to its account name and domain. Mirrors sub_140008670: the name
    // field comes first, the domain second, which is the order the original then
    // prints (name backslash domain). One call into stack buffers covers every
    // normal name. Longer names take the sizes that call reports.
    [[nodiscard]] inline bool ResolveSid(const char* machine, PSID sid, std::string& name, std::string& domain)
    {
        char nameBuffer[kAccountBuffer] = {};
        char domainBuffer[kAccountBuffer] = {};
        DWORD nameLen = kAccountBuffer;
        DWORD domainLen = kAccountBuffer;
        SID_NAME_USE use = SidTypeUnknown;
        if (::LookupAccountSidA(machine, sid, nameBuffer, &nameLen, domainBuffer, &domainLen, &use))
        {
            name.assign(nameBuffer);
            domain.assign(domainBuffer);
            return true;
        }
        if (::GetLastError() != ERROR_INSUFFICIENT_BUFFER)
        {
            return false;
        }
        std::vector<char> bigName(std::max(nameLen, kAccountBuffer), '\0');
        std::vector<char> bigDomain(std::max(domainLen, kAccountBuffer), '\0');
        nameLen = static_cast<DWORD>(bigName.size());
        domainLen = static_cast<DWORD>(bigDomain.size());
        if (!::LookupAccountSidA(machine, sid, bigName.data(), &nameLen, bigDomain.data(), &domainLen, &use))
        {
            return false;
        }
        name.assign(bigName.data());
        domain.assign(bigDomain.data());
        return true;
    }

    // The account for a SID, looked up once per dump and keyed by the SID bytes.
    [[nodiscard]] inline const std::pair<std::string, std::string>* LookupAccount(DumpCache& cache,
                                                                                  const char* machine, PSID sid)
    {
        const std::string key(static_cast<const char*>(sid), ::GetLengthSid(sid));
        const auto [it, fresh] = cache.accounts.try_emplace(key);
        if (fresh)
        {
            std::string name;
            std::string domain;
            if (ResolveSid(machine, sid, name, domain))
            {
                it->second.emplace(std::move(name), std::move(domain));
            }
        }
        return it->second ? &*it->second : nullptr;
    }

    // Build the text for one record, so it reaches the console in one write (C-L2).
    [[nodiscard]] inline std::string FormatRecord(DumpCache& cache, const RecordView& rec, const Options& o,
                                                  const char* machine, HKEY logKey, HKEY fallbackKey)
    {
        const char* typeStr = TypeString(rec.header.EventType);
        const int eventId = static_cast<int>(rec.header.EventID & 0xFFFF);
        const int recordNumber = static_cast<int>(rec.header.RecordNumber);
        const bool hasStrings = !rec.strings.empty();

        char dateStr[kFormatBuffer] = {};
        char timeStr[kFormatBuffer] = {};
        FormatRecordDateTime(rec.header.TimeGenerated, dateStr, timeStr);

        bool available = false;
        const std::string message = FormatEventMessage(cache, logKey, fallbackKey, rec, o.oneLine, available);

        const std::pair<std::string, std::string>* account =
            rec.sid != nullptr ? LookupAccount(cache, machine, rec.sid) : nullptr;

        std::string out;
        if (o.oneLine)
        {
            const char d = o.delimiter;
            out += rews::FormatA("%03d", recordNumber);
            out.push_back(d);
            out += o.logName;
            out.push_back(d);
            AppendText(out, rec.source);
            out.push_back(d);
            out += typeStr;
            out.push_back(d);
            AppendText(out, rec.computer);
            out.push_back(d);
            out += dateStr;
            out.push_back(' ');
            out += timeStr;
            out.push_back(d);
            out += rews::FormatA("%d", eventId);
            out.push_back(d);
            if (account != nullptr)
            {
                AppendText(out, account->first);
                out.push_back('\\');
                AppendText(out, account->second);
            }
            else
            {
                out += "None";
            }
            out.push_back(d);
            out.push_back('"');
            if (!available)
            {
                out += "Message text not available.";
                if (hasStrings)
                {
                    out += "  Insertion strings: ";
                }
            }
            AppendText(out, message);
            out += "\"\n";
            return out;
        }

        out += rews::FormatA("[%03d] ", recordNumber);
        AppendText(out, rec.source);
        out += "\n   Type:     ";
        out += typeStr;
        out += " \n   Computer: ";
        AppendText(out, rec.computer);
        out += "\n   Time:     ";
        out += dateStr;
        out.push_back(' ');
        out += timeStr;
        out += rews::FormatA("   ID:       %d \n", eventId);
        if (account != nullptr)
        {
            out += "   User:     ";
            AppendText(out, account->first);
            out.push_back('\\');
            AppendText(out, account->second);
            out.push_back('\n');
        }
        if (available)
        {
            AppendText(out, message);
            out.push_back('\n');
        }
        else
        {
            out += "Message text not available.";
            if (hasStrings)
            {
                out += "  Insertion strings:\n\t";
                AppendText(out, message);
            }
            out += "\n\n";
        }

        if (!rec.data.empty() && o.extended)
        {
            out += "   Data:\n";
            const size_t length = rec.data.size();
            for (size_t offset = 0; offset < length;)
            {
                const size_t chunk = std::min<size_t>(kHexBytesPerLine, length - offset);
                out += rews::FormatA("   %04X: ", static_cast<unsigned>(offset));
                for (size_t i = 0; i < chunk; ++i)
                {
                    out += rews::FormatA("%02X ", static_cast<unsigned>(rec.data[offset + i]));
                }
                for (size_t i = chunk; i < kHexBytesPerLine; ++i)
                {
                    out += "   ";
                }
                for (size_t i = 0; i < chunk; ++i)
                {
                    const auto byte = static_cast<unsigned char>(rec.data[offset + i]);
                    out.push_back(std::isprint(byte) != 0 ? static_cast<char>(byte) : '.');
                }
                out.push_back('\n');
                offset += chunk;
            }
            out.push_back('\n');
        }
        return out;
    }

    inline void PrintRecord(DumpCache& cache, const RecordView& rec, const Options& o, const char* machine,
                            HKEY logKey, HKEY fallbackKey)
    {
        const std::string text = FormatRecord(cache, rec, o, machine, logKey, fallbackKey);
        std::fwrite(text.data(), 1, text.size(), stdout);
    }
} // namespace psloglist
