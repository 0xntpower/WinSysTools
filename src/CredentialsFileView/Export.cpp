// Export.cpp -- report builders for the CredentialsFileView save formats,
// following the older export engine (the one this binary uses). The
// text, tab, tabular, HTML, and XML reports are UTF-16LE with a BOM. The CSV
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
    const wchar_t* kReportTitle = L"Items List";
    const wchar_t* kHomePage = L"https://github.com/0xntpower/WinSysTools";
    const wchar_t* kProduct = L"CredentialsFileView";

    // The encoding a report is written in: 1 ANSI, 2 UTF-16, 3 UTF-8. Default is
    // UTF-8 for the comma format and UTF-16 for the rest.
    int resolveEncoding(int encoding, ExportFormat fmt)
    {
        return encoding != 0 ? encoding : (fmt == ExportFormat::Csv ? 3 : 2);
    }

    std::wstring esc(const std::wstring& s)
    {
        return rews::EscapeHtml(s, rews::Quotes::Escape);
    }

    std::wstring fromAnsi(const std::string& a)
    {
        if (a.empty())
        {
            return {};
        }
        const int n = ::MultiByteToWideChar(CP_ACP, 0, a.data(), static_cast<int>(a.size()), nullptr, 0);
        if (n <= 0)
        {
            return {};
        }
        std::wstring w(static_cast<size_t>(n), L'\0');
        if (::MultiByteToWideChar(CP_ACP, 0, a.data(), static_cast<int>(a.size()), w.data(), n) != n)
        {
            return {};
        }
        return w;
    }

    // A cell as it will be written. In ANSI mode it is narrowed first, so best
    // fit has already chosen the byte that reaches the file before any escaping
    // runs (S-M16), and the final narrowing is exact.
    std::wstring cell(const CredRecord& it, int c, bool ansi)
    {
        return ansi ? fromAnsi(rews::ToAnsi(it.column(c), CP_ACP, rews::AnsiMapping::BestFit)) : it.column(c);
    }

    std::wstring slug(const std::wstring& title)
    {
        std::wstring out;
        for (wchar_t c : title)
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
        return out;
    }

    std::wstring csvField(const std::wstring& s)
    {
        return rews::CsvField(s);
    }

    std::wstring pad(std::wstring s, size_t w)
    {
        if (s.size() < w)
        {
            s.resize(w, L' ');
        }
        return s;
    }

    const wchar_t* charsetName(int encoding, ExportFormat fmt)
    {
        const int enc = resolveEncoding(encoding, fmt);
        if (enc == 3)
        {
            return L"utf-8";
        }
        if (enc == 1)
        {
            return L"windows-1252";
        }
        return L"utf-16";
    }
} // namespace

std::wstring BuildReport(const std::vector<CredRecord>& items, const std::vector<int>& columns, ExportFormat format,
                         const ExportOptions& opt)
{
    std::wstring out;
    const bool ansi = resolveEncoding(opt.encoding, format) == 1;

    switch (format)
    {
    case ExportFormat::Text:
    {
        for (const auto& it : items)
        {
            for (int c : columns)
            {
                std::wstring name = pad(kColumns[c].title, 18);
                out += name + L": " + cell(it, c, ansi) + L"\r\n";
            }
            out += L"\r\n";
        }
        break;
    }
    case ExportFormat::Tab:
    {
        for (const auto& it : items)
        {
            for (size_t i = 0; i < columns.size(); ++i)
            {
                out += cell(it, columns[i], ansi) + (i + 1 < columns.size() ? L"\t" : L"");
            }
            out += L"\r\n";
        }
        break;
    }
    case ExportFormat::Tabular:
    {
        std::vector<size_t> w;
        for (int c : columns)
        {
            size_t width = wcslen(kColumns[c].title);
            for (const auto& it : items)
            {
                width = std::max(width, cell(it, c, ansi).size());
            }
            w.push_back(width);
        }
        for (size_t i = 0; i < columns.size(); ++i)
        {
            out += pad(kColumns[columns[i]].title, w[i]) + L" ";
        }
        out += L"\r\n";
        for (const auto& it : items)
        {
            for (size_t i = 0; i < columns.size(); ++i)
            {
                out += pad(cell(it, columns[i], ansi), w[i]) + L" ";
            }
            out += L"\r\n";
        }
        break;
    }
    case ExportFormat::Csv:
    {
        for (size_t i = 0; i < columns.size(); ++i)
        {
            out += csvField(kColumns[columns[i]].title) + (i + 1 < columns.size() ? L"," : L"");
        }
        out += L"\r\n";
        for (const auto& it : items)
        {
            for (size_t i = 0; i < columns.size(); ++i)
            {
                out += csvField(cell(it, columns[i], ansi)) + (i + 1 < columns.size() ? L"," : L"");
            }
            out += L"\r\n";
        }
        break;
    }
    case ExportFormat::HtmlHorizontal:
    {
        const wchar_t* cs = charsetName(opt.encoding, format);
        out += L"<!DOCTYPE HTML PUBLIC \"-//W3C//DTD HTML 3.2 Final//EN\">\r\n";
        out += L"<html><head><meta http-equiv='content-type' content='text/html;charset=";
        out += cs;
        out += L"'><title>";
        out += kReportTitle;
        out += L"</title></head>\r\n<body>\r\n";
        out += kReportTitle;
        out += L" <h3>";
        out += kReportTitle;
        out += L"</h3>\r\n";
        out += L"<br><h4>Created by using <a href=\"";
        out += kHomePage;
        out += L"\" target=\"newwin\">";
        out += kProduct;
        out += L"</a></h4><p>\r\n";
        out += L"<table border=\"1\" cellpadding=\"5\"><tr bgcolor=\"#E0E0E0\">\r\n";
        for (int c : columns)
        {
            out += L"<th nowrap>" + std::wstring(kColumns[c].title) + L"</th>";
        }
        out += L"</tr>\r\n";
        for (const auto& it : items)
        {
            out += L"<tr>";
            for (int c : columns)
            {
                std::wstring v = esc(cell(it, c, ansi));
                out += L"<td bgcolor=#FFFFFF nowrap>" + (v.empty() ? std::wstring(L"&nbsp;") : v) + L"</td>";
            }
            out += L"</tr>\r\n";
        }
        out += L"</table><p>\r\n</body></html>";
        break;
    }
    case ExportFormat::HtmlVertical:
    {
        const wchar_t* cs = charsetName(opt.encoding, format);
        out += L"<!DOCTYPE HTML PUBLIC \"-//W3C//DTD HTML 3.2 Final//EN\">\r\n";
        out += L"<html><head><meta http-equiv='content-type' content='text/html;charset=";
        out += cs;
        out += L"'><title>";
        out += kReportTitle;
        out += L"</title></head>\r\n<body>\r\n";
        out += kReportTitle;
        out += L" <h3>";
        out += kReportTitle;
        out += L"</h3>\r\n";
        out += L"<br><h4>Created by using <a href=\"";
        out += kHomePage;
        out += L"\" target=\"newwin\">";
        out += kProduct;
        out += L"</a></h4><p>\r\n";
        for (const auto& it : items)
        {
            out += L"<table border=\"1\" cellpadding=\"5\">\r\n";
            for (int c : columns)
            {
                std::wstring v = esc(cell(it, c, ansi));
                out += L"<tr><td nowrap><b>" + std::wstring(kColumns[c].title) +
                       L"</b></td><td bgcolor=#FFFFFF nowrap>" + (v.empty() ? std::wstring(L"&nbsp;") : v) +
                       L"</td></tr>\r\n";
            }
            out += L"</table><p>\r\n";
        }
        out += L"</body></html>";
        break;
    }
    case ExportFormat::Xml:
    {
        // The engine's XML writer wraps the items in a root element named after the
        // report title (the original carries the same <%s> and </%s> lines as
        // VNCPassView, whose original writes vnc_passwords). Without it the file has
        // one root per item and is not XML.
        const std::wstring root = slug(kReportTitle);
        out += L"<?xml version=\"1.0\" encoding=\"ISO-8859-1\" ?>\r\n";
        out += L"<" + root + L">\r\n";
        for (const auto& it : items)
        {
            out += L"<item>\r\n";
            for (int c : columns)
            {
                std::wstring tag = slug(kColumns[c].title);
                out += L"<" + tag + L">" + rews::EscapeXml(cell(it, c, ansi), rews::Quotes::Escape, rews::Controls::DropC0) + L"</" + tag + L">\r\n";
            }
            out += L"</item>\r\n";
        }
        out += L"</" + root + L">\r\n";
        break;
    }
    }

    return out;
}

std::string EncodeReport(const std::vector<CredRecord>& items, const std::vector<int>& columns, ExportFormat format,
                         const ExportOptions& opt)
{
    const std::wstring body = BuildReport(items, columns, format, opt);
    const int enc = resolveEncoding(opt.encoding, format);
    if (enc == 2) // UTF-16LE + BOM
    {
        std::string out("\xFF\xFE", 2);
        out.append(reinterpret_cast<const char*>(body.data()), body.size() * sizeof(wchar_t));
        return out;
    }
    if (enc == 3) // UTF-8 + BOM
    {
        return std::string("\xEF\xBB\xBF", 3) + rews::ToAnsi(body, CP_UTF8, rews::AnsiMapping::BestFit);
    }
    // ANSI. Every cell was narrowed before it was escaped, so this is exact.
    return rews::ToAnsi(body, CP_ACP, rews::AnsiMapping::BestFit);
}

bool WriteReport(const std::wstring& path, const std::vector<CredRecord>& items, const std::vector<int>& columns,
                 ExportFormat format, const ExportOptions& opt)
{
    std::ofstream f(path, std::ios::binary);
    if (!f)
    {
        return false;
    }
    const std::string bytes = EncodeReport(items, columns, format, opt);
    f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    return rews::FlushOk(f);
}

bool FormatFromSwitch(const std::wstring& sw, ExportFormat& out)
{
    if (sw == L"/stext")
    {
        out = ExportFormat::Text;
        return true;
    }
    if (sw == L"/stab")
    {
        out = ExportFormat::Tab;
        return true;
    }
    if (sw == L"/stabular")
    {
        out = ExportFormat::Tabular;
        return true;
    }
    if (sw == L"/shtml")
    {
        out = ExportFormat::HtmlHorizontal;
        return true;
    }
    if (sw == L"/sverhtml")
    {
        out = ExportFormat::HtmlVertical;
        return true;
    }
    if (sw == L"/sxml")
    {
        out = ExportFormat::Xml;
        return true;
    }
    if (sw == L"/scomma")
    {
        out = ExportFormat::Csv;
        return true;
    }
    return false;
}
