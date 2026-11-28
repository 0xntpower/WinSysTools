// WinUpdatesViewTests -- WinUpdatesView's config store, sort and report writers.
//
// Outside answers:
//   WinUpdatesView_original.cfg  written by the original WinUpdatesView.exe from
//                                a fresh folder with invented settings (closed
//                                with WM_CLOSE on quietrun's hidden desktop). The
//                                recreation loads it and writes it back in place,
//                                and the bytes must not change (T-M9).
//   the hResult and Unmapped Result Code text of a real history entry as the
//   original printed it ("0x80240034", "2149884170").
//   the original sorts the record array itself with the CRT qsort. Sorting
//   indices must give the same permutation, ties included (regress shows the
//   same order against the original on this machine's history).
// The hostile sentinels then go through every report format.
#include <windows.h>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>
#include "check.h"
#include "ExportChecks.h"
#include "TempDir.h"
#include "WinUpdatesView/Columns.h"
#include "WinUpdatesView/Config.h"
#include "WinUpdatesView/Export.h"
#include "WinUpdatesView/Sort.h"
#include "WinUpdatesView/UpdateRecord.h"

namespace
{
    std::filesystem::path HereFile(const wchar_t* name)
    {
        return std::filesystem::path(__FILE__).parent_path() / name;
    }

    std::vector<int> AllColumns()
    {
        std::vector<int> v;
        for (int i = 0; i < kColumnCount; ++i) v.push_back(i);
        return v;
    }

    UpdateRecord Record(const std::wstring& text)
    {
        UpdateRecord r;
        r.title = text;
        r.description = text;
        r.operation = 1;
        r.resultCode = 2;
        r.supportUrl = text;
        r.uninstallNotes = text;
        r.category = text;
        r.clientAppId = text;
        r.serviceId = text;
        r.updateId = text;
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

    // True when no cell of the bytes, read as UTF-16, is a raw C0 control other
    // than tab, CR and LF.
    bool NoC0(const std::wstring& s)
    {
        for (wchar_t c : s)
        {
            if (c < 0x20 && c != L'\t' && c != L'\r' && c != L'\n') return false;
        }
        return true;
    }
}

int main()
{
    // ---- config round trip against the original's own file (T-M9)
    {
        const auto original = rews::test::ReadAll(HereFile(L"WinUpdatesView_original.cfg"));
        CHECK(!original.empty());
        rews::test::TempDir dir;
        CHECK(dir.ok());
        const auto copy = dir.path() / L"WinUpdatesView.cfg";
        CHECK(rews::test::WriteAll(copy, std::span<const unsigned char>(original)));

        Config cfg;
        cfg.cfgPath = copy.wstring();
        cfg.load();
        CHECK(cfg.showTimeInGmt);
        CHECK(cfg.showGridLines);
        CHECK(cfg.markOddEvenRows);
        CHECK(cfg.hideWindowsDefender);
        CHECK(!cfg.addExportHeaderLine);
        CHECK(cfg.computerName == L"rews-test-pc");
        CHECK(cfg.externalFilename == L"C:\\rews\\synthetic.db");
        CHECK(cfg.sortColumn == 4 && !cfg.sortAscending);
        CHECK(cfg.visibleColumns.size() == static_cast<size_t>(kColumnCount));
        CHECK(cfg.visibleColumns[0] == 1 && cfg.columnWidths[0] == 0x140);
        CHECK(cfg.visibleColumns[1] == 0 && cfg.columnWidths[1] == 0x96);
        CHECK(cfg.havePlacement);

        cfg.save(); // in place, as the tool does on exit
        CHECK(rews::test::ReadAll(copy) == original);
    }

    // ---- column text the original printed for a real entry
    {
        UpdateRecord r;
        r.hResult = static_cast<int>(0x80240034u);
        r.unmappedResultCode = static_cast<int>(2149884170u);
        r.revisionNumber = 200;
        const DisplayOptions d;
        CHECK(r.column(16, d) == L"0x80240034");
        CHECK(r.column(14, d) == L"2149884170");
        CHECK(r.column(13, d) == L"200");
    }

    // ---- sort: indices land where qsort puts the records themselves
    {
        const wchar_t* keys[] = {L"b", L"a", L"b", L"c", L"a", L"b", L"a", L"b", L"c", L"a", L"b", L"b", L"a", L"c"};
        std::vector<Element> elems;
        std::vector<UpdateRecord> rows;
        for (int i = 0; i < static_cast<int>(std::size(keys)); ++i)
        {
            Element e{};
            wcscpy_s(e.key, keys[i]);
            e.id = i;
            elems.push_back(e);
            UpdateRecord r;
            r.title = keys[i];
            rows.push_back(r);
        }
        std::qsort(elems.data(), elems.size(), sizeof(Element), CompareElements);
        std::vector<size_t> order(rows.size());
        for (size_t i = 0; i < order.size(); ++i) order[i] = i;
        SortRows(rows, order, {{0, true}}, DisplayOptions{});
        bool same = true;
        for (size_t i = 0; i < order.size(); ++i) same = same && order[i] == static_cast<size_t>(elems[i].id);
        CHECK(same);

        // Descending dates are numeric, not text.
        std::vector<UpdateRecord> dated(3);
        dated[0].installDate = {0x10, 0x01D00000};
        dated[1].installDate = {0x20, 0x01D90000};
        dated[2].installDate = {0x30, 0x01C00000};
        std::vector<size_t> o = {0, 1, 2};
        SortRows(dated, o, {{3, false}}, DisplayOptions{});
        CHECK(o[0] == 1 && o[1] == 0 && o[2] == 2);
    }

    // ---- Open URL accepts web links only (S-L19)
    CHECK(IsWebUrl(L"http://support.microsoft.com/kb/5063878"));
    CHECK(IsWebUrl(L"HTTPS://go.microsoft.com/fwlink/?linkid=1"));
    CHECK(!IsWebUrl(L"file:///C:/Windows/System32/calc.exe"));
    CHECK(!IsWebUrl(L"C:\\Windows\\System32\\cmd.exe"));
    CHECK(!IsWebUrl(L"javascript:alert(1)"));
    CHECK(!IsWebUrl(L"httpx://example.test"));

    // ---- reports
    ExportOptions opt;
    const auto all = AllColumns();

    // A quote in a URL cannot leave the href attribute (S-M18).
    {
        UpdateRecord r = Record(L"t");
        r.supportUrl = L"http://x.test/\"><x-inj>";
        const std::wstring html = BuildReport({r}, {7}, ExportFormat::HtmlHorizontal, opt);
        CHECK(html.find(L"<a href=\"http://x.test/&quot;&gt;&lt;x-inj&gt;\">") != std::wstring::npos);
        CHECK(!rews::exports::HasRawMarkup(html));
    }

    std::vector<UpdateRecord> hostile;
    for (const auto& h : rews::exports::kHostile) hostile.push_back(Record(h));
    for (const ExportFormat f : {ExportFormat::HtmlHorizontal, ExportFormat::HtmlVertical, ExportFormat::Xml})
        CHECK(!rews::exports::HasRawMarkup(BuildReport(hostile, all, f, opt)));

    // XML: C0 controls are dropped (S-L10). Line breaks become <br> as in the
    // original, which XML cannot parse, so the strict parse runs on the
    // sentinels without one.
    {
        const std::wstring xml = BuildReport(hostile, all, ExportFormat::Xml, opt);
        CHECK(NoC0(xml));
        std::vector<UpdateRecord> noBreaks;
        for (const auto& h : rews::exports::kHostile)
            if (h.find_first_of(L"\r\n") == std::wstring::npos) noBreaks.push_back(Record(h));
        const std::string bytes = ReportBytes(noBreaks, all, ExportFormat::Xml, opt);
        std::wstring why;
        CHECK(rews::exports::XmlParsesStrictly(bytes, &why));
        if (!why.empty()) std::wprintf(L"  xml: %s\n", why.c_str());
    }

    // JSON: the original escapes only the double quote (S-L21, kept), so the
    // strict parse runs on sentinels without a backslash, a control or a break.
    {
        std::vector<UpdateRecord> plain;
        for (const auto& h : rews::exports::kHostile)
            if (h.find_first_of(L"\\\r\n\t\x01\x08\x1F") == std::wstring::npos) plain.push_back(Record(h));
        CHECK(rews::exports::JsonParsesStrictly(BuildReport(plain, all, ExportFormat::Json, opt)));
        // A quote is escaped, a backslash is not (the original's bytes).
        const std::wstring j = BuildReport({Record(L"a\"b\\c")}, {0}, ExportFormat::Json, opt);
        CHECK(j.find(L"\"Title\":\"a\\\"b\\c\"") != std::wstring::npos);
    }

    // CSV quoting and the UTF-8 BOM, text and HTML in UTF-16LE with a BOM.
    {
        const std::string csv = ReportBytes({Record(L"a,b \"q\"")}, {0, 2}, ExportFormat::Csv, opt);
        CHECK(csv == "\xEF\xBB\xBFTitle,KB Number\r\n\"a,b \"\"q\"\"\",\r\n");
        const std::string txt = ReportBytes({}, all, ExportFormat::Text, opt);
        CHECK(txt == "\xFF\xFE");
    }

    // Vertical HTML frame as the original writes it.
    {
        const std::wstring v = BuildReport({Record(L"x")}, {0}, ExportFormat::HtmlVertical, opt);
        CHECK(v.find(L"</a></h4><p/><table class=\"mytable\">\r\n<tr><td style=\"font-weight:700;white-space: nowrap; "
                      L"background-color:#E0E0E0;\">Title</td><td style=\"background-color:#FFFFFF;\">x</td></tr>\r\n"
                      L"</table><p/>\r\n\r\n</body></html>") != std::wstring::npos);
    }

    // WriteReport fails cleanly on a path it cannot create.
    CHECK(!WriteReport(L"C:\\rews-missing-45c3f3bf\\sub\\x.txt", {Record(L"x")}, all, ExportFormat::Text, opt));

    return rews::test::Report("WinUpdatesViewTests");
}
