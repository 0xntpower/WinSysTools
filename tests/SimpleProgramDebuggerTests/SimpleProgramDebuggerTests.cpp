// SimpleProgramDebuggerTests -- the debug loop, the report builders, the launch
// command and the config of SimpleProgramDebugger (T-H5, T-M9, N-M7, S-M5,
// S-L17, Q-M13, S-L10, Q-M16).
//
// The debug loop runs for real: Debugger debugs a child copy of this exe in
// debuggee mode (debug strings, a handled exception, a DLL load, exit code 7),
// a WOW64 process (SysWOW64\rundll32.exe with no arguments, which exits at
// once), and a flood of 20,000 debug strings. The exe has the Windows subsystem,
// so a debuggee copy gets no console and shows nothing.
//
// Modes:
//   (none)                      the checks
//   --debuggee                  the debuggee described above, exit code 7
//   --flood <n>                 n debug strings, exit code 0
//   --drive <exe> [args]        start SimpleProgramDebugger with args, wait for
//                               the session to end, print every list row tab
//                               separated, close it with WM_CLOSE
#include <windows.h>
#include <commctrl.h>
#include <algorithm>
#include <cstdio>
#include <cwctype>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>
#include "check.h"
#include "TempDir.h"
#include "ExportChecks.h"
#include "SimpleProgramDebugger/Debugger.h"
#include "SimpleProgramDebugger/Export.h"
#include "SimpleProgramDebugger/Config.h"
#include "SimpleProgramDebugger/resource.h"

namespace
{
    namespace fs = std::filesystem;
    using rews::test::SelfPath;

    constexpr DWORD kExceptionCode = 0xE0001234;
    constexpr int kDebuggeeExit = 7;
    constexpr int kPlantedExit = 99;
    constexpr int kFloodCount = 20000;
    constexpr ULONGLONG kSessionTimeoutMs = 60000;

    // ---- debuggee modes ---------------------------------------------------------
    volatile bool g_caught = false;

    void RaiseHandled()
    {
        __try
        {
            ::RaiseException(kExceptionCode, 0, 0, nullptr);
        }
        __except (GetExceptionCode() == kExceptionCode ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH)
        {
            g_caught = true;
        }
    }

    int Debuggee()
    {
        ::OutputDebugStringW(L"rews-spd wide");
        ::OutputDebugStringA("rews-spd ansi");
        RaiseHandled();
        if (HMODULE h = ::LoadLibraryExW(L"hid.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32))
        {
            ::FreeLibrary(h);
        }
        return kDebuggeeExit;
    }

    int Flood(int n)
    {
        for (int i = 0; i < n; ++i)
        {
            ::OutputDebugStringW(L"rews-spd flood");
        }
        return 0;
    }

    // ---- an in-process session -------------------------------------------------
    struct Session
    {
        std::vector<DbgRow> rows;
        int wakes = 0;
        int drains = 0;
        bool ended = false;
        DWORD error = 0;
        ULONGLONG ms = 0;
    };

    // Drains like the frame does: at most once per 100 ms.
    Session RunSession(const std::wstring& path, const std::wstring& params)
    {
        Session s;
        HWND hwnd = ::CreateWindowExW(0, L"STATIC", nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
        if (!hwnd)
        {
            return s;
        }
        {
            rews::PostBatch<DbgRow> batch(hwnd, WM_SPD_EVENT);
            Debugger d;
            LaunchSpec spec;
            spec.path = path;
            spec.params = params;
            const ULONGLONG t0 = ::GetTickCount64();
            d.start(spec, hwnd, &batch);
            while (!s.ended && ::GetTickCount64() - t0 < kSessionTimeoutMs)
            {
                MSG m{};
                while (::PeekMessageW(&m, hwnd, 0, 0, PM_REMOVE))
                {
                    if (m.message == WM_SPD_EVENT)
                    {
                        ++s.wakes;
                    }
                    else if (m.message == WM_SPD_STATUS && m.wParam == static_cast<WPARAM>(SpdStatus::SPD_ENDED))
                    {
                        s.ended = true;
                    }
                    else if (m.message == WM_SPD_STATUS && m.wParam == static_cast<WPARAM>(SpdStatus::SPD_ERROR))
                    {
                        s.error = static_cast<DWORD>(m.lParam);
                        s.ended = true;
                    }
                }
                ::Sleep(100);
                std::vector<DbgRow> b = batch.TakeAll();
                s.drains += b.empty() ? 0 : 1;
                for (DbgRow& r : b)
                {
                    s.rows.push_back(std::move(r));
                }
            }
            d.stop();
            for (DbgRow& r : batch.TakeAll())
            {
                s.rows.push_back(std::move(r));
            }
            s.ms = ::GetTickCount64() - t0;
        }
        ::DestroyWindow(hwnd);
        return s;
    }

    bool EndsWithI(const std::wstring& s, std::wstring_view tail)
    {
        return s.size() >= tail.size() && _wcsicmp(s.c_str() + (s.size() - tail.size()), std::wstring(tail).c_str()) == 0;
    }

    size_t CountRows(const Session& s, const wchar_t* type, std::wstring_view info)
    {
        return static_cast<size_t>(std::count_if(s.rows.begin(), s.rows.end(), [&](const DbgRow& r) {
            return r.cells[1] == type && (info.empty() || r.cells[5] == info);
        }));
    }

    void TestSessions()
    {
        // A native x64 debuggee: this exe.
        const Session s = RunSession(SelfPath(), L"--debuggee");
        CHECK(s.ended && s.error == 0);
        CHECK(!s.rows.empty() && s.rows.front().cells[1] == L"Create Process");
        // The original continues a debug-string event with DBG_EXCEPTION_NOT_HANDLED,
        // so OutputDebugString falls back through its other paths and a wide string
        // is listed three times and an ANSI one twice on this Windows. The rebuild
        // does the same (integration.ps1 compares the counts with the original).
        CHECK(CountRows(s, L"Debug String", L"rews-spd wide") >= 1);
        CHECK(CountRows(s, L"Debug String", L"rews-spd ansi") >= 1);
        CHECK(CountRows(s, L"Exception", L"Exception Code: 0xe0001234") == 1);
        CHECK(CountRows(s, L"Exit Process", L"Exit Code: 0x00000007") == 1);
        const auto hid = std::find_if(s.rows.begin(), s.rows.end(), [](const DbgRow& r) {
            return r.cells[1] == L"Load DLL" && EndsWithI(r.cells[4], L"\\hid.dll");
        });
        CHECK(hid != s.rows.end());
        CHECK(hid != s.rows.end() && hid->cells[3].find(L'`') != std::wstring::npos);
        const auto unload = std::find_if(s.rows.begin(), s.rows.end(), [](const DbgRow& r) {
            return r.cells[1] == L"Unload Dll" && EndsWithI(r.cells[4], L"\\hid.dll");
        });
        CHECK(unload != s.rows.end());
        NOTE("native session: %zu rows, %d wake-ups, %llu ms", s.rows.size(), s.wakes, s.ms);
        if (::GetEnvironmentVariableW(L"REWS_SPD_DUMP", nullptr, 0) != 0)
        {
            for (const DbgRow& r : s.rows)
            {
                NOTE("[%ls] [%ls] [%ls] [%ls]", r.cells[1].c_str(), r.cells[3].c_str(), r.cells[4].c_str(), r.cells[5].c_str());
            }
        }

        // A WOW64 debuggee. The original logs the WOW64 initial breakpoint as an
        // exception and prints 32-bit addresses as 0x%8.8x (Q-M16, sub_1400024CC).
        const Session w = RunSession(L"C:\\Windows\\SysWOW64\\rundll32.exe", L"");
        CHECK(w.ended && w.error == 0);
        CHECK(CountRows(w, L"Exception", L"Exception Code: 0x4000001f, Parameters: , 0x00000000") == 1);
        CHECK(CountRows(w, L"Exit Process", L"Exit Code: 0x00000000") == 1);
        const bool shortForm = std::all_of(w.rows.begin(), w.rows.end(), [](const DbgRow& r) {
            return r.cells[3].empty() || (r.cells[3].rfind(L"0x", 0) == 0 && r.cells[3].size() == 10);
        });
        CHECK(shortForm);
        NOTE("wow64 session: %zu rows", w.rows.size());

        // A flood. One wake-up per batch, so the window sees a few dozen messages
        // for 20,000 events instead of one each (N-M7).
        const Session f = RunSession(SelfPath(), L"--flood 20000");
        CHECK(f.ended && f.error == 0);
        CHECK(CountRows(f, L"Debug String", L"rews-spd flood") >= kFloodCount);
        CHECK(f.wakes <= f.drains + 1);
        CHECK(f.wakes * 50 < kFloodCount);
        NOTE("flood: %zu rows, %d wake-ups, %d drains, %llu ms", f.rows.size(), f.wakes, f.drains, f.ms);

        // A path that cannot start reports the error.
        const Session e = RunSession(L"C:\\rews-missing\\none.exe", L"");
        CHECK(e.error == ERROR_PATH_NOT_FOUND || e.error == ERROR_FILE_NOT_FOUND);
    }

    // ---- launch command (S-M5, S-L17) ------------------------------------------------
    void TestLaunchCommand()
    {
        LaunchCommand c = BuildLaunchCommand(L"C:\\Program Files\\x y\\t.exe", L"");
        CHECK(c.commandLine == L"\"C:\\Program Files\\x y\\t.exe\"");
        CHECK(c.application == L"C:\\Program Files\\x y\\t.exe");
        c = BuildLaunchCommand(L"C:\\a\\t.exe", L"-p \"q r\"");
        CHECK(c.commandLine == L"\"C:\\a\\t.exe\" -p \"q r\"");
        c = BuildLaunchCommand(L"notepad.exe", L"");
        CHECK(c.commandLine == L"\"notepad.exe\"");
        CHECK(c.application.empty());
        wchar_t root[MAX_PATH] = {};
        CHECK(::GetEnvironmentVariableW(L"SystemRoot", root, MAX_PATH) > 0);
        c = BuildLaunchCommand(L"%SystemRoot%\\x.exe", L"");
        CHECK(c.application == std::wstring(root) + L"\\x.exe");
        // An expansion that does not fit the 1024-character buffer is not used.
        CHECK(::SetEnvironmentVariableW(L"REWS_SPD_LONG", std::wstring(2000, L'a').c_str()));
        c = BuildLaunchCommand(L"%REWS_SPD_LONG%\\x.exe", L"");
        CHECK(c.application == L"%REWS_SPD_LONG%\\x.exe");
    }

    // ---- exports (T-H5, Q-M13, S-L10) -------------------------------------------------
    DbgRow Row(const std::wstring& a, const std::wstring& b, const std::wstring& c, const std::wstring& d,
               const std::wstring& e, const std::wstring& f)
    {
        DbgRow r;
        r.cells = {a, b, c, d, e, f};
        return r;
    }

    std::string Narrow(std::wstring_view w)
    {
        return std::string(reinterpret_cast<const char*>(w.data()), w.size() * sizeof(wchar_t));
    }

    void TestExports(const fs::path& dir)
    {
        const std::vector<int> cols(std::begin(kDefaultOrder), std::end(kDefaultOrder));
        const std::vector<DbgRow> one{Row(L"00:00:01.000", L"Debug String", L"42", L"", L"", L"hello")};
        ExportOptions opt;

        // The row layouts the original writes (analysis\SimpleProgramDebugger.md).
        const std::wstring rule(50, L'=');
        CHECK(BuildReport(one, cols, ExportFormat::Text, opt) ==
              rule + L"\r\nEvent Time        : 00:00:01.000\r\nEvent Type        : Debug String\r\n"
                     L"Thread ID         : 42\r\nMemory Address    : \r\nFilename          : \r\n"
                     L"More Information  : hello\r\n" + rule + L"\r\n\r\n");
        CHECK(BuildReport(one, cols, ExportFormat::Tab, opt) ==
              L"Event Time\tEvent Type\tThread ID\tMemory Address\tFilename\tMore Information\t\r\n"
              L"00:00:01.000\tDebug String\t42\t\t\thello\t\r\n");
        CHECK(BuildReport(one, cols, ExportFormat::Csv, opt) ==
              L"Event Time,Event Type,Thread ID,Memory Address,Filename,More Information\r\n"
              L"00:00:01.000,Debug String,42,,,hello\r\n");
        CHECK(BuildReport(one, cols, ExportFormat::Xml, opt) ==
              L"<?xml version=\"1.0\" ?>\r\n<debug_events_list>\r\n<item>\r\n<event_time>00:00:01.000</event_time>\r\n"
              L"<event_type>Debug String</event_type>\r\n<thread_id>42</thread_id>\r\n<memory_address></memory_address>\r\n"
              L"<filename></filename>\r\n<more_information>hello</more_information>\r\n</item>\r\n</debug_events_list>\r\n");
        CHECK(BuildReport({}, cols, ExportFormat::Tabular, opt).empty());

        // Hostile cells, one per sentinel, in every column.
        std::vector<DbgRow> hostile;
        for (const std::wstring& h : rews::exports::kHostile)
        {
            hostile.push_back(Row(h, h, h, h, h, h));
        }
        for (ExportFormat fmt : {ExportFormat::HtmlHorizontal, ExportFormat::HtmlVertical, ExportFormat::Xml})
        {
            CHECK(!rews::exports::HasRawMarkup(BuildReport(hostile, cols, fmt, opt)));
        }
        const std::wstring xml = BuildReport(hostile, cols, ExportFormat::Xml, opt);
        CHECK(xml.find(L'\x0001') == std::wstring::npos && xml.find(L'\x001F') == std::wstring::npos);
        const fs::path xmlFile = dir / L"hostile.xml";
        CHECK(WriteReport(xmlFile.wstring(), hostile, cols, ExportFormat::Xml, opt));
        const std::vector<unsigned char> bytes = rews::test::ReadAll(xmlFile);
        std::wstring why;
        CHECK(rews::exports::XmlParsesStrictly(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()), &why));
        CHECK(bytes.size() >= 2 && bytes[0] == 0xFF && bytes[1] == 0xFE);
        CHECK(std::string_view(reinterpret_cast<const char*>(bytes.data()) + 2, bytes.size() - 2) == Narrow(xml));
        // The CSV keeps the original's cells, formula starters included (S-L9, by design).
        const std::wstring csv = BuildReport(hostile, cols, ExportFormat::Csv, opt);
        CHECK(csv.find(L"\"line1\r\nline2\"") != std::wstring::npos);
        CHECK(csv.find(L"\"\"\"quoted\"\"\"") != std::wstring::npos);

        // Every write is checked (Q-M13).
        CHECK(!WriteReport((dir / L"missing" / L"x.txt").wstring(), one, cols, ExportFormat::Text, opt));
        const fs::path ro = dir / L"ro.txt";
        CHECK(rews::test::WriteAll(ro, std::string_view("x")));
        HANDLE h = ::CreateFileW(ro.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        CHECK(h != INVALID_HANDLE_VALUE);
        if (h != INVALID_HANDLE_VALUE)
        {
            CHECK(!WriteReportTo(h, one, cols, ExportFormat::Csv, opt));
            CHECK(!WriteReportTo(h, one, cols, ExportFormat::Text, opt));
            ::CloseHandle(h);
        }
    }

    // ---- config (T-M9) ---------------------------------------------------------------
    void TestConfig(const fs::path& dir)
    {
        const Config fresh;
        CHECK(!fresh.scrollDownOnNewLine && fresh.saveFilterIndex == 0 && fresh.showInfoTip && fresh.addExportHeaderLine);

        const fs::path fixture = rews::test::FixturePath(L"cfg\\SimpleProgramDebugger_original.cfg");
        const std::vector<unsigned char> original = rews::test::ReadAll(fixture);
        CHECK(!original.empty());
        Config c;
        c.path = fixture.wstring();
        c.load();
        CHECK(c.markOddEvenRows && c.showGridLines && !c.showInfoTip && c.scrollDownOnNewLine && c.sortOnEveryUpdate);
        CHECK(!c.addExportHeaderLine && c.saveFilterIndex == 6);
        CHECK(c.newProcessPath == L"C:\\rews-fixture\\target.exe");
        CHECK(c.newProcessParams == L"-x \"a b\"");
        CHECK(c.newProcessStartFolder == L"C:\\rews-fixture");
        CHECK(c.sorted && !c.sortAscending && c.sortColumn == 1);
        CHECK((c.visibleColumns == std::vector<int>{5, 0, 1, 2, 3, 4}));
        CHECK((c.columnWidths == std::vector<int>{200, 120, 120, 100, 100, 200}));
        CHECK(c.havePlacement);
        c.path = (dir / L"roundtrip.cfg").wstring();
        c.save();
        CHECK(rews::test::ReadAll(dir / L"roundtrip.cfg") == original);

        // A value that starts and ends with quotes survives a save and a load.
        Config q;
        q.path = (dir / L"quotes.cfg").wstring();
        q.newProcessPath = L"\"C:\\a b\\t.exe\"";
        q.newProcessParams = L"\"x\"";
        q.save();
        Config back;
        back.path = q.path;
        back.load();
        CHECK(back.newProcessPath == q.newProcessPath);
        CHECK(back.newProcessParams == q.newProcessParams);
    }

    // ---- GUI driver for integration.ps1 ---------------------------------------------
    struct FindFrame
    {
        DWORD pid;
        HWND frame;
    };

    BOOL CALLBACK FindTop(HWND h, LPARAM lp)
    {
        auto* f = reinterpret_cast<FindFrame*>(lp);
        DWORD pid = 0;
        ::GetWindowThreadProcessId(h, &pid);
        wchar_t cls[64] = {};
        ::GetClassNameW(h, cls, 64);
        if (pid == f->pid && wcscmp(cls, L"SimpleProgramDebugger") == 0)
        {
            f->frame = h;
        }
        return TRUE;
    }

    std::wstring ItemText(HANDLE proc, HWND lv, BYTE* remote, int row, int col)
    {
        constexpr int kChars = 2048;
        LVITEMW it{};
        it.iSubItem = col;
        it.pszText = reinterpret_cast<LPWSTR>(remote + sizeof(LVITEMW));
        it.cchTextMax = kChars;
        if (!::WriteProcessMemory(proc, remote, &it, sizeof(it), nullptr))
        {
            return {};
        }
        ::SendMessageTimeoutW(lv, LVM_GETITEMTEXTW, static_cast<WPARAM>(row), reinterpret_cast<LPARAM>(remote),
                              SMTO_ABORTIFHUNG, 2000, nullptr);
        std::wstring text(kChars, L'\0');
        if (!::ReadProcessMemory(proc, remote + sizeof(LVITEMW), text.data(), (kChars - 1) * sizeof(wchar_t), nullptr))
        {
            return {};
        }
        text.resize(wcslen(text.c_str()));
        return text;
    }

    int Drive(int argc, wchar_t** argv)
    {
        std::wstring cmd = rews::test::QuoteArg(argv[2]);
        for (int i = 3; i < argc; ++i)
        {
            cmd += L" " + rews::test::QuoteArg(argv[i]);
        }
        const std::wstring dir = fs::path(argv[2]).parent_path().wstring();
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        if (!::CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, dir.c_str(), &si, &pi))
        {
            std::printf("start failed %lu\n", ::GetLastError());
            return 2;
        }
        const rews::test::UniqueHandle process(pi.hProcess);
        const rews::test::UniqueHandle thread(pi.hThread);
        FindFrame f{pi.dwProcessId, nullptr};
        for (int t = 0; t < 300 && !f.frame; ++t)
        {
            ::Sleep(100);
            ::EnumWindows(FindTop, reinterpret_cast<LPARAM>(&f));
        }
        int result = 1;
        if (f.frame)
        {
            const HWND lv = ::FindWindowExW(f.frame, nullptr, WC_LISTVIEWW, nullptr);
            // Done when the title is back to the bare name and the row count held
            // for a second, or after the session timeout.
            int stable = 0;
            LRESULT last = -1;
            for (ULONGLONG t0 = ::GetTickCount64(); stable < 10 && ::GetTickCount64() - t0 < kSessionTimeoutMs;)
            {
                ::Sleep(100);
                wchar_t title[128] = {};
                ::GetWindowTextW(f.frame, title, 128);
                const LRESULT n = ::SendMessageW(lv, LVM_GETITEMCOUNT, 0, 0);
                stable = (wcscmp(title, L"SimpleProgramDebugger") == 0 && n > 0 && n == last) ? stable + 1 : 0;
                last = n;
            }
            HWND hdr = reinterpret_cast<HWND>(::SendMessageW(lv, LVM_GETHEADER, 0, 0));
            const int cols = static_cast<int>(::SendMessageW(hdr, HDM_GETITEMCOUNT, 0, 0));
            const int rows = static_cast<int>(::SendMessageW(lv, LVM_GETITEMCOUNT, 0, 0));
            BYTE* remote = static_cast<BYTE*>(::VirtualAllocEx(process.get(), nullptr, 8192, MEM_COMMIT, PAGE_READWRITE));
            if (remote)
            {
                std::printf("rows=%d cols=%d\n", rows, cols);
                for (int r = 0; r < rows; ++r)
                {
                    std::wstring line;
                    for (int c = 0; c < cols; ++c)
                    {
                        line += (c ? L"\t" : L"") + ItemText(process.get(), lv, remote, r, c);
                    }
                    std::printf("%ls\n", line.c_str());
                }
                ::VirtualFreeEx(process.get(), remote, 0, MEM_RELEASE);
                result = 0;
            }
            ::PostMessageW(f.frame, WM_CLOSE, 0, 0);
        }
        if (::WaitForSingleObject(process.get(), 10000) != WAIT_OBJECT_0)
        {
            ::TerminateProcess(process.get(), 1);
            result = 1;
        }
        std::fflush(stdout);
        return result;
    }
}

int wmain(int argc, wchar_t** argv)
{
    // Copies named for integration.ps1: spd-debuggee.exe is the debuggee whatever
    // its arguments, debug.exe is the file planted beside a folder named "debug ee".
    const std::wstring self = fs::path(SelfPath()).filename().wstring();
    if (_wcsicmp(self.c_str(), L"spd-debuggee.exe") == 0)
    {
        return Debuggee();
    }
    if (_wcsicmp(self.c_str(), L"debug.exe") == 0)
    {
        return kPlantedExit;
    }
    if (argc >= 2 && wcscmp(argv[1], L"--debuggee") == 0)
    {
        return Debuggee();
    }
    if (argc >= 3 && wcscmp(argv[1], L"--flood") == 0)
    {
        return Flood(_wtoi(argv[2]));
    }
    if (argc >= 3 && wcscmp(argv[1], L"--drive") == 0)
    {
        return Drive(argc, argv);
    }

    TestLaunchCommand();
    rews::test::TempDir tmp;
    CHECK(tmp.ok());
    if (tmp.ok())
    {
        TestExports(tmp.path());
        TestConfig(tmp.path());
    }
    TestSessions();
    return rews::test::Report("SimpleProgramDebuggerTests");
}
