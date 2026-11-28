// Export.cpp -- report builders for the TaskSchedulerView save formats, matching
// the original's output (field order, structure and encoding), checked byte for
// byte by tests\TaskSchedulerViewTests\regress.cases.psd1. The text, tab,
// tabular, HTML, XML and JSON reports are UTF-16LE with a BOM. Only the CSV
// report is UTF-8 with a BOM. The SaveFileEncoding option can force ANSI,
// UTF-16 or UTF-8 for every format.
#include "Export.h"
#include "Columns.h"
#include "../common/Escape.h"
#include "../common/FileOut.h"
#include <windows.h>
#include <fstream>
#include <algorithm>

namespace
{
    const wchar_t* kReportTitle = L"Tasks List";
    const wchar_t* kHomePage = L"https://github.com/0xntpower/WinSysTools";
    const wchar_t* kProduct = L"TaskSchedulerView";

    // /stabular cell widths, measured from the original one column at a time:
    // every cell is cut to width-1 characters and padded to width.
    constexpr size_t kTabularNarrow = 21;
    constexpr size_t kTabularWide = 51;

    size_t tabularWidth(int col)
    {
        switch (col)
        {
        case 24: case 25: case 26: case 27: case 34: case 35: case 36: return kTabularWide;
        default: return kTabularNarrow;
        }
    }

    // The original escapes & < > and the double quote in HTML and XML.
    std::wstring esc(const std::wstring& s)
    {
        return rews::EscapeHtml(s, rews::Quotes::Escape);
    }

    // The original escapes the double quote and the backslash.
    std::wstring jsonEscape(const std::wstring& s)
    {
        std::wstring out;
        out.reserve(s.size());
        for (wchar_t c : s)
        {
            if (c == L'"' || c == L'\\') out += L'\\';
            out += c;
        }
        return out;
    }

    std::wstring nlToBr(const std::wstring& s)
    {
        std::wstring out;
        for (size_t i = 0; i < s.size(); ++i)
        {
            if (s[i] == L'\r' && i + 1 < s.size() && s[i + 1] == L'\n') { out += L"<br>"; ++i; }
            else if (s[i] == L'\r' || s[i] == L'\n') out += L"<br>";
            else out += s[i];
        }
        return out;
    }

    // A cell's escaped text. The original makes no links, a URL is plain text
    // (synthetic task with an http Author, 2026-11-22), so no href is written.
    std::wstring htmlCell(const std::wstring& raw)
    {
        std::wstring e = nlToBr(esc(raw));
        return e.empty() ? std::wstring(L"&nbsp;") : e;
    }

    std::wstring slug(const std::wstring& title)
    {
        std::wstring out;
        for (wchar_t c : title)
        {
            if (c == L' ') out += L'_';
            else if (c >= L'A' && c <= L'Z') out += static_cast<wchar_t>(c - L'A' + L'a');
            else out += c;
        }
        return out;
    }

    std::wstring fromMulti(const std::string& s, UINT cp)
    {
        if (s.empty()) return {};
        const int n = ::MultiByteToWideChar(cp, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
        if (n <= 0) return {};
        std::wstring out(static_cast<size_t>(n), L'\0');
        if (::MultiByteToWideChar(cp, 0, s.data(), static_cast<int>(s.size()), out.data(), n) != n) return {};
        return out;
    }

    // For an ANSI file, every cell takes the code page's form first, so best-fit
    // characters such as a fullwidth less-than sign are escaped like the real
    // ones (S-M16). The final narrowing is then exact.
    std::vector<TaskRecord> narrowedCells(const std::vector<TaskRecord>& items, UINT cp)
    {
        std::vector<TaskRecord> out = items;
        for (auto& r : out)
            for (auto& cell : r.cells)
                cell = fromMulti(rews::ToAnsi(cell, cp, rews::AnsiMapping::BestFit), cp);
        return out;
    }

    void htmlHead(std::wstring& out)
    {
        out += L"<!doctype html>\r\n";
        out += L"<html><head><title>"; out += kReportTitle; out += L"</title><style>\r\n";
        out += L".mytable  { border: 1px groove}\r\n";
        out += L".mytable  td {padding: 5px ; border: 1px groove}\r\n";
        out += L".mytable th {padding: 10px; border: 1px groove;}\r\n";
        out += L"</style></head>\r\n<body>\r\n <h3>"; out += kReportTitle; out += L"</h3>\r\n";
        out += L"<br/><h4>Created by using <a href=\""; out += kHomePage;
        out += L"\" target=\"newwin\">"; out += kProduct; out += L"</a></h4><p/>";
    }
}

std::wstring BuildReport(const std::vector<TaskRecord>& items,
                         const std::vector<int>& columns,
                         ExportFormat format,
                         const ExportOptions& opt)
{
    std::wstring out;

    switch (format)
    {
    case ExportFormat::Text:
    {
        const std::wstring sep(50, L'=');
        for (const auto& it : items)
        {
            out += sep + L"\r\n";
            for (int c : columns)
            {
                std::wstring name = kColumns[c].title;
                name.resize(std::max<size_t>(name.size(), 18), L' ');
                out += name + L": " + it.column(c) + L"\r\n";
            }
            out += sep + L"\r\n\r\n";
        }
        break;
    }
    case ExportFormat::Tab:
    {
        if (opt.addHeaderLine)
        {
            for (size_t i = 0; i < columns.size(); ++i)
                out += std::wstring(kColumns[columns[i]].title) + (i + 1 < columns.size() ? L"\t" : L"");
            out += L"\r\n";
        }
        for (const auto& it : items)
        {
            for (size_t i = 0; i < columns.size(); ++i)
                out += it.column(columns[i]) + (i + 1 < columns.size() ? L"\t" : L"");
            out += L"\r\n";
        }
        break;
    }
    case ExportFormat::Tabular:
    {
        // No header line, as the original, whatever AddExportHeaderLine says.
        for (const auto& it : items)
        {
            for (int c : columns)
            {
                const size_t w = tabularWidth(c);
                std::wstring v = it.column(c);
                if (v.size() > w - 1) v.resize(w - 1);
                v.resize(w, L' ');
                out += v;
            }
            out += L"\r\n";
        }
        break;
    }
    case ExportFormat::Csv:
    {
        if (opt.addHeaderLine)
        {
            for (size_t i = 0; i < columns.size(); ++i)
                out += rews::CsvField(kColumns[columns[i]].title) + (i + 1 < columns.size() ? L"," : L"");
            out += L"\r\n";
        }
        for (const auto& it : items)
        {
            for (size_t i = 0; i < columns.size(); ++i)
                out += rews::CsvField(it.column(columns[i])) + (i + 1 < columns.size() ? L"," : L"");
            out += L"\r\n";
        }
        break;
    }
    case ExportFormat::HtmlHorizontal:
    {
        htmlHead(out);
        out += L"<table class=\"mytable\"><tr style=\"background-color:#E0E0E0;\">\r\n";
        for (int c : columns)
            out += L"<th>" + std::wstring(kColumns[c].title) + L"</th>\r\n";
        // The original closes only the header row here. Data <tr> elements are
        // left open (one </tr> prefixes the first data row), matching its output.
        out += L"</tr>";
        for (const auto& it : items)
        {
            out += L"<tr>";
            for (int c : columns)
                out += L"<td style=\"background-color:#FFFFFF; white-space: nowrap\">" + htmlCell(it.column(c)) + L"</td>";
            out += L"\r\n";
        }
        out += L"</table>\r\n\r\n</body></html>";
        break;
    }
    case ExportFormat::HtmlVertical:
    {
        htmlHead(out);
        for (const auto& it : items)
        {
            out += L"<table class=\"mytable\">\r\n";
            for (int c : columns)
                out += L"<tr><td style=\"font-weight:700;white-space: nowrap; background-color:#E0E0E0;\">" +
                       std::wstring(kColumns[c].title) +
                       L"</td><td style=\"background-color:#FFFFFF; white-space: nowrap;\">" + htmlCell(it.column(c)) +
                       L"</td></tr>\r\n";
            out += L"</table><p/>\r\n";
        }
        out += L"\r\n</body></html>";
        break;
    }
    case ExportFormat::Xml:
    {
        out += L"<?xml version=\"1.0\" encoding=\"UTF-16\" ?>\r\n<tasks_list>\r\n";
        for (const auto& it : items)
        {
            out += L"<item>\r\n";
            for (int c : columns)
            {
                std::wstring tag = slug(kColumns[c].title);
                // C0 controls other than tab, CR and LF are dropped (S-L10).
                out += L"<" + tag + L">" +
                       nlToBr(rews::EscapeXml(it.column(c), rews::Quotes::Escape, rews::Controls::DropC0)) +
                       L"</" + tag + L">\r\n";
            }
            out += L"</item>\r\n";
        }
        out += L"</tasks_list>\r\n";
        break;
    }
    case ExportFormat::Json:
    {
        out += L"[\r\n\r\n";
        for (size_t r = 0; r < items.size(); ++r)
        {
            out += L"{\r\n";
            for (size_t i = 0; i < columns.size(); ++i)
                out += L"\"" + std::wstring(kColumns[columns[i]].title) + L"\":\"" +
                       jsonEscape(items[r].column(columns[i])) + L"\"" + (i + 1 < columns.size() ? L",\r\n" : L"\r\n");
            out += L"}\r\n";
            if (r + 1 < items.size()) out += L",\r\n";
        }
        out += L"\r\n]\r\n";
        break;
    }
    }

    return out;
}

std::string ReportBytes(const std::vector<TaskRecord>& items,
                        const std::vector<int>& columns,
                        ExportFormat format,
                        const ExportOptions& opt)
{
    // Pick the encoding: honour an explicit SaveFileEncoding, otherwise CSV is
    // UTF-8 with a BOM and every other format is UTF-16LE with a BOM.
    int enc = opt.encoding;
    if (enc == 0) enc = (format == ExportFormat::Csv) ? 3 : 2;

    if (enc == 2)  // UTF-16LE + BOM
    {
        const std::wstring body = BuildReport(items, columns, format, opt);
        std::string out("\xFF\xFE");
        out.append(reinterpret_cast<const char*>(body.data()), body.size() * sizeof(wchar_t));
        return out;
    }
    if (enc == 3)  // UTF-8 + BOM
        return std::string("\xEF\xBB\xBF") + rews::ToAnsi(BuildReport(items, columns, format, opt), CP_UTF8,
                                                            rews::AnsiMapping::BestFit);
    // ANSI: narrow every cell first, then build and narrow the report.
    return rews::ToAnsi(BuildReport(narrowedCells(items, CP_ACP), columns, format, opt), CP_ACP,
                        rews::AnsiMapping::BestFit);
}

bool WriteReport(const std::wstring& path,
                 const std::vector<TaskRecord>& items,
                 const std::vector<int>& columns,
                 ExportFormat format,
                 const ExportOptions& opt)
{
    std::ofstream f(path, std::ios::binary);
    if (!f) return false;
    const std::string bytes = ReportBytes(items, columns, format, opt);
    f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    return rews::FlushOk(f);
}

bool FormatFromSwitch(const std::wstring& sw, ExportFormat& out)
{
    if (sw == L"/stext")    { out = ExportFormat::Text;           return true; }
    if (sw == L"/stab")     { out = ExportFormat::Tab;            return true; }
    if (sw == L"/stabular") { out = ExportFormat::Tabular;        return true; }
    if (sw == L"/shtml")    { out = ExportFormat::HtmlHorizontal; return true; }
    if (sw == L"/sverhtml") { out = ExportFormat::HtmlVertical;   return true; }
    if (sw == L"/sxml")     { out = ExportFormat::Xml;            return true; }
    if (sw == L"/scomma")   { out = ExportFormat::Csv;            return true; }
    if (sw == L"/sjson")    { out = ExportFormat::Json;           return true; }
    return false;
}
