// DebugViewTests -- the DebugView filter, line store, export and capture.
//
// The tool's headers are compiled unchanged. The filter is checked against the
// matcher it replaced, kept below as an oracle, over random patterns and lines.
// The line store is checked against a brute-force filter of the rows it keeps.
// Save is checked against the old whole-file writer byte for byte, and its CSV
// against a strict parser on hostile cells.
//
// --flood [lines] runs the real DBWIN capture in this process: a writer thread
// sends sequenced OutputDebugStringA lines, a message-only window drains the
// batches into a LineStore, another thread times WM_NULL round trips, and the
// result is saved through SaveReport and read back for missing numbers. It
// prints one Name=value line per metric for tests\DebugViewTests\perf\flood.ps1.
// It touches the session's DBWIN objects, so it is kept out of the normal run.
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <random>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "check.h"
#include "ExportChecks.h"
#include "TempDir.h"
#include "DebugView/Capture.h"
#include "DebugView/Export.h"
#include "DebugView/Filter.h"
#include "DebugView/LineStore.h"

namespace
{
    // The matcher Filter.h used before 2B.D-M1, verbatim in behaviour.
    struct OldFilter
    {
        std::wstring include = L"*";
        std::wstring exclude;
        std::wstring highlight;

        bool shows(const std::wstring& line) const
        {
            std::wstring lo = lower(line);
            if (!matchesAny(include, lo, true))
            {
                return false;
            }
            return !matchesAny(exclude, lo, false);
        }
        bool highlights(const std::wstring& line) const
        {
            return matchesAny(highlight, lower(line), false);
        }
        static std::wstring lower(const std::wstring& s)
        {
            std::wstring r = s;
            for (wchar_t& c : r)
            {
                c = static_cast<wchar_t>(towlower(c));
            }
            return r;
        }
        static bool matchesAny(const std::wstring& patterns, const std::wstring& lowLine, bool emptyMatchesAll)
        {
            std::vector<std::wstring> parts = split(patterns);
            if (parts.empty())
            {
                return emptyMatchesAll;
            }
            bool any = false;
            for (const std::wstring& p : parts)
            {
                if (p.empty())
                {
                    continue;
                }
                any = true;
                if (p == L"*")
                {
                    return true;
                }
                if (wildContains(lowLine, lower(p)))
                {
                    return true;
                }
            }
            return any ? false : emptyMatchesAll;
        }
        static std::vector<std::wstring> split(const std::wstring& s)
        {
            std::vector<std::wstring> out;
            size_t start = 0;
            for (size_t i = 0; i <= s.size(); ++i)
            {
                if (i == s.size() || s[i] == L';')
                {
                    std::wstring tok = s.substr(start, i - start);
                    size_t a = tok.find_first_not_of(L" \t");
                    size_t b = tok.find_last_not_of(L" \t");
                    if (a != std::wstring::npos)
                    {
                        out.push_back(tok.substr(a, b - a + 1));
                    }
                    start = i + 1;
                }
            }
            return out;
        }
        static bool wildContains(const std::wstring& line, const std::wstring& pat)
        {
            size_t pos = 0;
            size_t seg = 0;
            while (seg < pat.size())
            {
                size_t star = pat.find(L'*', seg);
                std::wstring piece = pat.substr(seg, star == std::wstring::npos ? std::wstring::npos : star - seg);
                if (!piece.empty())
                {
                    size_t at = line.find(piece, pos);
                    if (at == std::wstring::npos)
                    {
                        return false;
                    }
                    pos = at + piece.size();
                }
                if (star == std::wstring::npos)
                {
                    break;
                }
                seg = star + 1;
            }
            return true;
        }
    };

    std::wstring RandomText(std::mt19937& rng, const wchar_t* alphabet, size_t maxLen)
    {
        const size_t n = std::wcslen(alphabet);
        std::uniform_int_distribution<size_t> len(0, maxLen);
        std::uniform_int_distribution<size_t> pick(0, n - 1);
        std::wstring s;
        const size_t l = len(rng);
        for (size_t i = 0; i < l; ++i)
        {
            s.push_back(alphabet[pick(rng)]);
        }
        return s;
    }

    void TestFilterEquivalence()
    {
        std::mt19937 rng(20261122);
        const wchar_t* lineChars = L"abcABC xyz*;\t";
        const wchar_t* patChars = L"abcAB *; \t";
        int agree = 0;
        int total = 0;
        Filter f;
        OldFilter o;
        for (int round = 0; round < 400; ++round)
        {
            f.include = o.include = round % 7 == 0 ? std::wstring(L"*") : RandomText(rng, patChars, 9);
            f.exclude = o.exclude = RandomText(rng, patChars, 7);
            f.highlight = o.highlight = RandomText(rng, patChars, 7);
            for (int i = 0; i < 50; ++i)
            {
                const std::wstring line = RandomText(rng, lineChars, 14);
                ++total;
                agree += (f.shows(line) == o.shows(line) && f.highlights(line) == o.highlights(line)) ? 1 : 0;
            }
        }
        CHECK(agree == total);

        // Fixed cases from the dialog's grammar.
        Filter g;
        CHECK(g.shows(L"anything"));
        CHECK(!g.highlights(L"anything"));
        g.include = L"err*disk; WARN";
        g.exclude = L"ignore";
        g.highlight = L"*";
        CHECK(g.shows(L"An ERROR on disk 2"));
        CHECK(g.shows(L"a warning"));
        CHECK(!g.shows(L"error, please ignore the disk"));
        CHECK(!g.shows(L"disk error"));
        CHECK(g.highlights(L"x"));
        g.include = L"  ;  ;";
        CHECK(g.shows(L"empty include fields pass everything"));
    }

    std::vector<DbgRow> Rows(unsigned first, unsigned count)
    {
        std::vector<DbgRow> v;
        for (unsigned i = first; i < first + count; ++i)
        {
            DbgRow r;
            r.pid = 1000 + i % 3;
            r.message = (i % 4 == 0 ? L"keep " : L"drop ") + std::to_wstring(i);
            v.push_back(std::move(r));
        }
        return v;
    }

    void TestLineStore()
    {
        Filter keep;
        keep.include = L"keep";
        LineStore s;
        const LineStore::AddResult a = s.add(Rows(0, 1000), keep, 0);
        CHECK(a.visible == 250 && !a.trimmed);
        CHECK(s.rowCount() == 1000 && s.viewSize() == 250);
        CHECK(s.viewAt(0).message == L"keep 0" && s.viewAt(0).seq == 0);
        CHECK(s.viewAt(249).message == L"keep 996" && s.viewAt(249).seq == 996);

        // Trimming to a depth pops both fronts and leaves exactly what a fresh
        // filter over the kept rows would show.
        const LineStore::AddResult b = s.add(Rows(1000, 1000), keep, 300);
        CHECK(b.trimmed);
        CHECK(s.rowCount() == 300);
        CHECK(s.viewSize() == 75);
        CHECK(s.viewAt(0).seq == 1700 && s.viewAt(74).seq == 1996);
        bool dense = true;
        for (size_t i = 0; i < s.viewSize(); ++i)
        {
            dense = dense && s.viewAt(i).seq == 1700 + 4 * i && s.viewAt(i).message == L"keep " + std::to_wstring(1700 + 4 * i);
        }
        CHECK(dense);

        // A filter change refilters the kept rows once.
        Filter all;
        s.refilter(all);
        CHECK(s.viewSize() == 300 && s.viewAt(0).seq == 1700);
        CHECK(s.bytes() > 300 * sizeof(DbgRow));

        // A depth larger than the store and a trim to the same size change nothing.
        CHECK(!s.trim(0));
        CHECK(!s.trim(300));
        CHECK(s.trim(1));
        CHECK(s.rowCount() == 1 && s.viewSize() == 1 && s.viewAt(0).seq == 1999);

        s.clear();
        CHECK(s.rowCount() == 0 && s.viewSize() == 0 && s.bytes() == 0);
        static_cast<void>(s.add(Rows(0, 3), all, 0));
        CHECK(s.viewAt(0).seq == 0); // numbering starts again after Clear

        // A batch bigger than the depth keeps only its tail.
        LineStore t;
        static_cast<void>(t.add(Rows(0, 50), all, 10));
        CHECK(t.rowCount() == 10 && t.viewAt(0).seq == 40 && t.viewAt(9).seq == 49);
    }

    // The whole-file writer Export.h had before 2B.D-M2, for a byte comparison.
    std::string OldWrite(const Report& rep, ExportFormat fmt, bool withHeader)
    {
        const std::wstring text = BuildReport(rep, fmt, withHeader);
        const int n = ::WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), nullptr, 0,
                                            nullptr, nullptr);
        std::string utf8(static_cast<size_t>(n), '\0');
        ::WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), utf8.data(), n, nullptr,
                              nullptr);
        return std::string("\xEF\xBB\xBF") + utf8;
    }

    // A strict CSV reader: every field either plain or fully quoted.
    bool ParseCsv(const std::string& s, std::vector<std::vector<std::string>>& rows)
    {
        size_t i = 0;
        std::vector<std::string> row;
        std::string field;
        while (i < s.size())
        {
            if (s[i] == '"')
            {
                ++i;
                for (;;)
                {
                    if (i >= s.size())
                    {
                        return false;
                    }
                    if (s[i] == '"')
                    {
                        if (i + 1 < s.size() && s[i + 1] == '"')
                        {
                            field += '"';
                            i += 2;
                            continue;
                        }
                        ++i;
                        break;
                    }
                    field += s[i++];
                }
            }
            else
            {
                while (i < s.size() && s[i] != ',' && s[i] != '\r')
                {
                    if (s[i] == '"' || s[i] == '\n')
                    {
                        return false;
                    }
                    field += s[i++];
                }
            }
            row.push_back(field);
            field.clear();
            if (i < s.size() && s[i] == ',')
            {
                ++i;
                continue;
            }
            if (i + 1 < s.size() && s[i] == '\r' && s[i + 1] == '\n')
            {
                rows.push_back(row);
                row.clear();
                i += 2;
                continue;
            }
            return false;
        }
        return row.empty();
    }

    std::string Utf8(const std::wstring& w)
    {
        const int n = ::WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr,
                                            nullptr);
        std::string s(static_cast<size_t>(n), '\0');
        ::WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
        return s;
    }

    void TestExport()
    {
        const rews::test::TempDir tmp;
        CHECK(tmp.ok());
        Report rep;
        rep.headers = {L"#", L"Time", L"PID", L"Debug Print"};
        unsigned n = 0;
        for (const std::wstring& h : rews::exports::kHostile)
        {
            rep.rows.push_back({std::to_wstring(n), L"0.00000000", L"42", h});
            ++n;
        }
        rep.rows.push_back({L"99", L"1.5", L"7", L"café \U0001F600 中"});

        for (ExportFormat fmt : {ExportFormat::Tab, ExportFormat::Csv})
        {
            const std::wstring path = (tmp.path() / (fmt == ExportFormat::Csv ? L"out.csv" : L"out.log")).wstring();
            CHECK(SaveReport(path, rep.headers, rep.rows.size(), [&](size_t i) { return rep.rows[i]; }, fmt, true));
            const std::vector<unsigned char> got = rews::test::ReadAll(path);
            CHECK(std::string(got.begin(), got.end()) == OldWrite(rep, fmt, true));
        }

        // The CSV parses strictly and every cell comes back exactly, hostile ones included.
        const std::vector<unsigned char> csvBytes = rews::test::ReadAll(tmp.path() / L"out.csv");
        const std::string csv(csvBytes.begin() + 3, csvBytes.end());
        std::vector<std::vector<std::string>> parsed;
        CHECK(ParseCsv(csv, parsed));
        CHECK(parsed.size() == rep.rows.size() + 1);
        bool same = parsed.size() == rep.rows.size() + 1;
        for (size_t r = 0; same && r < rep.rows.size(); ++r)
        {
            same = parsed[r + 1].size() == 4 && parsed[r + 1][3] == Utf8(rep.rows[r][3]);
        }
        CHECK(same);
        // S-L9 stays by design (lead decision): formula starters pass through as text.
        CHECK(!rews::exports::CsvFormulaCells(csv).empty());

        // A large save streams in chunks and matches the whole-file writer.
        Report big;
        big.headers = rep.headers;
        for (int i = 0; i < 40000; ++i)
        {
            big.rows.push_back({std::to_wstring(i), L"0.1", L"3", std::wstring(static_cast<size_t>(i % 97), L'é') + L"\U0001F600"});
        }
        const std::wstring bigPath = (tmp.path() / L"big.log").wstring();
        CHECK(SaveReport(bigPath, big.headers, big.rows.size(), [&](size_t i) { return big.rows[i]; }, ExportFormat::Tab, true));
        const std::vector<unsigned char> bigGot = rews::test::ReadAll(bigPath);
        CHECK(std::string(bigGot.begin(), bigGot.end()) == OldWrite(big, ExportFormat::Tab, true));

        // A save that cannot reach its file says so (it used to return true regardless).
        CHECK(!SaveReport(tmp.path().wstring(), rep.headers, 0, [&](size_t i) { return rep.rows[i]; }, ExportFormat::Tab, true));
        const std::wstring locked = (tmp.path() / L"locked.log").wstring();
        const HANDLE hold = ::CreateFileW(locked.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
        CHECK(hold != INVALID_HANDLE_VALUE);
        CHECK(!SaveReport(locked, rep.headers, 0, [&](size_t i) { return rep.rows[i]; }, ExportFormat::Tab, true));
        ::CloseHandle(hold);
    }

    // ---- flood (perf lane only) --------------------------------------------
    constexpr UINT kWmLines = WM_APP + 1;

    struct FloodState
    {
        DbwinCapture capture;
        LineStore store;
        Filter filter;
        int depth = 0;
    };

    LRESULT CALLBACK FloodProc(HWND h, UINT msg, WPARAM w, LPARAM l)
    {
        auto* st = reinterpret_cast<FloodState*>(::GetWindowLongPtrW(h, GWLP_USERDATA));
        if (msg == kWmLines && st)
        {
            static_cast<void>(st->store.add(st->capture.take(), st->filter, st->depth));
            return 0;
        }
        return ::DefWindowProcW(h, msg, w, l);
    }

    // Returns the count of expected numbers missing from the saved file.
    long long FloodOnce(long long lines, int depth, const std::wstring& tag, unsigned long long& worstMs, bool& started)
    {
        FloodState st;
        st.depth = depth;
        st.filter.include = tag + L" *";
        WNDCLASSW wc{};
        wc.lpfnWndProc = FloodProc;
        wc.hInstance = ::GetModuleHandleW(nullptr);
        wc.lpszClassName = L"rewsDebugViewFlood";
        static_cast<void>(::RegisterClassW(&wc));
        const HWND wnd = ::CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
        if (!wnd)
        {
            started = false;
            return lines;
        }
        ::SetWindowLongPtrW(wnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&st));
        started = st.capture.start(wnd, kWmLines);
        if (!started)
        {
            ::DestroyWindow(wnd);
            return lines;
        }

        std::atomic<bool> done{false};
        std::atomic<unsigned long long> worst{0};
        std::string tagA;
        for (wchar_t c : tag)
        {
            tagA.push_back(static_cast<char>(c)); // the tag is ASCII
        }
        // The writer is a second copy of this exe, as real writers are other processes.
        std::wstring cmd = rews::test::QuoteArg(rews::test::SelfPath()) + L" --write " + std::to_wstring(lines) + L" " + tag;
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        if (!::CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
        {
            st.capture.stop();
            ::DestroyWindow(wnd);
            started = false;
            return lines;
        }
        const rews::UniqueHandle child(pi.hProcess);
        ::CloseHandle(pi.hThread);
        std::thread writer(
            [&]()
            {
                ::WaitForSingleObject(child.get(), INFINITE);
                done = true;
            });
        std::thread pinger(
            [&]()
            {
                while (!done)
                {
                    const ULONGLONG a = ::GetTickCount64();
                    DWORD_PTR res = 0;
                    ::SendMessageTimeoutW(wnd, WM_NULL, 0, 0, SMTO_NORMAL, 5000, &res);
                    const unsigned long long d = ::GetTickCount64() - a;
                    if (d > worst)
                    {
                        worst = d;
                    }
                    ::Sleep(20);
                }
            });

        const std::wstring lastLine = tag + L" " + std::to_wstring(lines - 1);
        MSG m{};
        const ULONGLONG deadline = ::GetTickCount64() + 600000;
        for (;;)
        {
            while (::PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE))
            {
                ::DispatchMessageW(&m);
            }
            // Done when the writer has exited and its last line is in the view.
            const bool lastIn = st.store.viewSize() > 0 && st.store.viewAt(st.store.viewSize() - 1).message == lastLine;
            if ((done && lastIn) || ::GetTickCount64() > deadline)
            {
                break;
            }
            ::MsgWaitForMultipleObjects(0, nullptr, FALSE, 50, QS_ALLINPUT);
        }
        writer.join();
        pinger.join();
        st.capture.stop();
        while (::PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE))
        {
            ::DispatchMessageW(&m);
        }
        static_cast<void>(st.store.add(st.capture.take(), st.filter, st.depth));
        worstMs = worst;

        const rews::test::TempDir tmp;
        const std::wstring path = (tmp.path() / L"flood.log").wstring();
        const std::vector<std::wstring> headers = {L"#", L"Debug Print"};
        const bool saved = SaveReport(
            path, headers, st.store.viewSize(),
            [&](size_t i) { return std::vector<std::wstring>{std::to_wstring(st.store.viewAt(i).seq), st.store.viewAt(i).message}; },
            ExportFormat::Tab, true);
        ::DestroyWindow(wnd);
        if (!saved)
        {
            return lines;
        }
        const std::vector<unsigned char> bytes = rews::test::ReadAll(path);
        const std::string text(bytes.begin(), bytes.end());
        // The history depth counts every captured line, other processes' debug
        // output in the session included, so only the slots left after those are
        // expected to hold this writer's newest lines.
        const long long foreign = static_cast<long long>(st.store.rowCount() - st.store.viewSize());
        const long long window = depth > 0 ? std::min<long long>(lines, depth - foreign) : lines;
        const long long first = lines - window;
        std::vector<bool> seen(static_cast<size_t>(lines), false);
        size_t pos = 0;
        const std::string needle = "\t" + tagA + " ";
        while ((pos = text.find(needle, pos)) != std::string::npos)
        {
            pos += needle.size();
            const long long v = std::strtoll(text.c_str() + pos, nullptr, 10);
            if (v >= 0 && v < lines)
            {
                seen[static_cast<size_t>(v)] = true;
            }
        }
        long long missing = 0;
        for (long long i = first; i < lines; ++i)
        {
            missing += seen[static_cast<size_t>(i)] ? 0 : 1;
        }
        return missing;
    }

    int RunFlood(long long lines)
    {
        const std::wstring tag = L"rewsflood" + std::to_wstring(::GetCurrentProcessId());
        unsigned long long worstAll = 0;
        unsigned long long worstDepth = 0;
        bool okAll = false;
        bool okDepth = false;
        const long long missAll = FloodOnce(lines, 0, tag + L"a", worstAll, okAll);
        const long long missDepth = FloodOnce(lines, 100000, tag + L"b", worstDepth, okDepth);
        std::printf("Flood.Started=%d\n", okAll && okDepth ? 1 : 0);
        std::printf("Flood.MissingLines=%lld\n", missAll);
        std::printf("Flood.MissingLinesDepth100k=%lld\n", missDepth);
        std::printf("Flood.WorstWmNullMs=%llu\n", worstAll > worstDepth ? worstAll : worstDepth);
        return okAll && okDepth ? 0 : 1;
    }
}

int wmain(int argc, wchar_t** argv)
{
    if (argc >= 4 && std::wcscmp(argv[1], L"--write") == 0)
    {
        const long long lines = _wtoi64(argv[2]);
        char buf[96];
        for (long long i = 0; i < lines; ++i)
        {
            sprintf_s(buf, "%ls %lld", argv[3], i);
            ::OutputDebugStringA(buf);
        }
        return 0;
    }
    if (argc >= 2 && std::wcscmp(argv[1], L"--flood") == 0)
    {
        return RunFlood(argc >= 3 ? _wtoi64(argv[2]) : 1000000);
    }
    TestFilterEquivalence();
    TestLineStore();
    TestExport();
    return rews::test::Report("DebugViewTests");
}
