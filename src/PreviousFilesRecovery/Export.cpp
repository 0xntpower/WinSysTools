// Export.cpp -- report builders for the save formats. The framing, header row and
// encoding match the original's /scomma, /stab, /stabular, /sxml and /shtml output
// on an empty result set. Row output has not been compared with a populated
// original export (D-H2). The comma report is UTF-8 with a BOM, every other report
// is UTF-16LE with a BOM, unless SaveFileEncoding forces ANSI, UTF-16 or UTF-8.
//
// Structure seen on the empty result set:
//  - /scomma  header row of titles, fields joined by "," (no trailing comma)
//  - /stab    header row of titles, each field followed by a tab (trailing tab)
//  - /stabular  no header, fixed-width columns
//  - /stext   title: value blocks, one blank line between records
//  - /sxml    <?xml version="1.0" ?> / <files_list> / per-item <tag>value</tag>
//  - /shtml   HTML 3.2 bordered table, <th>Title header cells
#include "Export.h"
#include "../common/Escape.h"
#include "../common/FileOut.h"
#include <windows.h>
#include <fstream>
#include <algorithm>

namespace
{
    const wchar_t* kHomePage = L"https://github.com/0xntpower/WinSysTools";
    const wchar_t* kProduct = L"PreviousFilesRecovery";

    std::wstring xmlEscape(const std::wstring& s)
    {
        std::wstring out;
        out.reserve(s.size());
        for (wchar_t c : s)
        {
            switch (c)
            {
            case L'&':
                out += L"&amp;";
                break;
            case L'<':
                out += L"&lt;";
                break;
            case L'>':
                out += L"&gt;";
                break;
            default:
                out += c;
                break;
            }
        }
        return out;
    }

    // The XML element names are the lowercased title with spaces turned into
    // underscores, so "Item Type" becomes "item_type".
    std::wstring xmlTag(const std::wstring& title)
    {
        std::wstring t = title;
        std::transform(t.begin(), t.end(), t.begin(), towlower);
        std::replace(t.begin(), t.end(), L' ', L'_');
        return t;
    }

    std::wstring csvField(const std::wstring& s)
    {
        if (s.find_first_of(L",\"\r\n") == std::wstring::npos)
        {
            return s;
        }
        std::wstring out = L"\"";
        for (wchar_t c : s)
        {
            if (c == L'"')
            {
                out += L'"';
            }
            out += c;
        }
        out += L'"';
        return out;
    }

    std::string toMulti(const std::wstring& w, UINT cp)
    {
        if (w.empty())
        {
            return {};
        }
        int n = ::WideCharToMultiByte(cp, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
        std::string out(n, '\0');
        ::WideCharToMultiByte(cp, 0, w.data(), (int)w.size(), out.data(), n, nullptr, nullptr);
        return out;
    }
} // namespace

std::wstring BuildReport(const ExportRequest& req, ExportFormat format)
{
    std::wstring out;
    const auto& cols = req.columns;
    auto title = [&](int c)
    {
        return std::wstring(kColumns[c].title);
    };
    auto cell = [&](int r, int c)
    {
        return req.cell(r, c);
    };

    switch (format)
    {
    case ExportFormat::Text:
    {
        // One record per block, each field "title: value" with the title padded to 18.
        for (int r = 0; r < req.rowCount; ++r)
        {
            for (int c : cols)
            {
                std::wstring t = title(c);
                if (t.size() < 18)
                {
                    t.resize(18, L' ');
                }
                out += t + L": " + cell(r, c) + L"\r\n";
            }
            out += L"\r\n";
        }
        break;
    }
    case ExportFormat::Tab:
    {
        // Header plus rows, every field followed by a tab (trailing tab included).
        for (int c : cols)
        {
            out += title(c) + L"\t";
        }
        out += L"\r\n";
        for (int r = 0; r < req.rowCount; ++r)
        {
            for (int c : cols)
            {
                out += cell(r, c) + L"\t";
            }
            out += L"\r\n";
        }
        break;
    }
    case ExportFormat::Comma:
    {
        // Header plus rows, fields joined by a comma (no trailing comma).
        for (size_t i = 0; i < cols.size(); ++i)
        {
            out += (i ? L"," : L"") + csvField(title(cols[i]));
        }
        out += L"\r\n";
        for (int r = 0; r < req.rowCount; ++r)
        {
            for (size_t i = 0; i < cols.size(); ++i)
            {
                out += (i ? L"," : L"") + csvField(cell(r, cols[i]));
            }
            out += L"\r\n";
        }
        break;
    }
    case ExportFormat::Tabular:
    {
        // Fixed per-column character widths from the pixel widths, truncated then padded.
        for (int r = 0; r < req.rowCount; ++r)
        {
            for (int c : cols)
            {
                int w = std::max(10, kColumns[c].width / 7);
                std::wstring v = cell(r, c);
                if ((int)v.size() > w - 1)
                {
                    v.resize(w - 1);
                }
                v.resize(w, L' ');
                out += v;
            }
            out += L"\r\n";
        }
        break;
    }
    case ExportFormat::HtmlHorizontal:
    {
        out += L"<!DOCTYPE HTML PUBLIC \"-//W3C//DTD HTML 3.2 Final//EN\">\r\n";
        out += L"<html><head><title>";
        out += req.reportTitle;
        out += L"</title></head>\r\n";
        out += L"<body>\r\n <h3>";
        out += req.reportTitle;
        out += L"</h3>\r\n";
        out += L"<br><h4>Created by using <a href=\"";
        out += kHomePage;
        out += L"\" target=\"newwin\">";
        out += kProduct;
        out += L"</a></h4><p>";
        out += L"<table border=\"1\" cellpadding=\"5\"><tr bgcolor=\"E0E0E0\">\r\n";
        for (int c : cols)
        {
            out += L"<th>" + xmlEscape(title(c)) + L"\r\n";
        }
        for (int r = 0; r < req.rowCount; ++r)
        {
            out += L"<tr>\r\n";
            for (int c : cols)
            {
                out += L"<td bgcolor=#FFFFFF nowrap>" + xmlEscape(cell(r, c)) + L"\r\n";
            }
        }
        out += L"</table>\r\n\r\n</body></html>";
        break;
    }
    case ExportFormat::HtmlVertical:
    {
        out += L"<!DOCTYPE HTML PUBLIC \"-//W3C//DTD HTML 3.2 Final//EN\">\r\n";
        out += L"<html><head><title>";
        out += req.reportTitle;
        out += L"</title></head>\r\n";
        out += L"<body>\r\n <h3>";
        out += req.reportTitle;
        out += L"</h3>\r\n";
        out += L"<br><h4>Created by using <a href=\"";
        out += kHomePage;
        out += L"\" target=\"newwin\">";
        out += kProduct;
        out += L"</a></h4><p>\r\n";
        for (int r = 0; r < req.rowCount; ++r)
        {
            out += L"<table border=\"1\" cellpadding=\"5\">\r\n";
            for (int c : cols)
            {
                out += L"<tr><td nowrap><b>" + xmlEscape(title(c)) + L"</b><td bgcolor=#FFFFFF nowrap>" +
                       xmlEscape(cell(r, c)) + L"\r\n";
            }
            out += L"</table><br>\r\n";
        }
        out += L"</body></html>";
        break;
    }
    case ExportFormat::Xml:
    {
        std::wstring root = xmlTag(req.reportTitle);
        out += L"<?xml version=\"1.0\" ?>\r\n<" + root + L">\r\n";
        for (int r = 0; r < req.rowCount; ++r)
        {
            out += L"<item>\r\n";
            for (int c : cols)
            {
                std::wstring tag = xmlTag(title(c));
                out += L"<" + tag + L">" + xmlEscape(cell(r, c)) + L"</" + tag + L">\r\n";
            }
            out += L"</item>\r\n";
        }
        out += L"</" + root + L">\r\n";
        break;
    }
    }
    return out;
}

namespace
{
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

    // ANSI output: each cell takes the code page's form before it is escaped, so
    // a best-fit character cannot become markup after the escaper ran (S-M16).
    std::string ansiReport(const ExportRequest& req, ExportFormat format)
    {
        ExportRequest narrowed = req;
        narrowed.cell = [&req](int row, int col)
        {
            return fromAnsi(rews::ToAnsi(req.cell(row, col), CP_ACP, rews::AnsiMapping::BestFit));
        };
        return toMulti(BuildReport(narrowed, format), CP_ACP);
    }
}

std::string ReportBytes(const ExportRequest& req, ExportFormat format)
{
    int enc = req.encoding;
    if (enc == 0)
    {
        enc = (format == ExportFormat::Comma) ? 3 : 2;
    }
    if (enc == 2)
    {
        const std::wstring body = BuildReport(req, format);
        std::string out("\xFF\xFE");
        out.append(reinterpret_cast<const char*>(body.data()), body.size() * sizeof(wchar_t));
        return out;
    }
    if (enc == 3)
    {
        return std::string("\xEF\xBB\xBF") + toMulti(BuildReport(req, format), CP_UTF8);
    }
    return ansiReport(req, format);
}

bool WriteReport(const std::wstring& path, const ExportRequest& req, ExportFormat format)
{
    // An empty filename ("") sends the output to stdout, in the ANSI code page.
    if (path.empty())
    {
        return rews::WriteAll(::GetStdHandle(STD_OUTPUT_HANDLE), ansiReport(req, format));
    }

    std::ofstream f(path, std::ios::binary);
    if (!f)
    {
        return false;
    }
    const std::string bytes = ReportBytes(req, format);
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
        out = ExportFormat::Comma;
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
    return false;
}

ExportFormat FormatFromFilterIndex(int index1)
{
    switch (index1)
    {
    case 1:
        return ExportFormat::Text;
    case 2:
        return ExportFormat::Tab;
    case 3:
        return ExportFormat::Tabular;
    case 4:
        return ExportFormat::HtmlHorizontal;
    case 5:
        return ExportFormat::HtmlVertical;
    case 6:
        return ExportFormat::Xml;
    case 7:
        return ExportFormat::Comma;
    default:
        return ExportFormat::Text;
    }
}
