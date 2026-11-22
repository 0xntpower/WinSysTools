// Export.cpp -- report builders for the CredentialsFileView save formats.
//
// The layouts follow the original's export engine as IDA shows it (F3a pass,
// analysis\CredentialsFileView.md): the per-format writers sub_14000D2E4 (text),
// sub_14000D414 (tab), sub_14000D204 (tabular), sub_14000D014 and sub_14000CCE4
// (HTML rows), sub_14000DDF4 (comma), sub_14000CBB4 (XML item), the framing in
// sub_14000E594, sub_14000C8C4, sub_14000DAA4 and sub_14000C7F4, and the save
// loop sub_14000E754, which writes a title line before the tab and comma rows.
// It is the engine the VNCPassView original uses, whose output was checked byte
// for byte (analysis\VNCPassView.md). The text, tab, tabular, HTML and XML
// reports are UTF-16LE with a BOM, the comma report UTF-8 with a BOM, and the
// SaveFileEncoding option can force ANSI, UTF-16 or UTF-8 (sub_14000ADD4).
#include "Export.h"
#include "Columns.h"
#include "../common/Escape.h"
#include "../common/FileOut.h"
#include <windows.h>
#include <fstream>
#include <algorithm>

namespace
{
    const wchar_t* kReportTitle = L"Items List";   // string 8
    const wchar_t* kCreatedBy = L"Created by using"; // string 6
    const wchar_t* kHomePage = L"https://github.com/0xntpower/WinSysTools";
    const wchar_t* kProduct = L"CredentialsFileView";
    const wchar_t* kTextRule = L"==================================================\r\n";
    // The column table at 0x1400250C0 gives every column the nowrap flag and a
    // tabular width of 20.
    constexpr size_t kTabularWidth = 20;

    // The encoding a report is written in: 1 ANSI, 2 UTF-16, 3 UTF-8. Default is
    // UTF-8 for the comma format and UTF-16 for the rest.
    int resolveEncoding(int encoding, ExportFormat fmt)
    {
        return encoding != 0 ? encoding : (fmt == ExportFormat::Csv ? 3 : 2);
    }

    // An HTML cell as sub_14000D014 and sub_14000CCE4 write it. sub_140001ABC
    // escapes ampersand, less-than, greater-than and double quote, turns LF into
    // a br tag, and writes U+FFB0 as the deg entity (a sign-extended 0xB0 test
    // in the Unicode build, so the real degree sign passes through). A value
    // that is empty or starts with a space gets a trailing non-breaking space.
    std::wstring htmlValue(const std::wstring& s)
    {
        std::wstring out;
        out.reserve(s.size());
        for (wchar_t c : s)
        {
            switch (c)
            {
            case L'<':
                out += L"&lt;";
                break;
            case L'>':
                out += L"&gt;";
                break;
            case L'"':
                out += L"&quot;";
                break;
            case L'&':
                out += L"&amp;";
                break;
            case L'\n':
                out += L"<br>";
                break;
            case 0xFFB0:
                out += L"&deg;";
                break;
            default:
                out += c;
                break;
            }
        }
        if (out.empty() || out.front() == L' ')
        {
            out += L"&nbsp;";
        }
        return out;
    }

    // sub_14000E594 and sub_14000CB04 with no language file: no charset meta
    // tag and no right-to-left table.
    void htmlHeader(std::wstring& out)
    {
        out += L"<!DOCTYPE HTML PUBLIC \"-//W3C//DTD HTML 3.2 Final//EN\">\r\n";
        out += L"<html><head><title>";
        out += kReportTitle;
        out += L"</title></head>\r\n<body>\r\n <h3>";
        out += kReportTitle;
        out += L"</h3>\r\n<br><h4>";
        out += kCreatedBy;
        out += L" <a href=\"";
        out += kHomePage;
        out += L"\" target=\"newwin\">";
        out += kProduct;
        out += L"</a></h4><p>";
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

    // sub_14000B514: space, backslash, slash and both parentheses become an
    // underscore, then the name is lowercased.
    std::wstring slug(const std::wstring& title)
    {
        std::wstring out;
        for (wchar_t c : title)
        {
            if (c == L' ' || c == L'\\' || c == L'/' || c == L'(' || c == L')')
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
        // A rule, "%-18s: %s" per column, the rule again and an empty line.
        for (const auto& it : items)
        {
            out += kTextRule;
            for (int c : columns)
            {
                std::wstring name = pad(kColumns[c].title, 18);
                out += name + L": " + cell(it, c, ansi) + L"\r\n";
            }
            out += kTextRule;
            out += L"\r\n";
        }
        break;
    }
    case ExportFormat::Tab:
    {
        // The title line first (sub_14000E754), then the rows. Every field,
        // the last one too, is followed by a tab.
        for (int c : columns)
        {
            out += std::wstring(kColumns[c].title) + L"\t";
        }
        out += L"\r\n";
        for (const auto& it : items)
        {
            for (int c : columns)
            {
                out += cell(it, c, ansi) + L"\t";
            }
            out += L"\r\n";
        }
        break;
    }
    case ExportFormat::Tabular:
    {
        // "%-20.20s " per column, no title line.
        for (const auto& it : items)
        {
            for (int c : columns)
            {
                std::wstring v = cell(it, c, ansi).substr(0, kTabularWidth);
                v.resize(kTabularWidth, L' ');
                out += v + L" ";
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
        // The header colour is E0E0E0, the cell colour FFFFFF (a one-stop
        // gradient), every column has the nowrap flag and no width text, and
        // the th and td cells are never closed.
        htmlHeader(out);
        out += L"<table border=\"1\" cellpadding=\"5\"><tr bgcolor=\"E0E0E0\">\r\n";
        for (int c : columns)
        {
            out += L"<th>" + std::wstring(kColumns[c].title) + L"\r\n";
        }
        for (const auto& it : items)
        {
            out += L"<tr>";
            for (int c : columns)
            {
                out += L"<td bgcolor=#FFFFFF nowrap>" + htmlValue(cell(it, c, ansi));
            }
            out += L"\r\n";
        }
        out += L"</table>\r\n\r\n</body></html>";
        break;
    }
    case ExportFormat::HtmlVertical:
    {
        htmlHeader(out);
        for (const auto& it : items)
        {
            out += L"<table border=\"1\" cellpadding=\"5\">\r\n";
            for (int c : columns)
            {
                out += L"<tr><td bgcolor=\"E0E0E0\" nowrap><b>" + std::wstring(kColumns[c].title) +
                       L"</b><td bgcolor=#FFFFFF nowrap>" + htmlValue(cell(it, c, ansi)) + L"\r\n";
            }
            out += L"</table><p>\r\n";
        }
        out += L"\r\n</body></html>";
        break;
    }
    case ExportFormat::Xml:
    {
        // sub_14000C7F4: the declaration names ISO-8859-1 only in ANSI mode, then
        // a root element named after the report title. Values go through the
        // shared XML escaper, not the original's HTML one (see the note).
        const std::wstring root = slug(kReportTitle);
        out += ansi ? L"<?xml version=\"1.0\" encoding=\"ISO-8859-1\" ?>\r\n" : L"<?xml version=\"1.0\" ?>\r\n";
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
