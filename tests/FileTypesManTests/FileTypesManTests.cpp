// FileTypesManTests -- the HKCR reader, the registry wrapper, the association
// writes and the report builders of FileTypesMan.
//
// Every write goes to a key this test creates under HKCU\Software\rews-g5-ftm-<pid>
// and deletes again, never to HKEY_CLASSES_ROOT. The exe has the Windows subsystem
// so that its batch mode, which integration.ps1 runs elevated through the
// launcher (the tool requires administrator rights), opens no console.
//
// Modes:
//   (none)                   the checks
//   --batch <list> <log>     run each line of list on a private desktop and log
//                            the result. A line is
//                              run|<timeout s>|<work folder>|<command line>
//                              measure|<exe>|<work folder>[|<settle ms>[|<args>]]
//                            measure starts the tool (with /nosaveload, or with
//                            args, "-" for none), waits for both list panes,
//                            logs the gap between them (the splitter bar) and the
//                            row count of the upper pane, then ends the tool, so
//                            it never saves a config.
#include <windows.h>
#include <commctrl.h>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include <sddl.h>
#include "check.h"
#include "TempDir.h"
#include "ExportChecks.h"
#include "FileTypesMan/RegKey.h"
#include "FileTypesMan/FileType.h"
#include "FileTypesMan/Export.h"
#include "FileTypesMan/Columns.h"

namespace
{
    namespace fs = std::filesystem;
    using rews::test::UniqueHandle;

    constexpr wchar_t kDesktop[] = L"rews-g5-ftm-batch";
    constexpr DWORD kFrameWaitMs = 30000;
    constexpr DWORD kScanSettleMs = 8000;

    std::vector<std::wstring> Split(const std::wstring& s, wchar_t sep, size_t maxParts)
    {
        std::vector<std::wstring> parts;
        size_t start = 0;
        while (parts.size() + 1 < maxParts)
        {
            const size_t p = s.find(sep, start);
            if (p == std::wstring::npos)
            {
                break;
            }
            parts.push_back(s.substr(start, p - start));
            start = p + 1;
        }
        parts.push_back(s.substr(start));
        return parts;
    }

    struct Found
    {
        DWORD pid;
        HWND frame;
    };

    BOOL CALLBACK FindFrame(HWND h, LPARAM lp)
    {
        auto* f = reinterpret_cast<Found*>(lp);
        DWORD pid = 0;
        ::GetWindowThreadProcessId(h, &pid);
        wchar_t cls[64] = {};
        ::GetClassNameW(h, cls, 64);
        if (pid == f->pid && wcscmp(cls, L"#32770") != 0 && ::FindWindowExW(h, nullptr, nullptr, nullptr) != nullptr)
        {
            f->frame = h;
        }
        return TRUE;
    }

    BOOL CALLBACK CollectLists(HWND h, LPARAM lp)
    {
        wchar_t cls[64] = {};
        ::GetClassNameW(h, cls, 64);
        if (wcscmp(cls, WC_LISTVIEWW) == 0)
        {
            reinterpret_cast<std::vector<HWND>*>(lp)->push_back(h);
        }
        return TRUE;
    }

    // The toolbar's height and the colour of its empty area, a few pixels in
    // from the right edge at mid height, captured with PrintWindow.
    struct ToolbarProbe
    {
        int height = -1;
        std::string rgb = "none";
    };

    ToolbarProbe ProbeToolbar(HWND frame)
    {
        ToolbarProbe out;
        const HWND tb = ::FindWindowExW(frame, nullptr, TOOLBARCLASSNAMEW, nullptr);
        RECT r{};
        if (tb == nullptr || !::GetWindowRect(tb, &r))
        {
            return out;
        }
        const int w = r.right - r.left;
        const int h = r.bottom - r.top;
        out.height = h;
        if (w <= 10 || h <= 0)
        {
            return out;
        }
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
        bi.bmiHeader.biWidth = w;
        bi.bmiHeader.biHeight = -h;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        void* bits = nullptr;
        const HDC dc = ::CreateCompatibleDC(nullptr);
        const HBITMAP bmp = dc ? ::CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0) : nullptr;
        if (bmp != nullptr)
        {
            const HGDIOBJ old = ::SelectObject(dc, bmp);
            if (::PrintWindow(tb, dc, 0))
            {
                const COLORREF c = ::GetPixel(dc, w - 5, h / 2);
                out.rgb = std::to_string(GetRValue(c)) + "," + std::to_string(GetGValue(c)) + "," +
                          std::to_string(GetBValue(c));
            }
            ::SelectObject(dc, old);
            ::DeleteObject(bmp);
        }
        if (dc != nullptr)
        {
            ::DeleteDC(dc);
        }
        return out;
    }

    bool Start(const std::wstring& cmd, const std::wstring& cwd, PROCESS_INFORMATION& pi)
    {
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        si.lpDesktop = const_cast<LPWSTR>(kDesktop);
        std::wstring line = cmd;
        return ::CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                                cwd.empty() ? nullptr : cwd.c_str(), &si, &pi) != FALSE;
    }

    std::string Narrow(const std::wstring& w)
    {
        const int n = ::WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
        std::string s(static_cast<size_t>(n > 0 ? n : 0), '\0');
        if (n > 0)
        {
            ::WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
        }
        return s;
    }

    int Batch(const wchar_t* listPath, const wchar_t* logPath)
    {
        std::ifstream in(fs::path(listPath), std::ios::binary);
        std::ofstream log(fs::path(logPath), std::ios::binary | std::ios::trunc);
        if (!in || !log)
        {
            return 2;
        }
        const UniqueHandle desk(reinterpret_cast<HANDLE>(::CreateDesktopW(kDesktop, nullptr, nullptr, 0, GENERIC_ALL, nullptr)));
        if (!desk)
        {
            log << "desktop failed " << ::GetLastError() << "\r\n";
            return 2;
        }
        // On the private desktop too, so PrintWindow reaches the tools' windows.
        if (!::SetThreadDesktop(reinterpret_cast<HDESK>(desk.get())))
        {
            log << "setthreaddesktop failed " << ::GetLastError() << "\r\n";
        }
        std::string raw((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        std::wstring text(raw.size(), L'\0');
        text.resize(static_cast<size_t>(::MultiByteToWideChar(CP_UTF8, 0, raw.data(), static_cast<int>(raw.size()),
                                                              text.data(), static_cast<int>(text.size()))));
        std::wistringstream lines(text);
        std::wstring line;
        while (std::getline(lines, line))
        {
            if (!line.empty() && line.back() == L'\r')
            {
                line.pop_back();
            }
            if (line.empty())
            {
                continue;
            }
            if (line.rfind(L"run|", 0) == 0)
            {
                const auto p = Split(line, L'|', 4);
                if (p.size() < 4)
                {
                    continue;
                }
                PROCESS_INFORMATION pi{};
                if (!Start(p[3], p[2], pi))
                {
                    log << "start-failed " << ::GetLastError() << " " << Narrow(p[3]) << "\r\n";
                    continue;
                }
                const UniqueHandle proc(pi.hProcess);
                const UniqueHandle thread(pi.hThread);
                const DWORD wait = static_cast<DWORD>(_wtoi(p[1].c_str())) * 1000;
                DWORD code = 0;
                if (::WaitForSingleObject(proc.get(), wait) != WAIT_OBJECT_0)
                {
                    ::TerminateProcess(proc.get(), 258);
                    log << "timeout " << Narrow(p[3]) << "\r\n";
                    continue;
                }
                ::GetExitCodeProcess(proc.get(), &code);
                log << "exit=" << code << " " << Narrow(p[3]) << "\r\n";
            }
            else if (line.rfind(L"measure|", 0) == 0)
            {
                const auto p = Split(line, L'|', 5);
                if (p.size() < 3)
                {
                    continue;
                }
                const DWORD settle = p.size() > 3 ? static_cast<DWORD>(_wtoi(p[3].c_str())) : kScanSettleMs;
                // The tool's arguments, /nosaveload unless a fifth field says
                // otherwise. "-" starts it with none, so a work folder without a
                // .cfg is the cleared config.
                std::wstring toolArgs = L" /nosaveload";
                if (p.size() > 4)
                {
                    toolArgs = p[4] == L"-" ? std::wstring() : L" " + p[4];
                }
                PROCESS_INFORMATION pi{};
                if (!Start(rews::test::QuoteArg(p[1]) + toolArgs, p[2], pi))
                {
                    log << "start-failed " << ::GetLastError() << " " << Narrow(p[1]) << "\r\n";
                    continue;
                }
                const UniqueHandle proc(pi.hProcess);
                const UniqueHandle thread(pi.hThread);
                Found f{pi.dwProcessId, nullptr};
                std::vector<HWND> lists;
                for (DWORD t = 0; t < kFrameWaitMs && lists.size() < 2; t += 200)
                {
                    ::Sleep(200);
                    f.frame = nullptr;
                    ::EnumDesktopWindows(reinterpret_cast<HDESK>(desk.get()), FindFrame, reinterpret_cast<LPARAM>(&f));
                    lists.clear();
                    if (f.frame)
                    {
                        ::EnumChildWindows(f.frame, CollectLists, reinterpret_cast<LPARAM>(&lists));
                    }
                }
                if (lists.size() >= 2 && f.frame)
                {
                    ::Sleep(settle);
                    RECT a{};
                    RECT b{};
                    ::GetWindowRect(lists[0], &a);
                    ::GetWindowRect(lists[1], &b);
                    const RECT& upper = a.top <= b.top ? a : b;
                    const RECT& lower = a.top <= b.top ? b : a;
                    const HWND top = a.top <= b.top ? lists[0] : lists[1];
                    RECT frame{};
                    ::GetWindowRect(f.frame, &frame);
                    RECT client{};
                    ::GetClientRect(f.frame, &client);
                    POINT origin{0, 0};
                    ::ClientToScreen(f.frame, &origin);
                    const LRESULT rows = ::SendMessageW(top, LVM_GETITEMCOUNT, 0, 0);
                    const ToolbarProbe tb = ProbeToolbar(f.frame);
                    log << "measure toolbarH=" << tb.height << " toolbarRGB=" << tb.rgb << " gap=" << (lower.top - upper.bottom) << " upperH=" << (upper.bottom - upper.top)
                        << " lowerH=" << (lower.bottom - lower.top) << " frameW=" << (frame.right - frame.left)
                        << " frameH=" << (frame.bottom - frame.top) << " rows=" << rows
                        << " upperTop=" << (upper.top - origin.y) << " lowerBottom=" << (lower.bottom - origin.y)
                        << " clientH=" << client.bottom << " " << Narrow(p[1]) << "\r\n";
                }
                else
                {
                    log << "measure-no-window " << Narrow(p[1]) << "\r\n";
                }
                ::TerminateProcess(proc.get(), 0);
                ::WaitForSingleObject(proc.get(), 5000);
            }
            log.flush();
        }
        log << "done\r\n";
        return 0;
    }
}

namespace
{
    // ---- the registry wrapper (N-L6) ---------------------------------------------------
    // The sized two-call read the wrapper did before, as the oracle.
    std::optional<std::wstring> OldQueryString(HKEY key, const wchar_t* name)
    {
        DWORD type = 0, bytes = 0;
        if (::RegQueryValueExW(key, name, nullptr, &type, nullptr, &bytes) != ERROR_SUCCESS ||
            (type != REG_SZ && type != REG_EXPAND_SZ))
        {
            return std::nullopt;
        }
        std::wstring buf(bytes / sizeof(wchar_t) + 1, L'\0');
        DWORD cb = static_cast<DWORD>(buf.size() * sizeof(wchar_t));
        if (::RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<LPBYTE>(buf.data()), &cb) != ERROR_SUCCESS)
        {
            return std::nullopt;
        }
        buf.resize(wcslen(buf.c_str()));
        return buf;
    }

    void SetRaw(HKEY key, const wchar_t* name, DWORD type, const void* data, DWORD bytes)
    {
        CHECK(::RegSetValueExW(key, name, 0, type, static_cast<const BYTE*>(data), bytes) == ERROR_SUCCESS);
    }

    void TestRegKey(HKEY root)
    {
        const std::wstring s300(300, L'x');
        const std::wstring s600(600, L'y');
        const wchar_t odd[] = L"odd";
        const wchar_t unterminated[3] = {L'a', L'b', L'c'};
        const wchar_t embedded[] = L"left\0right";
        const DWORD dword = 7;
        SetRaw(root, L"short", REG_SZ, L"hello", 12);
        SetRaw(root, L"s300", REG_SZ, s300.c_str(), static_cast<DWORD>((s300.size() + 1) * 2));
        SetRaw(root, L"s600", REG_EXPAND_SZ, s600.c_str(), static_cast<DWORD>((s600.size() + 1) * 2));
        SetRaw(root, L"odd", REG_SZ, odd, 5);
        SetRaw(root, L"unterminated", REG_SZ, unterminated, sizeof(unterminated));
        SetRaw(root, L"embedded", REG_SZ, embedded, sizeof(embedded));
        SetRaw(root, L"expand", REG_EXPAND_SZ, L"%SystemRoot%\\x", 30);
        SetRaw(root, L"dword", REG_DWORD, &dword, sizeof(dword));
        SetRaw(root, nullptr, REG_SZ, L"default", 16);
        SetRaw(root, L"empty", REG_SZ, L"", 2);
        RegKey k;
        CHECK(k.open(HKEY_CURRENT_USER, L"Software\\rews-g5-ftm-" + std::to_wstring(::GetCurrentProcessId())));
        for (const wchar_t* name : {L"short", L"s300", L"s600", L"odd", L"unterminated", L"embedded", L"expand", L"dword",
                                    L"empty", L"missing"})
        {
            if (k.queryString(name) != OldQueryString(root, name))
            {
                NOTE("queryString differs for %ls: new [%ls] old [%ls]", name, k.queryString(name).value_or(L"(none)").c_str(),
                     OldQueryString(root, name).value_or(L"(none)").c_str());
            }
            CHECK(k.queryString(name) == OldQueryString(root, name));
            CHECK(k.hasValue(name) == OldQueryString(root, name).has_value());
        }
        CHECK(k.queryString(L"") == OldQueryString(root, nullptr));
        CHECK(k.queryDefault() == L"default");
        CHECK(*k.queryString(L"s300") == s300);
        CHECK(*k.queryString(L"expand") == L"%SystemRoot%\\x");
        CHECK(!k.hasValue(L"dword"));
        CHECK(k.queryFlags(L"dword") == dword);
    }

    // ---- association writes (A-M1, S-L24) -------------------------------------------

    void TestWrites(HKEY root)
    {
        CHECK(CreateExtensionKey(root, L".rewsa") == ERROR_SUCCESS);
        CHECK(RegKey().open(root, L".rewsa"));
        CHECK(CreateExtensionKey(root, L".rewsa") == ERROR_SUCCESS);
        CHECK(CreateExtensionKey(root, L"rewsa") == ERROR_INVALID_PARAMETER);
        CHECK(CreateExtensionKey(root, L".") == ERROR_INVALID_PARAMETER);
        CHECK(CreateExtensionKey(root, L".a\\b") == ERROR_INVALID_PARAMETER);
        {
            RegKey sub;
            CHECK(sub.create(root, L".rewsa\\ShellNew"));
        }
        CHECK(DeleteExtensionKey(root, L".rewsa") == ERROR_SUCCESS);
        CHECK(!RegKey().open(root, L".rewsa"));
        CHECK(DeleteExtensionKey(root, L".rewsa") == ERROR_FILE_NOT_FOUND);
        CHECK(DeleteExtensionKey(root, L"folder") == ERROR_INVALID_PARAMETER);
        CHECK(DeleteExtensionKey(root, L"") == ERROR_INVALID_PARAMETER);
        {
            RegKey verb;
            CHECK(verb.create(root, L"rewsa.file\\shell\\open\\command"));
        }
        CHECK(DeleteActionKey(root, L"rewsa.file\\shell\\open") == ERROR_SUCCESS);
        CHECK(!RegKey().open(root, L"rewsa.file\\shell\\open"));
        CHECK(DeleteActionKey(root, L"rewsa.file\\shell\\open") == ERROR_FILE_NOT_FOUND);
        CHECK(DeleteActionKey(root, L"") == ERROR_INVALID_PARAMETER);
        // A root whose DACL grants only read and delete: the access error comes back
        // instead of being dropped, elevated or not.
        PSECURITY_DESCRIPTOR sd = nullptr;
        CHECK(::ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(A;;0x20019;;;WD)(A;;SD;;;WD)", SDDL_REVISION_1,
                                                                     &sd, nullptr));
        SECURITY_ATTRIBUTES sa{sizeof(sa), sd, FALSE};
        HKEY locked = nullptr;
        CHECK(::RegCreateKeyExW(root, L"locked", 0, nullptr, 0, KEY_READ, &sa, &locked, nullptr) == ERROR_SUCCESS);
        ::LocalFree(sd);
        if (locked)
        {
            CHECK(CreateExtensionKey(locked, L".rewsb") == ERROR_ACCESS_DENIED);
            CHECK(DeleteActionKey(locked, L"none") == ERROR_FILE_NOT_FOUND);
            ::RegCloseKey(locked);
        }
        FileType none;
        CHECK(!ReadFileType(L".rews-g5-none", EnumOptions{}, none));
    }

    // ---- exports (S-M16, T-H5, Q-M13, S-L10) -----------------------------------------
    const ColumnDef kTwo[] = {{L"Name", 100, LVCFMT_LEFT}, {L"Command-Line", 100, LVCFMT_LEFT}};

    ExportRequest Request(const std::vector<std::vector<std::wstring>>& rows)
    {
        ExportRequest r;
        r.colDefs = kTwo;
        r.columns = {0, 1};
        r.rowCount = static_cast<int>(rows.size());
        r.cell = [rows](int row, int col) { return rows[static_cast<size_t>(row)][static_cast<size_t>(col)]; };
        return r;
    }

    void TestExports(const fs::path& dir)
    {
        const ExportRequest one = Request({{L"open", L"\"a.exe\" \"%1\""}});
        // The layouts the original writes (captured 2026-11-22, analysis note).
        CHECK(BuildReport(one, ExportFormat::Text) ==
              std::wstring(50, L'=') + L"\r\nName              : open\r\nCommand-Line      : \"a.exe\" \"%1\"\r\n" +
                  std::wstring(50, L'=') + L"\r\n\r\n");
        CHECK(BuildReport(one, ExportFormat::Tab) == L"open\t\"a.exe\" \"%1\"\t\r\n");
        CHECK(BuildReport(one, ExportFormat::Comma) == L"open,\"\"\"a.exe\"\" \"\"%1\"\"\"\r\n");
        CHECK(BuildReport(one, ExportFormat::Xml) ==
              L"<?xml version=\"1.0\" ?>\r\n<file_types_list>\r\n<item>\r\n<name>open</name>\r\n"
              L"<command-line>&quot;a.exe&quot; &quot;%1&quot;</command-line>\r\n</item>\r\n</file_types_list>\r\n");
        const std::wstring head = L"<!DOCTYPE HTML PUBLIC \"-//W3C//DTD HTML 3.2 Final//EN\">\r\n<html><head><title>"
                                  L"File Types List</title></head>\r\n<body>\r\n <h3>File Types List</h3>\r\n<br><h4>"
                                  L"Created by using <a href=\"https://github.com/0xntpower/WinSysTools\" "
                                  L"target=\"newwin\">FileTypesMan</a></h4><p>";
        CHECK(BuildReport(Request({{L"open", L""}}), ExportFormat::HtmlHorizontal) ==
              head + L"<table border=\"1\" cellpadding=\"5\"><tr bgcolor=\"E0E0E0\">\r\n<th>Name\r\n<th>Command-Line\r\n"
                     L"<tr><td bgcolor=#FFFFFF nowrap>open<td bgcolor=#FFFFFF nowrap>&nbsp;\r\n</table>\r\n\r\n</body></html>");
        CHECK(BuildReport(one, ExportFormat::HtmlVertical) ==
              head + L"<table border=\"1\" cellpadding=\"5\">\r\n<tr><td bgcolor=\"E0E0E0\" nowrap><b>Name</b><td "
                     L"bgcolor=#FFFFFF nowrap>open\r\n<tr><td bgcolor=\"E0E0E0\" nowrap><b>Command-Line</b><td "
                     L"bgcolor=#FFFFFF nowrap>&quot;a.exe&quot; &quot;%1&quot;\r\n</table><p>\r\n\r\n</body></html>");

        // Tabular: "%-W.Ws " per field with the column's width (sub_14000DD2C).
        CHECK(BuildReport(Request({{L"open", std::wstring(25, L'x')}}), ExportFormat::Tabular) ==
              L"open" + std::wstring(17, L' ') + std::wstring(20, L'x') + L" \r\n");
        CHECK(kActionColumns[5].tabular == 100 && kActionColumns[7].tabular == 32 &&
              kActionColumns[13].tabular == 10 && kActionColumns[19].tabular == 20);
        for (const ColumnDef& c : kTypeColumns)
        {
            CHECK(c.tabular == 20);
        }

        // Every format but Comma is UTF-16LE with a BOM, Comma is ANSI.
        const fs::path tab = dir / L"one.tab";
        CHECK(WriteReport(tab.wstring(), one, ExportFormat::Tab));
        const std::vector<unsigned char> tb = rews::test::ReadAll(tab);
        CHECK(tb.size() > 2 && tb[0] == 0xFF && tb[1] == 0xFE);
        const fs::path csv = dir / L"one.csv";
        CHECK(WriteReport(csv.wstring(), one, ExportFormat::Comma));
        CHECK(rews::test::ReadAll(csv) == std::vector<unsigned char>({'o', 'p', 'e', 'n', ',', '"', '"', '"', 'a', '.', 'e', 'x', 'e', '"',
                                                                     '"', ' ', '"', '"', '%', '1', '"', '"', '"', '\r', '\n'}));

        // Hostile cells. The markup formats are written in UTF-16, so the fullwidth
        // sentinel stays fullwidth and no best fit can make markup of it (S-M16).
        std::vector<std::vector<std::wstring>> rows;
        for (const std::wstring& h : rews::exports::kHostile)
        {
            rows.push_back({h, h});
        }
        const ExportRequest hostile = Request(rows);
        for (ExportFormat f : {ExportFormat::HtmlHorizontal, ExportFormat::HtmlVertical, ExportFormat::Xml})
        {
            const fs::path out = dir / (L"hostile" + std::to_wstring(static_cast<int>(f)));
            CHECK(WriteReport(out.wstring(), hostile, f));
            const std::vector<unsigned char> b = rews::test::ReadAll(out);
            CHECK(b.size() > 2 && b[0] == 0xFF && b[1] == 0xFE);
            const std::wstring text(reinterpret_cast<const wchar_t*>(b.data() + 2), (b.size() - 2) / sizeof(wchar_t));
            CHECK(!rews::exports::HasRawMarkup(text));
            CHECK(text.find(L"\xFF1Cx-inj\xFF1E") != std::wstring::npos);
            if (f == ExportFormat::Xml)
            {
                std::wstring why;
                CHECK(rews::exports::XmlParsesStrictly(std::string_view(reinterpret_cast<const char*>(b.data()), b.size()), &why));
                CHECK(text.find(L'\x0001') == std::wstring::npos);
            }
        }

        // Every write is checked (Q-M13).
        CHECK(!WriteReport((dir / L"missing" / L"x.txt").wstring(), one, ExportFormat::Text));
        const fs::path ro = dir / L"ro.txt";
        CHECK(rews::test::WriteAll(ro, std::string_view("x")));
        HANDLE h = ::CreateFileW(ro.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        CHECK(h != INVALID_HANDLE_VALUE);
        if (h != INVALID_HANDLE_VALUE)
        {
            CHECK(!WriteReportTo(h, one, ExportFormat::Comma));
            CHECK(!WriteReportTo(h, one, ExportFormat::Xml));
            ::CloseHandle(h);
        }
    }

    // ---- the sort order (the 42 tied rows) -------------------------------------------
    // The oracle is the qsort the original imports from msvcrt.dll, run on the same
    // index array with the same _wcsicmp comparison.
    struct SortRow
    {
        std::wstring key;
        std::wstring second;
        size_t tag = 0;
        FILETIME modifiedTime{};
        std::wstring column(int col) const
        {
            return col == 0 ? key : second;
        }
    };

    thread_local const std::vector<SortRow>* g_oracleRows = nullptr;

    int __cdecl OracleCompare(const void* a, const void* b)
    {
        const SortRow& x = (*g_oracleRows)[*static_cast<const size_t*>(a)];
        const SortRow& y = (*g_oracleRows)[*static_cast<const size_t*>(b)];
        const int c = _wcsicmp(x.key.c_str(), y.key.c_str());
        return c != 0 ? c : -_wcsicmp(x.second.c_str(), y.second.c_str());
    }

    void TestSort()
    {
        using QsortFn = void(__cdecl*)(void*, size_t, size_t, int(__cdecl*)(const void*, const void*));
        const HMODULE crt = ::LoadLibraryExW(L"msvcrt.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        CHECK(crt != nullptr);
        const auto msvcrtQsort = crt ? reinterpret_cast<QsortFn>(::GetProcAddress(crt, "qsort")) : nullptr;
        CHECK(msvcrtQsort != nullptr);
        if (msvcrtQsort == nullptr)
        {
            return;
        }
        const wchar_t* const keys[] = {L"", L"", L"", L".a", L".B", L".b", L".c", L"x"};
        unsigned seed = 7;
        auto next = [&seed]
        {
            seed = seed * 1103515245u + 12345u;
            return (seed >> 16) & 0x7FFF;
        };
        int mismatches = 0;
        for (size_t n : {size_t{0}, size_t{1}, size_t{2}, size_t{7}, size_t{8}, size_t{9}, size_t{40}, size_t{300},
                         size_t{1209}})
        {
            for (int round = 0; round < 4; ++round)
            {
                std::vector<SortRow> rows(n);
                for (size_t i = 0; i < n; ++i)
                {
                    rows[i].key = keys[next() % std::size(keys)];
                    rows[i].second = (round & 1) ? keys[next() % std::size(keys)] : L"";
                    rows[i].tag = i;
                }
                std::vector<size_t> expected(n);
                std::iota(expected.begin(), expected.end(), size_t{0});
                g_oracleRows = &rows;
                msvcrtQsort(expected.data(), n, sizeof(size_t), OracleCompare);
                g_oracleRows = nullptr;

                std::vector<SortRow> sorted = rows;
                SortRowsLikeOriginal(sorted, {SortKey{0, true}, SortKey{1, false}}, kTypeTimeColumn);
                for (size_t i = 0; i < n; ++i)
                {
                    mismatches += sorted[i].tag != expected[i] ? 1 : 0;
                }
            }
        }
        CHECK(mismatches == 0);

        // The time column compares the FILETIME, not the text.
        std::vector<SortRow> timed(3);
        timed[0].modifiedTime.dwLowDateTime = 30;
        timed[1].modifiedTime.dwLowDateTime = 10;
        timed[2].modifiedTime.dwLowDateTime = 20;
        for (size_t i = 0; i < timed.size(); ++i)
        {
            timed[i].tag = i;
        }
        SortRowsLikeOriginal(timed, {SortKey{1, true}}, 1);
        CHECK(timed[0].tag == 1 && timed[1].tag == 2 && timed[2].tag == 0);
        ::FreeLibrary(crt);
    }

    // ---- the Product columns of a type row (the 22 rows) --------------------------------
    void TestTypeVersionFile()
    {
        wchar_t sys[MAX_PATH] = {};
        const UINT n = ::GetSystemDirectoryW(sys, MAX_PATH);
        CHECK(n > 0 && n < MAX_PATH);
        const std::wstring sysDir(sys);
        // No comma, no file: zipfldr-style Default Icons read no version info.
        CHECK(TypeVersionFile(L"%SystemRoot%\\system32\\zipfldr.dll").empty());
        CHECK(TypeVersionFile(L"\"%SystemRoot%\\system32\\shell32.dll\"").empty());
        CHECK(TypeVersionFile(L"").empty());
        // A bare name goes to the system folder only, existing or not.
        CHECK(_wcsicmp(TypeVersionFile(L"shell32.dll,3").c_str(), (sysDir + L"\\shell32.dll").c_str()) == 0);
        CHECK(_wcsicmp(TypeVersionFile(L"explorer.exe,0").c_str(), (sysDir + L"\\explorer.exe").c_str()) == 0);
        // Cut at the last comma, quotes dropped, environment expanded, made long.
        CHECK(_wcsicmp(TypeVersionFile(L"%SystemRoot%\\system32\\imageres.dll,-68").c_str(),
                       (sysDir + L"\\imageres.dll").c_str()) == 0);
        CHECK(_wcsicmp(TypeVersionFile(L"\"%SystemRoot%\\system32\\imageres.dll\",-68").c_str(),
                       (sysDir + L"\\imageres.dll").c_str()) == 0);
        // A path that does not exist gives nothing (GetLongPathNameW fails).
        CHECK(TypeVersionFile(L"C:\\rews-fixture-none\\x.dll,0").empty());
        // Hostile: overlong and comma-only values stay bounded.
        CHECK(TypeVersionFile(std::wstring(5000, L'a') + L",0").empty());
        CHECK(TypeVersionFile(L",") == sysDir + L"\\");
    }

    void RunChecks()
    {
        TestSort();
        TestTypeVersionFile();
        const std::wstring sub = L"Software\\rews-g5-ftm-" + std::to_wstring(::GetCurrentProcessId());
        HKEY root = nullptr;
        CHECK(::RegCreateKeyExW(HKEY_CURRENT_USER, sub.c_str(), 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &root, nullptr) ==
              ERROR_SUCCESS);
        if (root)
        {
            TestRegKey(root);
            TestWrites(root);
            ::RegCloseKey(root);
        }
        CHECK(::RegDeleteTreeW(HKEY_CURRENT_USER, sub.c_str()) == ERROR_SUCCESS);
        rews::test::TempDir tmp;
        CHECK(tmp.ok());
        if (tmp.ok())
        {
            TestExports(tmp.path());
        }
    }
}
int wmain(int argc, wchar_t** argv)
{
    if (argc >= 4 && wcscmp(argv[1], L"--batch") == 0)
    {
        return Batch(argv[2], argv[3]);
    }
    RunChecks();
    return rews::test::Report("FileTypesManTests");
}
