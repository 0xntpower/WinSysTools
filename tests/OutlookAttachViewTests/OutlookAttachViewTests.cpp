// OutlookAttachViewTests -- attachment file names, the export formats and the time
// cells, with no Outlook and no mail.
//
// There is no Outlook profile on this machine, so the MAPI walk itself is not run.
// What can run without one: SafeLeaf and CreateUnique over the 3A hostile names
// (the final path stays inside the folder, no stream, a real file, no overwrite),
// every export format with the shared hostile sentinels in every encoding (T-H5,
// S-M16), and the GMT re-render. MapiAvailable is only probed. Every name and
// value is invented.
#include <windows.h>
#include <filesystem>
#include <string>
#include <vector>
#include "check.h"
#include "ExportChecks.h"
#include "TempDir.h"
#include "OutlookAttachView/SafeName.h"
#include "OutlookAttachView/MapiScanner.h"
#include "OutlookAttachView/Export.h"
#include "OutlookAttachView/Columns.h"

namespace
{
    void Names()
    {
        const wchar_t* cases[][2] = {
            {L"report.pdf", L"report.pdf"},
            {L"..\\..\\AppData\\Roaming\\Microsoft\\Windows\\Start Menu\\Programs\\Startup\\x.bat", L"x.bat"},
            {L"../../etc/x.bat", L"x.bat"},
            {L"C:\\Windows\\evil.dll", L"evil.dll"},
            {L"x.txt:payload", L"x.txt_payload"},
            {L"..", L"attachment"},
            {L"", L"attachment"},
            {L"name. . .", L"name"},
            {L"CON", L"_CON"},
            {L"con.txt", L"_con.txt"},
            {L"COM1 .log", L"_COM1 .log"},
            {L"console.txt", L"console.txt"},
            {L"a<b>c|d?e*f\"g", L"a_b_c_d_e_f_g"},
            {L"tab\tname", L"tab_name"},
            {L"\\\\?\\C:\\x.txt", L"x.txt"},
            {L"\\\\server\\share\\y.txt", L"y.txt"},
            {L"lpt9", L"_lpt9"},
        };
        for (auto& c : cases)
        {
            CHECK(oav::SafeLeaf(c[0]) == c[1]);
        }

        // The property: whatever the name, the file lands in the folder, as a plain
        // file, never replacing another.
        const rews::test::TempDir dir;
        CHECK(dir.ok());
        const std::filesystem::path folder = std::filesystem::weakly_canonical(dir.path());
        std::vector<std::wstring> made;
        for (auto& c : cases)
        {
            std::wstring path;
            HANDLE h = oav::CreateUnique(folder.wstring(), c[0], path);
            CHECK(h != INVALID_HANDLE_VALUE);
            if (h == INVALID_HANDLE_VALUE)
            {
                continue;
            }
            ::CloseHandle(h);
            const std::filesystem::path p = std::filesystem::weakly_canonical(path);
            CHECK(p.parent_path() == folder);
            CHECK(p.filename().wstring().find(L':') == std::wstring::npos);
            CHECK(std::filesystem::is_regular_file(p));
            made.push_back(p.wstring());
        }
        // Three files of one name: dup.txt, dup (2).txt, dup (3).txt.
        std::wstring p1, p2, p3;
        HANDLE h1 = oav::CreateUnique(folder.wstring(), L"dup.txt", p1);
        HANDLE h2 = oav::CreateUnique(folder.wstring(), L"..\\dup.txt", p2);
        HANDLE h3 = oav::CreateUnique(folder.wstring(), L"dup.txt", p3);
        CHECK(h1 != INVALID_HANDLE_VALUE && h2 != INVALID_HANDLE_VALUE && h3 != INVALID_HANDLE_VALUE);
        for (HANDLE h : {h1, h2, h3})
        {
            if (h != INVALID_HANDLE_VALUE) ::CloseHandle(h);
        }
        CHECK(std::filesystem::path(p1).filename() == L"dup.txt");
        CHECK(std::filesystem::path(p2).filename() == L"dup (2).txt");
        CHECK(std::filesystem::path(p3).filename() == L"dup (3).txt");
        // A name with no extension and a leading-dot name keep their shape.
        std::wstring p4, p5;
        HANDLE h4 = oav::CreateUnique(folder.wstring(), L"README", p4);
        HANDLE h5 = oav::CreateUnique(folder.wstring(), L"README", p5);
        HANDLE h6 = oav::CreateUnique(folder.wstring(), L".profile", p1);
        HANDLE h7 = oav::CreateUnique(folder.wstring(), L".profile", p2);
        CHECK(std::filesystem::path(p5).filename() == L"README (2)");
        CHECK(std::filesystem::path(p2).filename() == L".profile (2)");
        for (HANDLE h : {h4, h5, h6, h7})
        {
            if (h != INVALID_HANDLE_VALUE) ::CloseHandle(h);
        }
        // A missing folder fails without creating anything.
        std::wstring bad;
        CHECK(oav::CreateUnique((folder / L"missing").wstring(), L"x.txt", bad) == INVALID_HANDLE_VALUE);
    }

    std::vector<AttachRecord> HostileRecords()
    {
        std::vector<AttachRecord> recs;
        unsigned n = 0;
        for (const std::wstring& h : rews::exports::kHostile)
        {
            AttachRecord r;
            r.attachNum = n++;
            for (std::wstring& c : r.cells)
            {
                c = h;
            }
            recs.push_back(r);
        }
        return recs;
    }

    std::string Narrow(const std::vector<unsigned char>& b)
    {
        return std::string(b.begin(), b.end());
    }

    // UTF-16LE with a BOM back to UTF-16, for the markup check.
    std::wstring Wide(const std::vector<unsigned char>& b)
    {
        if (b.size() < 2 || b[0] != 0xFF || b[1] != 0xFE)
        {
            return {};
        }
        std::wstring w((b.size() - 2) / 2, L'\0');
        memcpy(w.data(), b.data() + 2, w.size() * sizeof(wchar_t));
        return w;
    }

    void Exports()
    {
        const auto recs = HostileRecords();
        std::vector<int> cols;
        for (int i = 0; i < kColumnCount; ++i)
        {
            cols.push_back(i);
        }
        const rews::test::TempDir dir;
        CHECK(dir.ok());
        for (const ExportFormat f : {ExportFormat::HtmlHorizontal, ExportFormat::HtmlVertical, ExportFormat::Xml})
        {
            for (const int enc : {0, 1, 2, 3})
            {
                ExportOptions o;
                o.encoding = enc;
                const std::filesystem::path p = dir.path() / L"r.out";
                CHECK(WriteReport(p.wstring(), recs, cols, f, o));
                const std::vector<unsigned char> b = rews::test::ReadAll(p);
                CHECK(!b.empty());
                const bool utf16 = enc == 0 || enc == 2;
                if (utf16)
                {
                    CHECK(!rews::exports::HasRawMarkup(Wide(b)));
                }
                else
                {
                    // ANSI under cp1252 is the S-M16 case: best fit makes '<' of the
                    // fullwidth sentinel, which must still come out escaped.
                    CHECK(!rews::exports::HasRawMarkup(Narrow(b)));
                }
                if (f == ExportFormat::Xml)
                {
                    std::wstring why;
                    CHECK(rews::exports::XmlParsesStrictly(Narrow(b), &why));
                }
            }
        }
        if (!rews::exports::AnsiCodePageIs1252())
        {
            NOTE("ANSI code page is not 1252, the best-fit sentinel case is weaker here");
        }

        // Default encodings: CSV is UTF-8 with a BOM, the rest UTF-16LE with a BOM.
        ExportOptions def;
        const std::filesystem::path p = dir.path() / L"c.csv";
        CHECK(WriteReport(p.wstring(), recs, cols, ExportFormat::Csv, def));
        const std::vector<unsigned char> csv = rews::test::ReadAll(p);
        CHECK(csv.size() > 3 && csv[0] == 0xEF && csv[1] == 0xBB && csv[2] == 0xBF);
        CHECK(Narrow(csv).find("\"\"\"quoted\"\"\"") != std::string::npos);
        CHECK(WriteReport(p.wstring(), recs, cols, ExportFormat::Tab, def));
        const std::vector<unsigned char> tab = rews::test::ReadAll(p);
        CHECK(tab.size() > 2 && tab[0] == 0xFF && tab[1] == 0xFE);
        CHECK(Wide(tab) == BuildReport(recs, cols, ExportFormat::Tab, def));

        // A failed save is reported.
        CHECK(!WriteReport((dir.path() / L"missing" / L"r.txt").wstring(), recs, cols, ExportFormat::Tab, def));
    }

    void Times()
    {
        CHECK(FormatAttachTime(0, true).empty());
        // 2024-01-02 03:04:05 UTC as a FILETIME.
        SYSTEMTIME st{};
        st.wYear = 2024;
        st.wMonth = 1;
        st.wDay = 2;
        st.wHour = 3;
        st.wMinute = 4;
        st.wSecond = 5;
        FILETIME ft{};
        CHECK(::SystemTimeToFileTime(&st, &ft));
        const long long key = (static_cast<long long>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
        wchar_t date[64] = {}, time[64] = {};
        CHECK(::GetDateFormatW(LOCALE_USER_DEFAULT, 0, &st, nullptr, date, 64) > 0);
        CHECK(::GetTimeFormatW(LOCALE_USER_DEFAULT, 0, &st, nullptr, time, 64) > 0);
        CHECK(FormatAttachTime(key, true) == std::wstring(date) + L" " + time);
        FILETIME local{};
        SYSTEMTIME lst{};
        CHECK(::FileTimeToLocalFileTime(&ft, &local) && ::FileTimeToSystemTime(&local, &lst));
        CHECK(::GetDateFormatW(LOCALE_USER_DEFAULT, 0, &lst, nullptr, date, 64) > 0);
        CHECK(::GetTimeFormatW(LOCALE_USER_DEFAULT, 0, &lst, nullptr, time, 64) > 0);
        CHECK(FormatAttachTime(key, false) == std::wstring(date) + L" " + time);
    }
}

int wmain()
{
    Names();
    Exports();
    Times();
    NOTE("MapiAvailable() = %d (only probed, no profile is used)", MapiAvailable() ? 1 : 0);
    return rews::test::Report("OutlookAttachViewTests");
}
