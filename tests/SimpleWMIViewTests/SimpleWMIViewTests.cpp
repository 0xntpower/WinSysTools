// SimpleWMIViewTests -- SimpleWMIView's config store, cell text, sort and reports.
//
// Outside answers:
//   SimpleWMIView_original.cfg  written by the original SimpleWMIView.exe from a
//                               fresh folder with invented settings (closed with
//                               WM_CLOSE on quietrun's hidden desktop). Loading it
//                               and saving it back in place must not change a
//                               byte (T-M9).
//   swprintf_s with %f into a large buffer, the CRT's own answer for a double.
//   the report layouts the original wrote on Win32_Service and Win32_BIOS (the
//   regress cases), and its JSON escaping of the quote and the backslash.
//   the original sorts with the CRT qsort. Sorting indices must give the same
//   permutation as sorting the rows themselves, ties included.
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>
#include "check.h"
#include "ExportChecks.h"
#include "TempDir.h"
#include "SimpleWMIView/Config.h"
#include "SimpleWMIView/Export.h"
#include "SimpleWMIView/Sort.h"
#include "SimpleWMIView/WmiResult.h"

namespace
{
    std::filesystem::path HereFile(const wchar_t* name)
    {
        return std::filesystem::path(__FILE__).parent_path() / name;
    }

    Cell Text(const std::wstring& s)
    {
        Cell c;
        c.kind = Cell::Str;
        c.str = s;
        return c;
    }

    WmiResult OneColumn(const std::wstring& name, const std::vector<std::wstring>& values)
    {
        WmiResult r;
        WmiColumn col;
        col.name = name;
        r.columns.push_back(col);
        for (const auto& v : values)
        {
            WmiRow row;
            row.cells.push_back(Text(v));
            r.rows.push_back(row);
        }
        return r;
    }

    struct Element
    {
        wchar_t key[8];
        int id;
    };

    int __cdecl CompareElements(const void* a, const void* b)
    {
        return _wcsicmp(static_cast<const Element*>(a)->key, static_cast<const Element*>(b)->key);
    }
}

int main()
{
    // ---- config round trip against the original's own file (T-M9)
    {
        const auto original = rews::test::ReadAll(HereFile(L"SimpleWMIView_original.cfg"));
        CHECK(!original.empty());
        rews::test::TempDir dir;
        CHECK(dir.ok());
        const auto copy = dir.path() / L"SimpleWMIView.cfg";
        CHECK(rews::test::WriteAll(copy, std::span<const unsigned char>(original)));

        Config cfg;
        cfg.cfgPath = copy.wstring();
        cfg.load();
        CHECK(cfg.showGridLines);
        CHECK(cfg.alignNumbersToRight);
        CHECK(cfg.showMilliseconds);
        CHECK(cfg.classOrQuery == L"Win32_BIOS");
        CHECK(cfg.computerName == L"rews-test-pc");
        CHECK(cfg.userName == L"rews-user");
        CHECK(cfg.saveFileEncoding == 3);
        CHECK(cfg.sortColumn == 2 && !cfg.sortAscending);
        CHECK(cfg.havePlacement);

        cfg.save(); // in place, as the tool does on exit
        CHECK(rews::test::ReadAll(copy) == original);
    }

    // ---- cell text (S-M25)
    {
        const DisplayOptions d;
        Cell big;
        big.kind = Cell::Real;
        big.real = 1e300;
        wchar_t expect[512] = {};
        swprintf_s(expect, L"%f", 1e300);
        CHECK(big.text(d) == expect);
        CHECK(big.text(d).size() > 63); // the old buffer cut this

        Cell u;
        u.kind = Cell::Uint;
        u.i64 = static_cast<long long>(0xFFFFFFFFFFFFFFFFull);
        CHECK(u.text(d) == L"18446744073709551615");
        Cell s;
        s.kind = Cell::Int;
        s.i64 = -5;
        CHECK(s.text(d) == L"-5");
        Cell b;
        b.kind = Cell::Bool;
        b.i64 = 1;
        CHECK(b.text(d) == L"True");
    }

    // ---- the column lookup tries the hinted position first (N-M1)
    {
        WmiResult r;
        for (const wchar_t* n : {L"A", L"B", L"C"})
        {
            WmiColumn c;
            c.name = n;
            r.columns.push_back(c);
        }
        CHECK(r.columnIndex(L"b", 1) == 1);
        CHECK(r.columnIndex(L"c", 1) == 2); // wrong hint falls back to the search
        CHECK(r.columnIndex(L"d", 0) == -1);
        CHECK(r.columnIndex(L"a", 7) == 0);
    }

    // ---- sort: indices land where qsort puts the rows themselves
    {
        const wchar_t* keys[] = {L"b", L"a", L"b", L"c", L"a", L"b", L"a", L"b", L"c", L"a", L"b", L"b", L"a"};
        std::vector<Element> elems;
        std::vector<std::wstring> vals;
        for (int i = 0; i < static_cast<int>(std::size(keys)); ++i)
        {
            Element e{};
            wcscpy_s(e.key, keys[i]);
            e.id = i;
            elems.push_back(e);
            vals.push_back(keys[i]);
        }
        const WmiResult r = OneColumn(L"Name", vals);
        std::qsort(elems.data(), elems.size(), sizeof(Element), CompareElements);
        std::vector<int> order;
        for (int i = 0; i < static_cast<int>(vals.size()); ++i) order.push_back(i);
        SortRows(r, order, {{0, true}}, DisplayOptions{});
        bool same = true;
        for (size_t i = 0; i < order.size(); ++i) same = same && order[i] == elems[i].id;
        CHECK(same);
    }

    ExportOptions opt;

    // ---- layouts as the original writes them
    {
        const WmiResult r = OneColumn(L"Name", {L"a\"b\\c", L""});
        CHECK(BuildReport(r, ExportFormat::Json, opt) ==
              L"[\r\n\r\n{\r\n\"Name\":\"a\\\"b\\\\c\"\r\n}\r\n,\r\n{\r\n\"Name\":\"\"\r\n}\r\n\r\n]\r\n");
        CHECK(BuildReport(r, ExportFormat::Xml, opt) ==
              L"<?xml version=\"1.0\" ?>\r\n<wmi_data>\r\n<item>\r\n<name>a&quot;b\\c</name>\r\n</item>\r\n"
              L"<item>\r\n<name></name>\r\n</item>\r\n</wmi_data>\r\n");
        const std::wstring h = BuildReport(r, ExportFormat::HtmlHorizontal, opt);
        CHECK(h.find(L"<tr bgcolor=\"E0E0E0\">\r\n<th>Name\r\n<tr><td bgcolor=#FFFFFF>a&quot;b\\c\r\n"
                     L"<tr><td bgcolor=#FFFFFF>&nbsp;\r\n</table>\r\n\r\n</body></html>") != std::wstring::npos);
        const std::wstring t = BuildReport(OneColumn(L"Name", {std::wstring(60, L'x')}), ExportFormat::Tabular, opt);
        CHECK(t == std::wstring(50, L'x') + L" \r\n");
    }

    // ---- hostile sentinels
    std::vector<std::wstring> hostile(std::begin(rews::exports::kHostile), std::end(rews::exports::kHostile));
    const WmiResult bad = OneColumn(L"Caption", hostile);
    for (const ExportFormat f : {ExportFormat::HtmlHorizontal, ExportFormat::HtmlVertical, ExportFormat::Xml})
        CHECK(!rews::exports::HasRawMarkup(BuildReport(bad, f, opt)));
    {
        std::wstring why;
        CHECK(rews::exports::XmlParsesStrictly(ReportBytes(bad, ExportFormat::Xml, opt), &why));
        if (!why.empty()) std::wprintf(L"  xml: %s\n", why.c_str());
        std::vector<std::wstring> plain;
        for (const auto& h : hostile)
            if (h.find_first_of(L"\r\n\t\x01\x08\x1F") == std::wstring::npos) plain.push_back(h);
        CHECK(rews::exports::JsonParsesStrictly(BuildReport(OneColumn(L"Caption", plain), ExportFormat::Json, opt)));
    }

    // ---- ANSI save: narrow first, escape after (S-M16)
    if (rews::exports::AnsiCodePageIs1252())
    {
        ExportOptions ansi;
        ansi.encoding = Enc_Ansi;
        for (const ExportFormat f : {ExportFormat::HtmlHorizontal, ExportFormat::HtmlVertical, ExportFormat::Xml})
        {
            const std::string bytes = ReportBytes(bad, f, ansi);
            CHECK(!rews::exports::HasRawMarkup(bytes));
            CHECK(bytes.find("&lt;x-inj&gt;") != std::string::npos);
        }
    }
    else
    {
        NOTE("ANSI code page is not 1252, the best-fit case was not run");
    }

    CHECK(!WriteReport(L"C:\\rews-missing-61e544db\\sub\\x.txt", bad, ExportFormat::Text, opt));

    return rews::test::Report("SimpleWMIViewTests");
}
