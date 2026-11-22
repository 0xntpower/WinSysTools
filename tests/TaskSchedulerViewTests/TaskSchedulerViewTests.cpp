// TaskSchedulerViewTests -- TaskSchedulerView's config store, sort and report writers.
//
// Outside answers:
//   TaskSchedulerView_original.cfg  written by the original TaskSchedulerView.exe
//                                   from a fresh folder with invented settings
//                                   (closed with WM_CLOSE on quietrun's hidden
//                                   desktop). Loading it and saving it back in
//                                   place must not change a byte (T-M9).
//   the /stabular widths, 21 and 51, measured from the original one column at
//   a time, with each cell cut to width-1.
//   the original's JSON escaping (quote and backslash only) and its HTML, which
//   makes no links, both captured from a synthetic task (integration.ps1).
//   the original sorts the task array itself with the CRT qsort. Sorting indices
//   must give the same permutation, ties included.
// The hostile sentinels then go through every report format, and the ANSI path
// must narrow before it escapes (S-M16).
#include <windows.h>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>
#include "check.h"
#include "ExportChecks.h"
#include "TempDir.h"
#include "TaskSchedulerView/Columns.h"
#include "TaskSchedulerView/Config.h"
#include "TaskSchedulerView/Export.h"
#include "TaskSchedulerView/Sort.h"
#include "TaskSchedulerView/TaskRecord.h"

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

    TaskRecord Record(const std::wstring& text)
    {
        TaskRecord r;
        for (auto& c : r.cells) c = text;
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
        const auto original = rews::test::ReadAll(HereFile(L"TaskSchedulerView_original.cfg"));
        CHECK(!original.empty());
        rews::test::TempDir dir;
        CHECK(dir.ok());
        const auto copy = dir.path() / L"TaskSchedulerView.cfg";
        CHECK(rews::test::WriteAll(copy, std::span<const unsigned char>(original)));

        Config cfg;
        cfg.cfgPath = copy.wstring();
        cfg.load();
        CHECK(cfg.showGridLines);
        CHECK(cfg.markOddEvenRows);
        CHECK(cfg.hideDisabledTasks);
        CHECK(cfg.alignNumbersToRight);
        CHECK(cfg.computerName == L"rews-test-pc");
        CHECK(cfg.saveFileEncoding == 2);
        CHECK(cfg.sortColumn == 5 && !cfg.sortAscending);
        CHECK(!cfg.visibleColumns.empty() && cfg.visibleColumns[0] == 1 && cfg.columnWidths[0] == 0x64);
        CHECK(cfg.visibleColumns.size() > 1 && cfg.visibleColumns[1] == 0 && cfg.columnWidths[1] == 0x96);
        CHECK(cfg.havePlacement);

        cfg.save(); // in place, as the tool does on exit
        CHECK(rews::test::ReadAll(copy) == original);
    }

    // ---- sort: indices land where qsort puts the records themselves
    {
        const wchar_t* keys[] = {L"b", L"a", L"b", L"c", L"a", L"b", L"a", L"b", L"c", L"a", L"b", L"b", L"a", L"c", L"a"};
        std::vector<Element> elems;
        std::vector<TaskRecord> rows;
        for (int i = 0; i < static_cast<int>(std::size(keys)); ++i)
        {
            Element e{};
            wcscpy_s(e.key, keys[i]);
            e.id = i;
            elems.push_back(e);
            TaskRecord r;
            r.cells[0] = keys[i];
            rows.push_back(r);
        }
        std::qsort(elems.data(), elems.size(), sizeof(Element), CompareElements);
        std::vector<size_t> order = AllRowIndices(rows.size());
        SortRows(rows, order, {{0, true}});
        bool same = true;
        for (size_t i = 0; i < order.size(); ++i) same = same && order[i] == static_cast<size_t>(elems[i].id);
        CHECK(same);

        // Numeric columns compare as numbers: Priority 10 after 9.
        std::vector<TaskRecord> p(2);
        p[0].priority = 10; p[0].cells[25] = L"10";
        p[1].priority = 9;  p[1].cells[25] = L"9";
        std::vector<size_t> o = AllRowIndices(2);
        SortRows(p, o, {{25, true}});
        CHECK(o[0] == 1 && o[1] == 0);
    }

    ExportOptions opt;
    const auto all = AllColumns();

    // ---- tabular: widths 21 and 51, cut to width-1, no header line
    {
        TaskRecord r;
        r.cells[0] = std::wstring(30, L'n');
        r.cells[24] = L"owner";
        const std::wstring t = BuildReport({r}, {0, 24}, ExportFormat::Tabular, opt);
        CHECK(t == std::wstring(20, L'n') + L" " + L"owner" + std::wstring(46, L' ') + L"\r\n");
    }

    // ---- JSON: the original escapes the quote and the backslash, nothing else
    {
        TaskRecord r;
        r.cells[0] = L"a\"b\\c\td\ne";
        const std::wstring j = BuildReport({r}, {0}, ExportFormat::Json, opt);
        CHECK(j == L"[\r\n\r\n{\r\n\"Task Name\":\"a\\\"b\\\\c\td\ne\"\r\n}\r\n\r\n]\r\n");
    }

    // ---- HTML: no links, quotes escaped
    {
        TaskRecord r;
        r.cells[10] = L"http://x.test/\"><x-inj a=\"1\">";
        const std::wstring h = BuildReport({r}, {10}, ExportFormat::HtmlHorizontal, opt);
        CHECK(h.find(L"<a href=\"http://x.test") == std::wstring::npos);
        CHECK(h.find(L">http://x.test/&quot;&gt;&lt;x-inj a=&quot;1&quot;&gt;</td>") != std::wstring::npos);
    }

    // ---- hostile sentinels through the markup formats
    std::vector<TaskRecord> hostile;
    for (const auto& h : rews::exports::kHostile) hostile.push_back(Record(h));
    for (const ExportFormat f : {ExportFormat::HtmlHorizontal, ExportFormat::HtmlVertical, ExportFormat::Xml})
        CHECK(!rews::exports::HasRawMarkup(BuildReport(hostile, all, f, opt)));
    {
        const std::wstring xml = BuildReport(hostile, all, ExportFormat::Xml, opt);
        CHECK(NoC0(xml));
        std::vector<TaskRecord> noBreaks;
        for (const auto& h : rews::exports::kHostile)
            if (h.find_first_of(L"\r\n") == std::wstring::npos) noBreaks.push_back(Record(h));
        std::wstring why;
        CHECK(rews::exports::XmlParsesStrictly(ReportBytes(noBreaks, all, ExportFormat::Xml, opt), &why));
        if (!why.empty()) std::wprintf(L"  xml: %s\n", why.c_str());
    }
    {
        std::vector<TaskRecord> plain;
        for (const auto& h : rews::exports::kHostile)
            if (h.find_first_of(L"\r\n\t\x01\x08\x1F") == std::wstring::npos) plain.push_back(Record(h));
        CHECK(rews::exports::JsonParsesStrictly(BuildReport(plain, all, ExportFormat::Json, opt)));
    }

    // ---- ANSI save (the GUI's SaveFileEncoding 1): narrow first, escape after
    if (rews::exports::AnsiCodePageIs1252())
    {
        ExportOptions ansi;
        ansi.encoding = 1;
        for (const ExportFormat f : {ExportFormat::HtmlHorizontal, ExportFormat::HtmlVertical, ExportFormat::Xml})
        {
            const std::string bytes = ReportBytes(hostile, all, f, ansi);
            CHECK(!rews::exports::HasRawMarkup(bytes));
            CHECK(bytes.find("&lt;x-inj&gt;") != std::string::npos);
        }
        CHECK(rews::exports::NarrowAnsi(L"\xFF1Cx-inj\xFF1E", 1252) == "<x-inj>");
    }
    else
    {
        NOTE("ANSI code page is not 1252, the best-fit case was not run");
    }

    // ---- encodings and BOMs
    {
        const std::string csv = ReportBytes({Record(L"a,b")}, {0}, ExportFormat::Csv, opt);
        CHECK(csv == "\xEF\xBB\xBFTask Name\r\n\"a,b\"\r\n");
        CHECK(ReportBytes({}, all, ExportFormat::Text, opt) == "\xFF\xFE");
    }

    CHECK(!WriteReport(L"C:\\rews-missing-2268e63f\\sub\\x.txt", {Record(L"x")}, all, ExportFormat::Text, opt));

    return rews::test::Report("TaskSchedulerViewTests");
}
