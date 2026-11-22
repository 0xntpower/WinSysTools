// Export.cpp -- report builders for the six VNCPassView save formats.
//
// Every layout below was taken from the original run on seeded synthetic values
// (analysis\VNCPassView.md, 2026-11-22 pass): the ===== line that opens and closes
// each text block, the 30-character tabular columns with no header, and the HTML
// 3.2 report with its unclosed th, tr and td cells. The original is an ANSI build,
// so the report is written in the ANSI code page. The one intended difference is
// the credit link, which names this project instead of nirsoft.net.
#include "Export.h"
#include "Columns.h"
#include "../common/Escape.h"
#include "../common/FileOut.h"
#include "../common/Format.h"
#include <windows.h>
#include <fstream>
#include <algorithm>

namespace
{
    const wchar_t* kReportTitle = L"VNC Passwords";  // STRINGTABLE id 8
    const wchar_t* kHomePage = L"https://github.com/0xntpower/WinSysTools";
    const wchar_t* kProduct = L"VNCPassView";
    const wchar_t* kTextRule = L"==================================================\r\n";
    constexpr size_t kTabularWidth = 30;  // every tabular column, cut and padded

    // The XML element names are the lowercased title with spaces turned into
    // underscores: "Password Type" -> "password_type", "VNC Passwords" -> "vnc_passwords".
    std::wstring xmlTag(const std::wstring& title)
    {
        std::wstring t = title;
        std::transform(t.begin(), t.end(), t.begin(), towlower);
        std::replace(t.begin(), t.end(), L' ', L'_');
        return t;
    }

    std::wstring fromAnsi(const std::string& a)
    {
        if (a.empty()) return {};
        const int n = ::MultiByteToWideChar(CP_ACP, 0, a.data(), static_cast<int>(a.size()), nullptr, 0);
        if (n <= 0) return {};
        std::wstring w(static_cast<size_t>(n), L'\0');
        if (::MultiByteToWideChar(CP_ACP, 0, a.data(), static_cast<int>(a.size()), w.data(), n) != n) return {};
        return w;
    }

    // A cell as the ANSI original holds it: narrowed first, so best fit has
    // already turned any character into the byte that gets written, and only
    // then escaped (S-M16).
    std::wstring cell(const VncPassword& m, int c)
    {
        return fromAnsi(rews::ToAnsi(m.column(c), CP_ACP, rews::AnsiMapping::BestFit));
    }

    std::wstring htmlCell(const VncPassword& m, int c)
    {
        const std::wstring v = rews::EscapeHtml(cell(m, c), rews::Quotes::Escape);
        return v.empty() ? std::wstring(L"&nbsp;") : v;
    }

    void htmlHeader(std::wstring& out)
    {
        out += L"<!DOCTYPE HTML PUBLIC \"-//W3C//DTD HTML 3.2 Final//EN\">\r\n";
        out += L"<html><head><title>";
        out += kReportTitle;
        out += L"</title></head>\r\n<body>\r\n <h3>";
        out += kReportTitle;
        out += L"</h3>\r\n<br><h4>Created by using <a href=\"";
        out += kHomePage;
        out += L"\" target=\"newwin\">";
        out += kProduct;
        out += L"</a></h4><p>";
    }
}

std::wstring BuildReport(const std::vector<VncPassword>& items,
                         const std::vector<int>& columns,
                         ExportFormat format)
{
    std::wstring out;

    switch (format)
    {
    case ExportFormat::Text:
    {
        for (const auto& m : items)
        {
            out += kTextRule;
            for (int c : columns)
                out += rews::FormatW(L"%-18s: %s\r\n", kColumns[c].title, cell(m, c).c_str());
            out += kTextRule;
            out += L"\r\n";
        }
        break;
    }
    case ExportFormat::Tab:
    {
        for (const auto& m : items)
        {
            for (int c : columns)
                out += cell(m, c) + L"\t";
            out += L"\r\n";
        }
        break;
    }
    case ExportFormat::Tabular:
    {
        for (const auto& m : items)
        {
            for (int c : columns)
            {
                std::wstring v = cell(m, c).substr(0, kTabularWidth);
                v.resize(kTabularWidth, L' ');
                out += v + L" ";
            }
            out += L"\r\n";
        }
        break;
    }
    case ExportFormat::HtmlHorizontal:
    {
        htmlHeader(out);
        out += L"<table border=\"1\" cellpadding=\"5\"><tr bgcolor=\"E0E0E0\">\r\n";
        for (int c : columns)
            out += std::wstring(L"<th>") + kColumns[c].title + L"\r\n";
        for (const auto& m : items)
        {
            out += L"<tr>";
            for (int c : columns)
                out += L"<td bgcolor=#FFFFFF nowrap>" + htmlCell(m, c);
            out += L"\r\n";
        }
        out += L"</table>\r\n\r\n</body></html>";
        break;
    }
    case ExportFormat::HtmlVertical:
    {
        htmlHeader(out);
        for (const auto& m : items)
        {
            out += L"<table border=\"1\" cellpadding=\"5\">\r\n";
            for (int c : columns)
                out += std::wstring(L"<tr><td bgcolor=\"E0E0E0\" nowrap><b>") + kColumns[c].title +
                       L"</b><td bgcolor=#FFFFFF nowrap>" + htmlCell(m, c) + L"\r\n";
            out += L"</table><p>\r\n";
        }
        out += L"\r\n</body></html>";
        break;
    }
    case ExportFormat::Xml:
    {
        // Matches the original: ISO-8859-1 declaration (with its double space) and a
        // root element named after the report title ("vnc_passwords"). C0 controls
        // other than tab, CR and LF are dropped, since XML 1.0 cannot carry them.
        std::wstring root = xmlTag(kReportTitle);
        out += L"<?xml version=\"1.0\"  encoding=\"ISO-8859-1\" ?>\r\n";
        out += L"<" + root + L">\r\n";
        for (const auto& m : items)
        {
            out += L"<item>\r\n";
            for (int c : columns)
            {
                std::wstring tag = xmlTag(kColumns[c].title);
                out += L"<" + tag + L">" +
                       rews::EscapeXml(cell(m, c), rews::Quotes::Escape, rews::Controls::DropC0) +
                       L"</" + tag + L">\r\n";
            }
            out += L"</item>\r\n";
        }
        out += L"</" + root + L">\r\n";
        break;
    }
    }

    return out;
}

std::string EncodeReport(const std::vector<VncPassword>& items,
                         const std::vector<int>& columns,
                         ExportFormat format)
{
    return rews::ToAnsi(BuildReport(items, columns, format), CP_ACP, rews::AnsiMapping::BestFit);
}

bool WriteReport(const std::wstring& path,
                 const std::vector<VncPassword>& items,
                 const std::vector<int>& columns,
                 ExportFormat format)
{
    std::ofstream f(path, std::ios::binary);
    if (!f) return false;
    const std::string bytes = EncodeReport(items, columns, format);
    f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    return rews::FlushOk(f);
}

// The original matches the switches without regard to case (/STAB saves too).
bool FormatFromSwitch(const std::wstring& sw, ExportFormat& out)
{
    const wchar_t* s = sw.c_str();
    if (_wcsicmp(s, L"/stext") == 0)    { out = ExportFormat::Text;           return true; }
    if (_wcsicmp(s, L"/stab") == 0)     { out = ExportFormat::Tab;            return true; }
    if (_wcsicmp(s, L"/stabular") == 0) { out = ExportFormat::Tabular;        return true; }
    if (_wcsicmp(s, L"/shtml") == 0)    { out = ExportFormat::HtmlHorizontal; return true; }
    if (_wcsicmp(s, L"/sverhtml") == 0) { out = ExportFormat::HtmlVertical;   return true; }
    if (_wcsicmp(s, L"/sxml") == 0)     { out = ExportFormat::Xml;            return true; }
    return false;
}
