// Export.cpp -- report builders for the SimpleWMIView save formats.
//
// Structure follows the original's output. The exact tab / csv / text layouts
// were confirmed by running the original binary. Encoding honours the Save File
// Encoding option (Default is UTF-16LE with a BOM, matching the original).
#include "Export.h"
#include "../common/Escape.h"
#include "../common/FileOut.h"
#include <windows.h>
#include <fstream>
#include <cstdio>
#include <algorithm>
#include <io.h>
#include <fcntl.h>

namespace
{
    const wchar_t* kAppName = L"SimpleWMIView";
    const wchar_t* kReportTitle = L"WMI Data";
    const wchar_t* kHomePage = L"https://github.com/0xntpower/WinSysTools";
    constexpr size_t kTabularWidth = 51;

    void htmlHead(std::wstring& out)
    {
        out += L"<!DOCTYPE HTML PUBLIC \"-//W3C//DTD HTML 3.2 Final//EN\">\r\n<html><head><title>";
        out += kReportTitle;
        out += L"</title></head>\r\n<body>\r\n <h3>";
        out += kReportTitle;
        out += L"</h3>\r\n<br><h4>Created by using <a href=\"";
        out += kHomePage;
        out += L"\" target=\"newwin\">";
        out += kAppName;
        out += L"</a></h4><p>";
    }

    std::vector<int> effectiveColumns(const WmiResult& res, const ExportOptions& opt)
    {
        if (!opt.columns.empty())
        {
            return opt.columns;
        }
        std::vector<int> all;
        for (int i = 0; i < (int)res.columns.size(); ++i)
        {
            all.push_back(i);
        }
        return all;
    }

    std::wstring cellText(const WmiResult&, const WmiRow& r, int col, const DisplayOptions& d)
    {
        if (col < 0 || col >= static_cast<int>(r.cells.size()))
        {
            return {};
        }
        return r.cells[static_cast<size_t>(col)].text(d);
    }

    // The original escapes & < > and the double quote in its HTML and XML.
    std::wstring htmlEscape(const std::wstring& s)
    {
        return rews::EscapeHtml(s, rews::Quotes::Escape);
    }

    // A data cell: the escaped text, or a non-breaking space when empty.
    std::wstring htmlCell(const std::wstring& s)
    {
        return s.empty() ? std::wstring(L"&nbsp;") : htmlEscape(s);
    }

    std::wstring csvField(const std::wstring& s)
    {
        return rews::CsvField(s);
    }

    std::wstring fromAnsi(const std::string& s)
    {
        if (s.empty())
        {
            return {};
        }
        const int n = ::MultiByteToWideChar(CP_ACP, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
        if (n <= 0)
        {
            return {};
        }
        std::wstring out(static_cast<size_t>(n), L'\0');
        if (::MultiByteToWideChar(CP_ACP, 0, s.data(), static_cast<int>(s.size()), out.data(), n) != n)
        {
            return {};
        }
        return out;
    }

    // For an ANSI file every text cell takes the code page's form first, so a
    // best-fit character such as a fullwidth less-than sign is escaped like the
    // real one (S-M16). The final narrowing is then exact.
    WmiResult narrowedCells(const WmiResult& res)
    {
        WmiResult out = res;
        for (auto& col : out.columns)
        {
            col.name = fromAnsi(rews::ToAnsi(col.name, CP_ACP, rews::AnsiMapping::BestFit));
        }
        for (auto& row : out.rows)
        {
            for (auto& cell : row.cells)
            {
                if (cell.kind == Cell::Str)
                {
                    cell.str = fromAnsi(rews::ToAnsi(cell.str, CP_ACP, rews::AnsiMapping::BestFit));
                }
            }
        }
        return out;
    }

    // XML element name from a column name: lowercase, spaces -> underscore.
    std::wstring slug(const std::wstring& name)
    {
        std::wstring out;
        for (wchar_t c : name)
        {
            if (c == L' ')
            {
                out += L'_';
            }
            else if (c >= L'A' && c <= L'Z')
            {
                out += (wchar_t)(c - L'A' + L'a');
            }
            else
            {
                out += c;
            }
        }
        return out.empty() ? L"field" : out;
    }

} // namespace

std::wstring BuildReport(const WmiResult& res, ExportFormat format, const ExportOptions& opt)
{
    const DisplayOptions& d = opt.display;
    std::vector<int> cols = effectiveColumns(res, opt);
    std::wstring out;

    switch (format)
    {
    case ExportFormat::Text:
    {
        // Each record is bracketed by a 50-'=' rule and followed by a blank
        // line. Field names are left-justified to a minimum width of 18 (names
        // longer than 18 are not truncated), then ": ".
        const std::wstring sep(50, L'=');
        for (const auto& r : res.rows)
        {
            out += sep + L"\r\n";
            for (int c : cols)
            {
                std::wstring name = res.columns[c].name;
                name.resize(std::max<size_t>(name.size(), 18), L' ');
                out += name + L": " + cellText(res, r, c, d) + L"\r\n";
            }
            out += sep + L"\r\n\r\n";
        }
        break;
    }
    case ExportFormat::Tab:
    {
        // Header row of column names, then one tab-separated row per record
        // (no trailing tab, matching v1.55 and later).
        for (size_t i = 0; i < cols.size(); ++i)
        {
            if (i)
            {
                out += L'\t';
            }
            out += res.columns[cols[i]].name;
        }
        out += L"\r\n";
        for (const auto& r : res.rows)
        {
            for (size_t i = 0; i < cols.size(); ++i)
            {
                if (i)
                {
                    out += L'\t';
                }
                out += cellText(res, r, cols[i], d);
            }
            out += L"\r\n";
        }
        break;
    }
    case ExportFormat::Tabular:
    {
        // As the original: no header line, every column 51 characters wide, each
        // cell cut to 50 and padded. Each cell is formatted once (N-L1).
        for (const auto& r : res.rows)
        {
            for (size_t i = 0; i < cols.size(); ++i)
            {
                std::wstring v = cellText(res, r, cols[i], d);
                if (v.size() > kTabularWidth - 1)
                {
                    v.resize(kTabularWidth - 1);
                }
                v.resize(kTabularWidth, L' ');
                out += v;
            }
            out += L"\r\n";
        }
        break;
    }
    case ExportFormat::Csv:
    {
        for (size_t i = 0; i < cols.size(); ++i)
        {
            out += csvField(res.columns[cols[i]].name) + (i + 1 < cols.size() ? L"," : L"");
        }
        out += L"\r\n";
        for (const auto& r : res.rows)
        {
            for (size_t i = 0; i < cols.size(); ++i)
            {
                out += csvField(cellText(res, r, cols[i], d)) + (i + 1 < cols.size() ? L"," : L"");
            }
            out += L"\r\n";
        }
        break;
    }
    case ExportFormat::HtmlHorizontal:
    {
        // The original's layout, captured on Win32_Service (regress.cases.psd1).
        htmlHead(out);
        out += L"<table border=\"1\" cellpadding=\"5\"><tr bgcolor=\"E0E0E0\">\r\n";
        for (int c : cols)
        {
            out += L"<th>" + htmlEscape(res.columns[c].name) + L"\r\n";
        }
        for (const auto& r : res.rows)
        {
            out += L"<tr>";
            for (int c : cols)
            {
                out += L"<td bgcolor=#FFFFFF>" + htmlCell(cellText(res, r, c, d));
            }
            out += L"\r\n";
        }
        out += L"</table>\r\n\r\n</body></html>";
        break;
    }
    case ExportFormat::HtmlVertical:
    {
        htmlHead(out);
        for (const auto& r : res.rows)
        {
            out += L"<table border=\"1\" cellpadding=\"5\">\r\n";
            for (int c : cols)
            {
                out += L"<tr><td bgcolor=\"E0E0E0\" nowrap><b>" + htmlEscape(res.columns[c].name) +
                       L"</b><td bgcolor=#FFFFFF>" + htmlCell(cellText(res, r, c, d)) + L"\r\n";
            }
            out += L"</table><p>\r\n";
        }
        out += L"\r\n</body></html>";
        break;
    }
    case ExportFormat::Xml:
    {
        out += L"<?xml version=\"1.0\" ?>\r\n<wmi_data>\r\n";
        for (const auto& r : res.rows)
        {
            out += L"<item>\r\n";
            for (int c : cols)
            {
                std::wstring tag = slug(res.columns[c].name);
                // C0 controls other than tab, CR and LF are dropped (S-L10).
                out += L"<" + tag + L">" +
                       rews::EscapeXml(cellText(res, r, c, d), rews::Quotes::Escape, rews::Controls::DropC0) +
                       L"</" + tag + L">\r\n";
            }
            out += L"</item>\r\n";
        }
        out += L"</wmi_data>\r\n";
        break;
    }
    case ExportFormat::Json:
    {
        // The original escapes the double quote and the backslash.
        out += L"[\r\n\r\n";
        for (size_t ri = 0; ri < res.rows.size(); ++ri)
        {
            out += L"{\r\n";
            for (size_t i = 0; i < cols.size(); ++i)
            {
                std::wstring esc;
                for (wchar_t ch : cellText(res, res.rows[ri], cols[i], d))
                {
                    if (ch == L'"' || ch == L'\\')
                    {
                        esc += L'\\';
                    }
                    esc += ch;
                }
                out += L"\"" + res.columns[cols[i]].name + L"\":\"" + esc + L"\"" +
                       (i + 1 < cols.size() ? L",\r\n" : L"\r\n");
            }
            out += L"}\r\n";
            if (ri + 1 < res.rows.size())
            {
                out += L",\r\n";
            }
        }
        out += L"\r\n]\r\n";
        break;
    }
    }
    return out;
}

std::string ReportBytes(const WmiResult& res, ExportFormat format, const ExportOptions& opt)
{
    // Encoding. The original's Default is UTF-16LE with a BOM for every format
    // except the comma-delimited file, which defaults to ANSI with no BOM.
    // ANSI and UTF-8 are byte streams, Unicode is UTF-16LE with a BOM.
    int enc = opt.encoding;
    bool utf16 = false;
    if (enc == Enc_Default)
    {
        utf16 = (format != ExportFormat::Csv);
    }
    else
    {
        utf16 = (enc == Enc_Unicode);
    }
    if (enc == Enc_Default && format == ExportFormat::Csv)
    {
        enc = Enc_Ansi;
    }

    if (utf16)
    {
        const std::wstring body = BuildReport(res, format, opt);
        std::string bytes("\xFF\xFE");
        bytes.append(reinterpret_cast<const char*>(body.data()), body.size() * sizeof(wchar_t));
        return bytes;
    }
    if (enc == Enc_Utf8)
    {
        return std::string("\xEF\xBB\xBF") +
               rews::ToAnsi(BuildReport(res, format, opt), CP_UTF8, rews::AnsiMapping::BestFit);
    }
    // ANSI: narrow every cell first, then build and narrow the report.
    return rews::ToAnsi(BuildReport(narrowedCells(res), format, opt), CP_ACP, rews::AnsiMapping::BestFit);
}

bool WriteReport(const std::wstring& path, const WmiResult& res, ExportFormat format, const ExportOptions& opt)
{
    const std::string bytes = ReportBytes(res, format, opt);

    if (path.empty())
    {
        // Send to stdout (binary), as the original does with an empty filename.
        const int fd = _fileno(stdout);
        if (fd < 0 || _setmode(fd, _O_BINARY) == -1)
        {
            return false;
        }
        return fwrite(bytes.data(), 1, bytes.size(), stdout) == bytes.size();
    }

    std::ofstream f(path, std::ios::binary);
    if (!f)
    {
        return false;
    }
    f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    return rews::FlushOk(f);
}

bool FormatFromSwitch(const std::wstring& sw, ExportFormat& out)
{
    if (_wcsicmp(sw.c_str(), L"/stext") == 0)
    {
        out = ExportFormat::Text;
        return true;
    }
    if (_wcsicmp(sw.c_str(), L"/stab") == 0)
    {
        out = ExportFormat::Tab;
        return true;
    }
    if (_wcsicmp(sw.c_str(), L"/stabular") == 0)
    {
        out = ExportFormat::Tabular;
        return true;
    }
    if (_wcsicmp(sw.c_str(), L"/scomma") == 0)
    {
        out = ExportFormat::Csv;
        return true;
    }
    if (_wcsicmp(sw.c_str(), L"/shtml") == 0)
    {
        out = ExportFormat::HtmlHorizontal;
        return true;
    }
    if (_wcsicmp(sw.c_str(), L"/sverhtml") == 0)
    {
        out = ExportFormat::HtmlVertical;
        return true;
    }
    if (_wcsicmp(sw.c_str(), L"/sxml") == 0)
    {
        out = ExportFormat::Xml;
        return true;
    }
    if (_wcsicmp(sw.c_str(), L"/sjson") == 0)
    {
        out = ExportFormat::Json;
        return true;
    }
    return false;
}
