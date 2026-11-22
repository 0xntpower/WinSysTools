// Export.cpp -- report builders for the OutlookAttachView save formats, matching
// the original's output. OutlookAttachView uses the older HTML template
// (an HTML 3.2 doctype with a bgcolor table, not the CSS mytable template) and
// the slug-tag XML template. The text, tab, tabular, HTML and XML reports are
// UTF-16LE with a BOM. Only the CSV report defaults to UTF-8 with a BOM. The
// SaveFileEncoding option can force ANSI, UTF-16 or UTF-8 for every format.
#include "Export.h"
#include "Columns.h"
#include <windows.h>
#include <algorithm>
#include "../common/Escape.h"
#include "../common/FileOut.h"
#include "../common/UniqueHandle.h"

namespace
{
    const wchar_t* kReportTitle = L"Outlook Attachments";
    const wchar_t* kCredit = L"Created by using";
    const wchar_t* kProduct = L"OutlookAttachView";
    const wchar_t* kHomePage = L"https://github.com/0xntpower/WinSysTools";

    // Element content: & < > only, as the original escapes it.
    std::wstring esc(const std::wstring& s)
    {
        return rews::EscapeHtml(s, rews::Quotes::Keep);
    }

    // XML 1.0 cannot hold C0 controls other than tab, CR and LF, so XML cells drop
    // them (S-L10, lead decision). HTML keeps them, as the original does.
    std::wstring xmlEsc(const std::wstring& s)
    {
        return rews::EscapeXml(s, rews::Quotes::Keep, rews::Controls::DropC0);
    }

    std::wstring csvField(const std::wstring& s)
    {
        return rews::CsvField(s);
    }

    // Slug a title the way the original does: lower-case and replace space,
    // backslash, slash and parentheses with an underscore.
    std::wstring slug(const std::wstring& title)
    {
        std::wstring out;
        for (wchar_t c : title)
        {
            if (c == L' ' || c == L'\\' || c == L'/' || c == L'(' || c == L')') out += L'_';
            else if (c >= L'A' && c <= L'Z') out += (wchar_t)(c - L'A' + L'a');
            else out += c;
        }
        return out;
    }

    std::string toMulti(const std::wstring& w, UINT cp)
    {
        return rews::ToAnsi(w, cp, rews::AnsiMapping::BestFit);
    }

    // The ANSI encoding narrows the whole report at the end. A cell is passed through
    // the code page first, so whatever best fit turns into markup (a fullwidth
    // less-than sign becomes '<') is already there when the escaper runs (S-M16).
    // Every other character comes out as the same byte as before.
    std::wstring viaAnsi(const std::wstring& w)
    {
        const std::string a = toMulti(w, CP_ACP);
        if (a.empty()) return {};
        const int n = ::MultiByteToWideChar(CP_ACP, 0, a.data(), static_cast<int>(a.size()), nullptr, 0);
        if (n <= 0) return {};
        std::wstring out(static_cast<size_t>(n), L'\0');
        if (::MultiByteToWideChar(CP_ACP, 0, a.data(), static_cast<int>(a.size()), out.data(), n) != n) return {};
        return out;
    }

    // The bytes of a report in its encoding: an explicit SaveFileEncoding, otherwise
    // CSV is UTF-8 with a BOM and every other format UTF-16LE with a BOM.
    std::string EncodeReport(const std::vector<AttachRecord>& items, const std::vector<int>& columns,
                             ExportFormat format, const ExportOptions& opt)
    {
        int enc = opt.encoding;
        if (enc == 0) enc = (format == ExportFormat::Csv) ? 3 : 2;
        if (enc == 2) // UTF-16LE + BOM
        {
            const std::wstring body = BuildReport(items, columns, format, opt);
            std::string out("\xFF\xFE", 2);
            out.append(reinterpret_cast<const char*>(body.data()), body.size() * sizeof(wchar_t));
            return out;
        }
        if (enc == 3) // UTF-8 + BOM
            return std::string("\xEF\xBB\xBF", 3) + toMulti(BuildReport(items, columns, format, opt), CP_UTF8);
        std::vector<AttachRecord> mapped = items; // ANSI
        for (AttachRecord& r : mapped)
            for (std::wstring& cell : r.cells) cell = viaAnsi(cell);
        return toMulti(BuildReport(mapped, columns, format, opt), CP_ACP);
    }
}

std::wstring BuildReport(const std::vector<AttachRecord>& items,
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
                if (name.size() < 18) name.resize(18, L' ');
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
        auto pad = [](std::wstring s, size_t w) { if (s.size() < w) s.resize(w, L' '); return s + L" "; };
        std::vector<size_t> w;
        for (int c : columns) w.push_back(std::max<size_t>(wcslen(kColumns[c].title), 12));
        if (opt.addHeaderLine)
        {
            for (size_t i = 0; i < columns.size(); ++i) out += pad(kColumns[columns[i]].title, w[i]);
            out += L"\r\n";
        }
        for (const auto& it : items)
        {
            for (size_t i = 0; i < columns.size(); ++i) out += pad(it.column(columns[i]), w[i]);
            out += L"\r\n";
        }
        break;
    }
    case ExportFormat::Csv:
    {
        if (opt.addHeaderLine)
        {
            for (size_t i = 0; i < columns.size(); ++i)
                out += csvField(kColumns[columns[i]].title) + (i + 1 < columns.size() ? L"," : L"");
            out += L"\r\n";
        }
        for (const auto& it : items)
        {
            for (size_t i = 0; i < columns.size(); ++i)
                out += csvField(it.column(columns[i])) + (i + 1 < columns.size() ? L"," : L"");
            out += L"\r\n";
        }
        break;
    }
    case ExportFormat::HtmlHorizontal:
    {
        out += L"<!DOCTYPE HTML PUBLIC \"-//W3C//DTD HTML 3.2 Final//EN\">\r\n";
        out += L"<html><head><title>"; out += kReportTitle; out += L"</title></head>\r\n<body>\r\n <h3>";
        out += kReportTitle; out += L"</h3>\r\n";
        out += L"<br><h4>"; out += kCredit; out += L" <a href=\""; out += kHomePage;
        out += L"\" target=\"newwin\">"; out += kProduct; out += L"</a></h4><p>";
        out += L"<table border=\"1\" cellpadding=\"5\"><tr>\r\n";
        for (int c : columns)
            out += L"<th width=\"" + std::to_wstring(kColumns[c].htmlWidth) + L"\">" + kColumns[c].title + L"\r\n";
        for (const auto& it : items)
        {
            out += L"<tr>";
            for (int c : columns)
            {
                std::wstring v = esc(it.column(c));
                if (v.empty()) v = L"&nbsp;";
                out += L"<td bgcolor=#FFFFFF nowrap>" + v;
            }
            out += L"\r\n";
        }
        out += L"</table>\r\n</body></html>";
        break;
    }
    case ExportFormat::HtmlVertical:
    {
        out += L"<!DOCTYPE HTML PUBLIC \"-//W3C//DTD HTML 3.2 Final//EN\">\r\n";
        out += L"<html><head><title>"; out += kReportTitle; out += L"</title></head>\r\n<body>\r\n <h3>";
        out += kReportTitle; out += L"</h3>\r\n";
        out += L"<br><h4>"; out += kCredit; out += L" <a href=\""; out += kHomePage;
        out += L"\" target=\"newwin\">"; out += kProduct; out += L"</a></h4><p>";
        for (const auto& it : items)
        {
            out += L"<table border=\"1\" cellpadding=\"5\">\r\n";
            for (int c : columns)
            {
                std::wstring v = esc(it.column(c));
                if (v.empty()) v = L"&nbsp;";
                out += L"<tr><td nowrap><b>" + std::wstring(kColumns[c].title) +
                       L"</b><td bgcolor=#FFFFFF nowrap>" + v + L"\r\n";
            }
            out += L"</table><br>\r\n";
        }
        out += L"</body></html>";
        break;
    }
    case ExportFormat::Xml:
    {
        out += L"<?xml version=\"1.0\" ?>\r\n";
        out += L"<" + slug(kReportTitle) + L">\r\n";
        for (const auto& it : items)
        {
            out += L"<item>\r\n";
            for (int c : columns)
            {
                std::wstring tag = slug(kColumns[c].title);
                out += L"<" + tag + L">" + xmlEsc(it.column(c)) + L"</" + tag + L">\r\n";
            }
            out += L"</item>\r\n";
        }
        out += L"</" + slug(kReportTitle) + L">\r\n";
        break;
    }
    }

    return out;
}

bool WriteReport(const std::wstring& path,
                 const std::vector<AttachRecord>& items,
                 const std::vector<int>& columns,
                 ExportFormat format,
                 const ExportOptions& opt)
{
    // CreateFile and a checked WriteFile (Q-M13), so GetLastError says why a save failed.
    const rews::UniqueFile f{::CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                           FILE_ATTRIBUTE_NORMAL, nullptr)};
    if (!f) return false;
    return WriteReport(f.get(), items, columns, format, opt);
}

bool WriteReport(void* file,
                 const std::vector<AttachRecord>& items,
                 const std::vector<int>& columns,
                 ExportFormat format,
                 const ExportOptions& opt)
{
    return rews::WriteAll(static_cast<HANDLE>(file), EncodeReport(items, columns, format, opt));
}

bool FormatFromSwitch(const std::wstring& sw, ExportFormat& out)
{
    if (_wcsicmp(sw.c_str(), L"/stext") == 0)    { out = ExportFormat::Text;           return true; }
    if (_wcsicmp(sw.c_str(), L"/stab") == 0)     { out = ExportFormat::Tab;            return true; }
    if (_wcsicmp(sw.c_str(), L"/stabular") == 0) { out = ExportFormat::Tabular;        return true; }
    if (_wcsicmp(sw.c_str(), L"/scomma") == 0)   { out = ExportFormat::Csv;            return true; }
    if (_wcsicmp(sw.c_str(), L"/shtml") == 0)    { out = ExportFormat::HtmlHorizontal; return true; }
    if (_wcsicmp(sw.c_str(), L"/sverhtml") == 0) { out = ExportFormat::HtmlVertical;   return true; }
    if (_wcsicmp(sw.c_str(), L"/sxml") == 0)     { out = ExportFormat::Xml;            return true; }
    return false;
}
