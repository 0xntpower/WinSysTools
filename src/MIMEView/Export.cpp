// Export.cpp -- report builders for the five MIMEView save formats.
//
// Every layout follows the original's writer sub_403E9F and its helpers, checked
// byte for byte against the original's own files on the same HKCR (analysis\
// MIMEView.md, F3a pass): the = rule around each text block, the fixed tabular
// widths of the column table at 0x407290 with no header line, and the HTML
// reports with their per-column colour gradients, nobr cells and misspelled
// closing tags. The original is an ANSI build, so every cell is narrowed to the
// ANSI code page before it is escaped and the file is written in that code page.
// The one intended difference is the credit link, which names this project
// instead of the original's mirror.
#include "Export.h"
#include "Columns.h"
#include <windows.h>
#include <algorithm>
#include <cwchar>
#include "../common/Escape.h"
#include "../common/FileOut.h"
#include "../common/UniqueHandle.h"

namespace
{
    const wchar_t* kReportTitle = L"Internet Explorer MIME Types";
    const wchar_t* kHomePage = L"https://github.com/0xntpower/WinSysTools";
    const wchar_t* kProduct = L"MIMEView";
    const wchar_t* kTextRule = L"==================================================\r\n";

    // The column table at 0x407290, one 12-byte record a column: the header
    // width text, the nobr flag (set for all nine) and the tabular width.
    constexpr const wchar_t* kHeaderWidth = L"10%";
    constexpr size_t kTabularWidth[] = {30, 10, 30, 20, 20, 100, 48, 7, 150};
    static_assert(std::size(kTabularWidth) == std::size(kColumns));

    // Colour stops as the original stores them (byte order as printed), at
    // 0x4072FC for the rows of /shtml and at 0x407308 for the values of /sverhtml.
    using Stops = unsigned char[3][3];
    constexpr Stops kRowStops = {{0xE6, 0xE6, 0xFF}, {0xE6, 0xFF, 0xE6}, {0xFF, 0xE6, 0xE6}};
    constexpr Stops kValueStops = {{0xFF, 0xFF, 0xF0}, {0xFF, 0xF0, 0xF0}, {0xF0, 0xF0, 0xFF}};

    // sub_402DDA and sub_405509: the colour of column `index` along the three
    // stops over eight steps (the original passes 8 for its nine columns), each
    // channel interpolated in double and truncated.
    std::wstring Gradient(int index, const Stops& stops)
    {
        constexpr int kSteps = 8;
        constexpr int kStopCount = 3;
        const double t = static_cast<double>(index) / kSteps;
        const double span = kStopCount - 1;
        int seg = static_cast<int>(static_cast<long long>(span * t));
        seg = std::min(seg, kStopCount - 2);
        const double f = (t - seg / span) * span;
        unsigned v[3] = {};
        for (int b = 0; b < 3; ++b)
        {
            const double from = stops[seg][b];
            const double to = stops[seg + 1][b];
            v[b] = static_cast<unsigned char>(static_cast<long long>((to - from) * f + from));
        }
        wchar_t buf[8] = {};
        swprintf_s(buf, L"%2.2X%2.2X%2.2X", v[0], v[1], v[2]);
        return buf;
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
    // already turned any character into the byte that gets written.
    std::wstring cell(const MimeType& m, int c)
    {
        return fromAnsi(rews::ToAnsi(m.column(c), CP_ACP, rews::AnsiMapping::BestFit));
    }

    // The character the ANSI code page shows for byte 0xB0, which sub_40553A
    // writes as the deg entity.
    wchar_t degreeChar()
    {
        static const wchar_t ch = []
        {
            const char b = static_cast<char>(0xB0);
            wchar_t w = 0;
            return ::MultiByteToWideChar(CP_ACP, 0, &b, 1, &w, 1) == 1 ? w : L'\0';
        }();
        return ch;
    }

    // sub_40553A: less-than, greater-than, double quote, ampersand and the 0xB0
    // byte, nothing else.
    std::wstring htmlEscape(const std::wstring& s)
    {
        const wchar_t deg = degreeChar();
        std::wstring out;
        out.reserve(s.size());
        for (wchar_t c : s)
        {
            switch (c)
            {
            case L'<': out += L"&lt;"; break;
            case L'>': out += L"&gt;"; break;
            case L'"': out += L"&quot;"; break;
            case L'&': out += L"&amp;"; break;
            default:
                if (deg != L'\0' && c == deg) out += L"&deg;";
                else out += c;
                break;
            }
        }
        return out;
    }

    // sub_4055B9 and the credit line of sub_4041F4.
    void htmlHeader(std::wstring& out)
    {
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

std::wstring BuildReport(const std::vector<MimeType>& items,
                         const std::vector<int>& columns,
                         ExportFormat format)
{
    std::wstring out;

    switch (format)
    {
    case ExportFormat::Text:
    {
        // A rule, "%-18s: %s" per column, the rule again and an empty line.
        for (const auto& m : items)
        {
            out += kTextRule;
            for (int c : columns)
            {
                std::wstring title = kColumns[c].title;
                title.resize(std::max<size_t>(title.size(), 18), L' ');
                out += title + L": " + cell(m, c) + L"\r\n";
            }
            out += kTextRule;
            out += L"\r\n";
        }
        break;
    }
    case ExportFormat::Tab:
    {
        // No header row, every field (incl. the last) followed by a tab, then CRLF.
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
        // "%-W.Ws " per column with the table's width, no header line.
        for (const auto& m : items)
        {
            for (int c : columns)
            {
                std::wstring v = cell(m, c).substr(0, kTabularWidth[c]);
                v.resize(kTabularWidth[c], L' ');
                out += v + L" ";
            }
            out += L"\r\n";
        }
        break;
    }
    case ExportFormat::HtmlHorizontal:
    {
        htmlHeader(out);
        out += L"<table border=\"1\" cellpadding=\"5\"><tr bgcolor=\"#E0E0E0\">\r\n";
        for (int c : columns)
            out += std::wstring(L"<th width=\"") + kHeaderWidth + L"\">" + kColumns[c].title + L"\r\n";
        for (const auto& m : items)
        {
            out += L"<tr>";
            for (int c : columns)
                out += L"<td bgcolor=#" + Gradient(c, kRowStops) + L"><nobr>&nbsp;" + htmlEscape(cell(m, c)) +
                       L"</norbr> ";
            out += L"\r\n";
        }
        out += L"</table>\r\n\r\n</body></html>";
        break;
    }
    case ExportFormat::HtmlVertical:
    {
        // The template reads width=\"30%\", and sprintf drops the unknown
        // conversion's percent sign, so the original writes width="30".
        htmlHeader(out);
        for (const auto& m : items)
        {
            out += L"<table border=\"1\" cellpadding=\"5\" width=\"80%\">\r\n";
            for (int c : columns)
                out += std::wstring(L"<tr><td bgcolor=#E0E0E0 width=\"30\"><b><nobr>") + kColumns[c].title +
                       L"</nobr></b><td bgcolor=#" + Gradient(c, kValueStops) + L"><nobr>" +
                       htmlEscape(cell(m, c)) + L"&nbsp;</norbr>\r\n";
            out += L"</table><p>\r\n";
        }
        out += L"\r\n</body></html>";
        break;
    }
    }

    return out;
}

std::string EncodeReport(const std::vector<MimeType>& items,
                         const std::vector<int>& columns,
                         ExportFormat format)
{
    return rews::ToAnsi(BuildReport(items, columns, format), CP_ACP, rews::AnsiMapping::BestFit);
}

bool WriteReport(const std::wstring& path,
                 const std::vector<MimeType>& items,
                 const std::vector<int>& columns,
                 ExportFormat format)
{
    // CreateFile and a checked WriteFile, so GetLastError says why a save failed.
    const rews::UniqueFile f{::CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                           FILE_ATTRIBUTE_NORMAL, nullptr)};
    if (!f) return false;
    return WriteReport(f.get(), items, columns, format);
}

bool WriteReport(void* file,
                 const std::vector<MimeType>& items,
                 const std::vector<int>& columns,
                 ExportFormat format)
{
    return rews::WriteAll(static_cast<HANDLE>(file), EncodeReport(items, columns, format));
}

bool FormatFromSwitch(const std::wstring& sw, ExportFormat& out)
{
    if (sw == L"/stext")    { out = ExportFormat::Text;           return true; }
    if (sw == L"/stab")     { out = ExportFormat::Tab;            return true; }
    if (sw == L"/stabular") { out = ExportFormat::Tabular;        return true; }
    if (sw == L"/shtml")    { out = ExportFormat::HtmlHorizontal; return true; }
    if (sw == L"/sverhtml") { out = ExportFormat::HtmlVertical;   return true; }
    return false;
}
