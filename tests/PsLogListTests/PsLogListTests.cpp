// PsLogListTests -- the record parser, message formatting and switch parsing of
// src\PsLogList against hostile records and outside answers (T-H2, S-M8, S-M9).
//
// Records are built here byte by byte and placed flush against a no-access page,
// so any read past a record faults. Messages resolve against the message table in
// PsLogListTests.rc through a throwaway HKCU key that stands in for the log key,
// the way an EventLog source key names its message file. Nothing is written to a
// real event log. The key is deleted at the end.
#include <windows.h>
#include <sddl.h>

#include <cstddef>
#include <cstring>
#include <memory>
#include <random>
#include <string>
#include <vector>

#include "GuardedBuffer.h"
#include "check.h"

#include "PsLogList/CommandLine.h"
#include "PsLogList/EventLog.h"

namespace
{
    using namespace psloglist;

    struct Spec
    {
        DWORD recordNumber = 7;
        DWORD eventId = 100;
        WORD type = EVENTLOG_INFORMATION_TYPE;
        DWORD time = 1700000000;
        std::string source = "rews-src";
        std::string computer = "HOST";
        std::vector<std::string> strings;
        std::vector<unsigned char> sid;
        std::vector<unsigned char> data;
    };

    void Pad4(std::vector<unsigned char>& b)
    {
        while (b.size() % 4 != 0)
        {
            b.push_back(0);
        }
    }

    void Put(std::vector<unsigned char>& b, const void* p, size_t n)
    {
        const auto* c = static_cast<const unsigned char*>(p);
        b.insert(b.end(), c, c + n);
    }

    // An EVENTLOGRECORD laid out the way the event log service writes one.
    [[nodiscard]] std::vector<unsigned char> Build(const Spec& s)
    {
        std::vector<unsigned char> b(sizeof(EVENTLOGRECORD), 0);
        Put(b, s.source.c_str(), s.source.size() + 1);
        Put(b, s.computer.c_str(), s.computer.size() + 1);
        Pad4(b);
        const size_t sidOffset = b.size();
        Put(b, s.sid.data(), s.sid.size());
        const size_t stringOffset = b.size();
        for (const std::string& str : s.strings)
        {
            Put(b, str.c_str(), str.size() + 1);
        }
        const size_t dataOffset = b.size();
        Put(b, s.data.data(), s.data.size());
        Pad4(b);
        const DWORD length = static_cast<DWORD>(b.size() + sizeof(DWORD));
        Put(b, &length, sizeof(length));

        EVENTLOGRECORD h = {};
        h.Length = length;
        h.Reserved = 0x654C664C; // "LfLe"
        h.RecordNumber = s.recordNumber;
        h.TimeGenerated = s.time;
        h.TimeWritten = s.time;
        h.EventID = s.eventId;
        h.EventType = s.type;
        h.NumStrings = static_cast<WORD>(s.strings.size());
        h.StringOffset = static_cast<DWORD>(stringOffset);
        h.UserSidLength = static_cast<DWORD>(s.sid.size());
        h.UserSidOffset = static_cast<DWORD>(sidOffset);
        h.DataLength = static_cast<DWORD>(s.data.size());
        h.DataOffset = static_cast<DWORD>(dataOffset);
        std::memcpy(b.data(), &h, sizeof(h));
        return b;
    }

    void SetHeader(std::vector<unsigned char>& b, size_t field, DWORD value)
    {
        std::memcpy(b.data() + field, &value, sizeof(value));
    }

    [[nodiscard]] std::vector<unsigned char> SidBytes(const char* text)
    {
        std::vector<unsigned char> out;
        PSID sid = nullptr;
        if (::ConvertStringSidToSidA(text, &sid))
        {
            const auto* p = static_cast<const unsigned char*>(sid);
            out.assign(p, p + ::GetLengthSid(sid));
            ::LocalFree(sid);
        }
        return out;
    }

    // Parse bytes that end flush against a no-access page.
    struct Parsed
    {
        std::unique_ptr<rews::test::GuardedBuffer> buffer;
        RecordView view;
        RecordStatus status = RecordStatus::BadLength;
    };

    [[nodiscard]] Parsed ParseGuarded(const std::vector<unsigned char>& bytes)
    {
        Parsed p;
        p.buffer = std::make_unique<rews::test::GuardedBuffer>(bytes);
        const rews::ByteReader batch(p.buffer->data(), p.buffer->size());
        p.status = ParseRecord(batch, 0, p.view);
        return p;
    }

    [[nodiscard]] bool Inside(const Parsed& p, const void* ptr, size_t n)
    {
        const auto* b = p.buffer->data();
        const auto* q = static_cast<const unsigned char*>(ptr);
        return q >= b && q <= b + p.buffer->size() && n <= static_cast<size_t>(b + p.buffer->size() - q);
    }

    constexpr size_t kOffLength = offsetof(EVENTLOGRECORD, Length);
    constexpr size_t kOffNumStrings = offsetof(EVENTLOGRECORD, NumStrings);
    constexpr size_t kOffStringOffset = offsetof(EVENTLOGRECORD, StringOffset);
    constexpr size_t kOffSidLength = offsetof(EVENTLOGRECORD, UserSidLength);
    constexpr size_t kOffSidOffset = offsetof(EVENTLOGRECORD, UserSidOffset);
    constexpr size_t kOffDataLength = offsetof(EVENTLOGRECORD, DataLength);
    constexpr size_t kOffDataOffset = offsetof(EVENTLOGRECORD, DataOffset);

    void TestWellFormed()
    {
        Spec s;
        s.strings = {"alpha", "beta"};
        s.sid = SidBytes("S-1-5-18");
        s.data = {1, 2, 3, 4, 5};
        const Parsed p = ParseGuarded(Build(s));
        CHECK(p.status == RecordStatus::Ok);
        CHECK(std::strcmp(p.view.source, "rews-src") == 0);
        CHECK(std::strcmp(p.view.computer, "HOST") == 0);
        CHECK(p.view.strings.size() == 2);
        CHECK(p.view.strings.size() == 2 && std::strcmp(p.view.strings[1], "beta") == 0);
        CHECK(p.view.sid != nullptr && ::GetLengthSid(p.view.sid) == 12);
        CHECK(p.view.data.size() == 5 && static_cast<int>(p.view.data[4]) == 5);
        CHECK(p.view.header.RecordNumber == 7);

        // A record with nothing optional.
        const Parsed bare = ParseGuarded(Build(Spec{}));
        CHECK(bare.status == RecordStatus::Ok);
        CHECK(bare.view.strings.empty() && bare.view.sid == nullptr && bare.view.data.empty());
    }

    void TestHostileLengths()
    {
        Spec s;
        s.strings = {"one"};
        std::vector<unsigned char> b = Build(s);

        const DWORD lengths[] = {0, 1, 55, static_cast<DWORD>(b.size() + 1), 0xFFFFFFFF};
        for (const DWORD len : lengths)
        {
            std::vector<unsigned char> c = b;
            SetHeader(c, kOffLength, len);
            CHECK(ParseGuarded(c).status == RecordStatus::BadLength);
        }

        // A batch shorter than one header.
        const std::vector<unsigned char> stub(b.begin(), b.begin() + 20);
        CHECK(ParseGuarded(stub).status == RecordStatus::BadLength);
        CHECK(ParseGuarded({}).status == RecordStatus::BadLength);

        // A record that claims less than it holds is cut to its length: the
        // trailing bytes then belong to no field, which is fine.
        std::vector<unsigned char> shorter = b;
        SetHeader(shorter, kOffLength, static_cast<DWORD>(sizeof(EVENTLOGRECORD) + 16));
        const Parsed p = ParseGuarded(shorter);
        CHECK(p.status == RecordStatus::Malformed); // the string offset now lies past the end
    }

    void TestHostileFields()
    {
        // Source with no terminator before the guard page.
        {
            std::vector<unsigned char> b(sizeof(EVENTLOGRECORD) + 8, 'A');
            SetHeader(b, kOffLength, static_cast<DWORD>(b.size()));
            std::memset(b.data() + sizeof(DWORD), 0, sizeof(EVENTLOGRECORD) - sizeof(DWORD));
            CHECK(ParseGuarded(b).status == RecordStatus::Malformed);
        }
        // Computer name runs into the guard page.
        {
            std::vector<unsigned char> b(sizeof(EVENTLOGRECORD), 0);
            Put(b, "src", 4);
            Put(b, "HOSTNAME", 8);
            SetHeader(b, kOffLength, static_cast<DWORD>(b.size()));
            CHECK(ParseGuarded(b).status == RecordStatus::Malformed);
        }

        Spec s;
        s.strings = {"first", "second"};
        s.sid = SidBytes("S-1-5-32-544");
        s.data = {9, 9, 9};
        const std::vector<unsigned char> good = Build(s);

        auto mutated = [&](size_t field, DWORD value)
        {
            std::vector<unsigned char> c = good;
            SetHeader(c, field, value);
            return ParseGuarded(c).status;
        };

        // Strings: offset past the end, wrapping offsets, more strings than present.
        CHECK(mutated(kOffStringOffset, static_cast<DWORD>(good.size())) == RecordStatus::Malformed);
        CHECK(mutated(kOffStringOffset, 0xFFFFFFF0u) == RecordStatus::Malformed);
        {
            std::vector<unsigned char> c = good;
            const WORD many = 40;
            std::memcpy(c.data() + kOffNumStrings, &many, sizeof(many));
            CHECK(ParseGuarded(c).status == RecordStatus::Malformed);
        }
        // The record ends inside its last string, flush against the guard page.
        {
            DWORD stringOffset = 0;
            std::memcpy(&stringOffset, good.data() + kOffStringOffset, sizeof(stringOffset));
            const size_t cut = stringOffset + std::strlen("first") + 1 + 3; // three bytes into "second"
            std::vector<unsigned char> c(good.begin(), good.begin() + static_cast<std::ptrdiff_t>(cut));
            SetHeader(c, kOffLength, static_cast<DWORD>(cut));
            SetHeader(c, kOffDataLength, 0);
            SetHeader(c, kOffSidLength, 0);
            CHECK(ParseGuarded(c).status == RecordStatus::Malformed);
            SetHeader(c, kOffNumStrings, 1); // the first string alone still parses (and keeps EventCategory 0)
            CHECK(ParseGuarded(c).status == RecordStatus::Ok);
        }

        // SID: past the end, wrapping, too short for a header, a sub-authority count
        // larger than the bytes given, a bad revision.
        CHECK(mutated(kOffSidOffset, static_cast<DWORD>(good.size() - 4)) == RecordStatus::Malformed);
        CHECK(mutated(kOffSidOffset, 0xFFFFFFFCu) == RecordStatus::Malformed);
        CHECK(mutated(kOffSidLength, 4) == RecordStatus::Malformed);
        CHECK(mutated(kOffSidLength, 0xFFFFFFFFu) == RecordStatus::Malformed);
        {
            std::vector<unsigned char> c = good;
            DWORD sidOffset = 0;
            std::memcpy(&sidOffset, c.data() + kOffSidOffset, sizeof(sidOffset));
            c[sidOffset + 1] = 15; // claims 15 sub-authorities in 16 bytes
            CHECK(ParseGuarded(c).status == RecordStatus::Malformed);
            c[sidOffset + 1] = 2;
            c[sidOffset] = 9; // revision 9
            CHECK(ParseGuarded(c).status == RecordStatus::Malformed);
        }

        // Data: past the end and a wrapping offset plus length.
        CHECK(mutated(kOffDataOffset, static_cast<DWORD>(good.size())) == RecordStatus::Malformed);
        CHECK(mutated(kOffDataOffset, 0xFFFFFFFFu) == RecordStatus::Malformed);
        CHECK(mutated(kOffDataLength, 0x7FFFFFFFu) == RecordStatus::Malformed);

        // Fields that are zero length need no offset at all.
        CHECK(mutated(kOffDataLength, 0) == RecordStatus::Ok);
        CHECK(mutated(kOffSidLength, 0) == RecordStatus::Ok);
    }

    // Random mutations of a full record. Every result must either be refused or
    // point inside the record, and nothing may read past the guard page.
    void TestMutations()
    {
        Spec s;
        s.strings = {"alpha", "%%101", "gamma"};
        s.sid = SidBytes("S-1-5-21-1-2-3-1001");
        s.data = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9};
        const std::vector<unsigned char> good = Build(s);
        std::mt19937 rng(20261122);
        int ok = 0;
        int refused = 0;
        bool inside = true;
        for (int n = 0; n < 20000; ++n)
        {
            std::vector<unsigned char> c = good;
            const int edits = 1 + static_cast<int>(rng() % 4);
            for (int e = 0; e < edits; ++e)
            {
                c[rng() % c.size()] = static_cast<unsigned char>(rng());
            }
            if (rng() % 8 == 0)
            {
                c.resize(rng() % c.size());
            }
            const Parsed p = ParseGuarded(c);
            if (p.status != RecordStatus::Ok)
            {
                ++refused;
                continue;
            }
            ++ok;
            inside = inside && Inside(p, p.view.source, std::strlen(p.view.source) + 1);
            inside = inside && Inside(p, p.view.computer, std::strlen(p.view.computer) + 1);
            for (const char* str : p.view.strings)
            {
                inside = inside && Inside(p, str, std::strlen(str) + 1);
            }
            if (p.view.sid != nullptr)
            {
                inside = inside && Inside(p, p.view.sid, ::GetLengthSid(p.view.sid));
            }
            if (!p.view.data.empty())
            {
                inside = inside && Inside(p, p.view.data.data(), p.view.data.size());
            }
        }
        CHECK(inside);
        CHECK(ok > 0 && refused > 0);
        NOTE("mutations: %d parsed, %d refused", ok, refused);
    }

    // A throwaway HKCU key that plays the log key, with one source whose message
    // and parameter files are this test exe.
    struct LogKey
    {
        std::string path;
        HKEY key = nullptr;
        LogKey()
        {
            path = "Software\\rews-PsLogListTests-" + std::to_string(::GetCurrentProcessId());
            if (::RegCreateKeyExA(HKEY_CURRENT_USER, path.c_str(), 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &key,
                                  nullptr) != ERROR_SUCCESS)
            {
                key = nullptr;
                return;
            }
            char self[MAX_PATH] = {};
            const DWORD n = ::GetModuleFileNameA(nullptr, self, MAX_PATH);
            HKEY source = nullptr;
            if (n != 0 && n < MAX_PATH &&
                ::RegCreateKeyExA(key, "rews-src", 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &source, nullptr) ==
                    ERROR_SUCCESS)
            {
                ::RegSetValueExA(source, "EventMessageFile", 0, REG_SZ, reinterpret_cast<const BYTE*>(self), n + 1);
                ::RegSetValueExA(source, "ParameterMessageFile", 0, REG_SZ, reinterpret_cast<const BYTE*>(self),
                                 n + 1);
                ::RegCloseKey(source);
            }
        }
        ~LogKey()
        {
            if (key != nullptr)
            {
                ::RegCloseKey(key);
                ::RegDeleteTreeA(HKEY_CURRENT_USER, path.c_str());
            }
        }
        LogKey(const LogKey&) = delete;
        LogKey& operator=(const LogKey&) = delete;
    };

    [[nodiscard]] std::string Message(DumpCache& cache, HKEY logKey, const Spec& s, bool& available)
    {
        const Parsed p = ParseGuarded(Build(s));
        if (p.status != RecordStatus::Ok)
        {
            available = false;
            return "<parse failed>";
        }
        return FormatEventMessage(cache, logKey, logKey, p.view, false, available);
    }

    void TestMessages(const LogKey& log)
    {
        CHECK(log.key != nullptr);
        DumpCache cache;
        bool available = false;

        // Too few inserts: the missing ones print as their own %n text (S-M9).
        Spec s;
        s.strings = {"a", "b"};
        CHECK(Message(cache, log.key, s, available) == "Five a b %3 %4 %5");
        CHECK(available);

        s.strings.clear();
        CHECK(Message(cache, log.key, s, available) == "Five %1 %2 %3 %4 %5");

        s.eventId = 102;
        CHECK(Message(cache, log.key, s, available) == "Ninety-nine %99 end");

        // Every insert supplied, the normal case.
        s.eventId = 100;
        s.strings = {"1", "2", "3", "4", "5", "6"};
        CHECK(Message(cache, log.key, s, available) == "Five 1 2 3 4 5");

        // %%101 resolves to the parameter message, whose own %1 stays text because
        // a parameter message gets no inserts (S-L18).
        s.strings = {"see %%101 here", "x"};
        CHECK(Message(cache, log.key, s, available) == "Five see Param %1 here x %3 %4 %5");
        s.strings = {"%%999 and %%", "x"};
        CHECK(Message(cache, log.key, s, available) == "Five %%999 and %% x %3 %4 %5");

        // An id the table lacks falls back to the insertion strings.
        s.eventId = 4242;
        s.strings = {"p", "q"};
        CHECK(Message(cache, log.key, s, available) == "p q  ");
        CHECK(!available);

        // An unknown source has no modules at all.
        s.source = "rews-no-such-source";
        s.eventId = 100;
        CHECK(Message(cache, log.key, s, available) == "p q  ");
        CHECK(!available);

        // The source's modules were resolved once per source (C-M2).
        CHECK(cache.sources.size() == 2);
        CHECK(cache.sources["rews-src"].message.size() == 1 && cache.sources["rews-src"].message[0] != nullptr);
    }

    void TestFormatRecord(const LogKey& log)
    {
        DumpCache cache;
        Options o;
        o.logName = "Application";

        Spec s;
        s.strings = {"a", "b"};
        const Parsed p = ParseGuarded(Build(s));
        CHECK(p.status == RecordStatus::Ok);
        char date[kFormatBuffer] = {};
        char time[kFormatBuffer] = {};
        FormatRecordDateTime(s.time, date, time);
        const std::string when = std::string(date) + " " + time;

        CHECK(FormatRecord(cache, p.view, o, "HOST", log.key, log.key) ==
              "[007] rews-src\n   Type:     INFORMATION \n   Computer: HOST\n   Time:     " + when +
                  "   ID:       100 \nFive a b %3 %4 %5\n");

        o.oneLine = true;
        CHECK(FormatRecord(cache, p.view, o, "HOST", log.key, log.key) ==
              "007,Application,rews-src,INFORMATION,HOST," + when + ",100,None,\"Five a b %3 %4 %5\"\n");

        // No message: the insertion strings, then -x data with its ASCII column.
        o.oneLine = false;
        o.extended = true;
        Spec t;
        t.eventId = 7777;
        t.type = EVENTLOG_ERROR_TYPE;
        t.strings = {"left", "right"};
        for (unsigned char i = 0; i < 18; ++i)
        {
            t.data.push_back(static_cast<unsigned char>(0x41 + i));
        }
        t.data[1] = 0x01;
        const Parsed q = ParseGuarded(Build(t));
        std::string expected = "[007] rews-src\n   Type:     ERROR \n   Computer: HOST\n   Time:     " + when +
                               "   ID:       7777 \nMessage text not available.  Insertion strings:\n\tleft right  \n\n"
                               "   Data:\n"
                               "   0000: 41 01 43 44 45 46 47 48 49 4A 4B 4C 4D 4E 4F 50 A.CDEFGHIJKLMNOP\n"
                               "   0010: 51 52 ";
        expected += std::string(14 * 3, ' ') + "QR\n\n";
        CHECK(FormatRecord(cache, q.view, o, "HOST", log.key, log.key) == expected);

        // C0 controls from the record print as '.', tab, CR and LF stay (S-L8).
        o.extended = false;
        o.oneLine = true;
        Spec c;
        c.source = "src\x1b[2J";
        c.computer = "HO\x07ST";
        c.eventId = 9;
        c.strings = {"esc\x1b[31mred\x7f"};
        const Parsed r = ParseGuarded(Build(c));
        const std::string line = FormatRecord(cache, r.view, o, "HOST", log.key, log.key);
        CHECK(line.find('\x1b') == std::string::npos && line.find('\x07') == std::string::npos);
        CHECK(line.find("src.[2J,INFORMATION,HO.ST,") != std::string::npos);
        CHECK(line.find("esc.[31mred\x7f") != std::string::npos);

        std::string text;
        AppendText(text, std::string_view("a\tb\rc\nd\x01" "e\x1f", 10));
        CHECK(text == "a\tb\rc\nd.e.");
        text.clear();
        AppendText(text, std::string_view("\0", 1));
        CHECK(text == ".");
    }

    // One lookup per distinct SID per dump (C-H2).
    void TestAccountCache(const LogKey& log)
    {
        const std::string host = pstools::LocalComputerName();
        DumpCache cache;
        Options o;
        Spec s;
        s.sid = SidBytes("S-1-5-18");
        const Parsed p = ParseGuarded(Build(s));
        CHECK(p.status == RecordStatus::Ok);
        for (int i = 0; i < 50; ++i)
        {
            const std::string text = FormatRecord(cache, p.view, o, host.c_str(), log.key, log.key);
            CHECK(i != 0 || text.find("   User:     ") != std::string::npos);
        }
        CHECK(cache.accounts.size() == 1);
        const auto* account = LookupAccount(cache, host.c_str(), p.view.sid);
        CHECK(account != nullptr);

        // An unknown SID is looked up once and remembered as unknown.
        const std::vector<unsigned char> unknown = SidBytes("S-1-5-21-1-2-3-987654");
        PSID sid = const_cast<unsigned char*>(unknown.data());
        CHECK(LookupAccount(cache, host.c_str(), sid) == nullptr);
        CHECK(LookupAccount(cache, host.c_str(), sid) == nullptr);
        CHECK(cache.accounts.size() == 2);

        // A direct lookup gives what the cache holds.
        std::string name;
        std::string domain;
        CHECK(ResolveSid(host.c_str(), p.view.sid, name, domain));
        CHECK(account != nullptr && account->first == name && account->second == domain);
    }

    // Mutated records go through the whole formatter as well.
    void TestFormatterOnMutations(const LogKey& log)
    {
        Spec s;
        s.strings = {"one %%101", "two"};
        s.sid = SidBytes("S-1-5-18");
        s.data = {1, 2, 3, 4};
        const std::vector<unsigned char> good = Build(s);
        std::mt19937 rng(7);
        const std::string host = pstools::LocalComputerName();
        DumpCache cache;
        Options o;
        o.extended = true;
        int formatted = 0;
        for (int n = 0; n < 3000; ++n)
        {
            std::vector<unsigned char> c = good;
            c[rng() % c.size()] = static_cast<unsigned char>(rng());
            const Parsed p = ParseGuarded(c);
            if (p.status == RecordStatus::Ok)
            {
                formatted += FormatRecord(cache, p.view, o, host.c_str(), log.key, log.key).empty() ? 0 : 1;
            }
        }
        CHECK(formatted > 0);
    }

    [[nodiscard]] unsigned long long Ticks(const FILETIME& ft)
    {
        return (static_cast<unsigned long long>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
    }

    [[nodiscard]] bool Parse(std::vector<std::string> args, Options& o)
    {
        args.insert(args.begin(), "psloglist");
        std::vector<char*> argv;
        for (std::string& a : args)
        {
            argv.push_back(a.data());
        }
        argv.push_back(nullptr);
        return ParseCommandLine(static_cast<int>(args.size()), argv.data(), o);
    }

    void TestCommandLine()
    {
        CHECK(ParseCount("0") == 0);
        CHECK(ParseCount("18446744073709551615") == ULLONG_MAX);
        CHECK(ParseCount("18446744073709551616") == ULLONG_MAX);
        CHECK(ParseCount("99999999999999999999999999") == ULLONG_MAX);

        FILETIME now = {};
        ::GetSystemTimeAsFileTime(&now);
        FILETIME localNow = {};
        ::FileTimeToLocalFileTime(&now, &localNow);
        const unsigned long long nowTicks = Ticks(localNow);

        // A span before 1601 clamps to the epoch instead of wrapping (1A-L24).
        CHECK(Ticks(ComputeCutoff(ULLONG_MAX, kTicksPerHour, false)) == 0);
        CHECK(Ticks(ComputeCutoff(99999999999ULL, kTicksPerMinute, false)) == 0);
        CHECK(Ticks(ComputeCutoff(1000000, kTicksPerDay, false)) == 0);
        const unsigned long long hourAgo = Ticks(ComputeCutoff(1, kTicksPerHour, false));
        CHECK(hourAgo <= nowTicks - kTicksPerHour + 60 * kTicksPerSecond &&
              hourAgo + 60 * kTicksPerSecond >= nowTicks - kTicksPerHour);
        const FILETIME day = ComputeCutoff(1, kTicksPerDay, true);
        SYSTEMTIME st = {};
        CHECK(::FileTimeToSystemTime(&day, &st) != 0 && st.wHour == 0 && st.wMinute == 0 && st.wSecond == 0);

        Options o;
        CHECK(Parse({"-n", "99999999999", "System"}, o) && o.maxRecords == INT_MAX);
        Options o2;
        CHECK(Parse({"-n", "25", "-s", "-t", "\\t", "app"}, o2) && o2.maxRecords == 25 && o2.delimiter == '\t' &&
              o2.logName == "Application");
        Options o3;
        CHECK(Parse({"-h", "99999999999", "sec"}, o3) && o3.cutoffSet && Ticks(o3.cutoff) == 0 &&
              o3.logName == "Security");
        Options o4;
        CHECK(!Parse({"-n", "-5"}, o4));
        Options o5;
        CHECK(!Parse({"-t", ","}, o5)); // -t needs -s first
        Options o6;
        CHECK(Parse({"-i", "1,2,3,4,5,6,7,8,9,10,11,12"}, o6) && o6.includeIds.size() == kMaxIdList);

        FILETIME ft = {};
        SYSTEMTIME sys = {};
        CHECK(ParseDate("12/31/99", ft) && ::FileTimeToSystemTime(&ft, &sys) && sys.wYear == 1999);
        CHECK(ParseDate("01/02/03", ft) && ::FileTimeToSystemTime(&ft, &sys) && sys.wYear == 2003);
        CHECK(!ParseDate("1/2/90", ft)); // the original's year rule leaves 90 as year 90
        CHECK(!ParseDate("garbage", ft));
        Options o7;
        CHECK(!Parse({"-a", "02/01/20", "-b", "01/01/20"}, o7));
    }
}

int main()
{
    TestWellFormed();
    TestHostileLengths();
    TestHostileFields();
    TestMutations();
    TestCommandLine();
    {
        const LogKey log;
        TestMessages(log);
        TestFormatRecord(log);
        TestAccountCache(log);
        TestFormatterOnMutations(log);
    }
    return rews::test::Report("PsLogListTests");
}
