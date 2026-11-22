// Export.cpp -- report builders for the seven save formats, in the layout and the
// encoding the original writes (captured from FileTypesMan v2.01 on 2026-11-22):
//
//   Comma     the system ANSI code page, no BOM, CRLF, quoted only when needed
//   all other formats UTF-16LE with a BOM, CRLF
//   Text      a 50-'=' rule, each field "<title padded to 18>: <value>", the rule
//             again and a blank line per record
//   Tab       every field followed by a tab, the last one too
//   HTML      the HTML 3.2 template with bgcolor=#FFFFFF cells, the nbsp entity
//             for an empty cell, & < > " escaped
//   XML       <?xml version="1.0" ?>, the root from the title, one element per
//             field named after its lowercased title with spaces as '_'
//
// Both panes export with the title "File Types List", as in the original. The
// credit line links to this repository instead of nirsoft.net (analysis note).
// Tabular keeps the rebuild's own column widths: the original uses fixed widths
// per column that are not recovered yet (analysis note).
//
// The markup formats used to be narrowed to the ANSI code page after escaping, so
// best-fit mapping could turn a fullwidth '<' into a real one (S-M16). The
// original writes them in UTF-16, which has no such step, and so does the rebuild now.
#include "Export.h"
#include "../common/Escape.h"
#include "../common/FileOut.h"
#include "../common/UniqueHandle.h"
#include <windows.h>
#include <algorithm>

namespace
{
    constexpr size_t kTextTitleWidth = 18;
    constexpr size_t kTextRule = 50;
    const wchar_t* kHomePage = L"https://github.com/0xntpower/WinSysTools";

    std::wstring htmlCell(const std::wstring& s)
    {
        std::wstring e = rews::EscapeHtml(s, rews::Quotes::Escape);
        return e.empty() ? std::wstring(L"&nbsp;") : e;
    }

    // XML 1.0 has no form for C0 controls other than tab, CR and LF, so they are
    // dropped and the file stays well-formed (S-L10).
    std::wstring xmlText(const std::wstring& s)
    {
        return rews::EscapeXml(s, rews::Quotes::Escape, rews::Controls::DropC0);
    }

    // The XML element names are the lowercased title with spaces turned into
    // underscores, for example "File Type Group" becomes "file_type_group".
    std::wstring xmlTag(const std::wstring& title)
    {
        std::wstring t = title;
        std::transform(t.begin(), t.end(), t.begin(), towlower);
        std::replace(t.begin(), t.end(), L' ', L'_');
        return t;
    }

    std::string toAnsi(const std::wstring& w)
    {
        return rews::ToAnsi(w, CP_ACP, rews::AnsiMapping::BestFit);
    }

    void htmlHeader(std::wstring& out, const wchar_t* title)
    {
        out += L"<!DOCTYPE HTML PUBLIC \"-//W3C//DTD HTML 3.2 Final//EN\">\r\n<html><head><title>";
        out += title;
        out += L"</title></head>\r\n<body>\r\n <h3>";
        out += title;
        out += L"</h3>\r\n<br><h4>Created by using <a href=\"";
        out += kHomePage;
        out += L"\" target=\"newwin\">FileTypesMan</a></h4><p>";
    }

    // The bytes a format is written as.
    std::string encode(const std::wstring& report, ExportFormat format)
    {
        if (format == ExportFormat::Comma)
        {
            return toAnsi(report);
        }
        std::string out = "\xFF\xFE";
        out.append(reinterpret_cast<const char*>(report.data()), report.size() * sizeof(wchar_t));
        return out;
    }
} // namespace

std::wstring BuildReport(const ExportRequest& req, ExportFormat format)
{
    std::wstring out;
    const auto& cols = req.columns;
    auto title = [&](int c)
    {
        return std::wstring(req.colDefs[c].title);
    };
    auto cell = [&](int r, int c)
    {
        return req.cell(r, c);
    };

    switch (format)
    {
    case ExportFormat::Text:
    {
        const std::wstring rule(kTextRule, L'=');
        for (int r = 0; r < req.rowCount; ++r)
        {
            out += rule + L"\r\n";
            for (int c : cols)
            {
                std::wstring t = title(c);
                t.resize(std::max(t.size(), kTextTitleWidth), L' ');
                out += t + L": " + cell(r, c) + L"\r\n";
            }
            out += rule + L"\r\n\r\n";
        }
        break;
    }
    case ExportFormat::Tab:
    {
        if (req.headerLine)
        {
            for (int c : cols)
            {
                out += title(c) + L"\t";
            }
            out += L"\r\n";
        }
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
        if (req.headerLine)
        {
            for (size_t i = 0; i < cols.size(); ++i)
            {
                out += (i ? L"," : L"") + rews::CsvField(title(cols[i]));
            }
            out += L"\r\n";
        }
        for (int r = 0; r < req.rowCount; ++r)
        {
            for (size_t i = 0; i < cols.size(); ++i)
            {
                out += (i ? L"," : L"") + rews::CsvField(cell(r, cols[i]));
            }
            out += L"\r\n";
        }
        break;
    }
    case ExportFormat::Tabular:
    {
        // Fixed per-column character widths derived from the pixel widths, each value
        // truncated to width-1 then padded. No header row.
        for (int r = 0; r < req.rowCount; ++r)
        {
            for (int c : cols)
            {
                int w = std::max(10, req.colDefs[c].width / 7);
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
        htmlHeader(out, req.reportTitle);
        out += L"<table border=\"1\" cellpadding=\"5\"><tr bgcolor=\"E0E0E0\">\r\n";
        for (int c : cols)
        {
            out += L"<th>" + title(c) + L"\r\n";
        }
        for (int r = 0; r < req.rowCount; ++r)
        {
            out += L"<tr>";
            for (int c : cols)
            {
                out += L"<td bgcolor=#FFFFFF nowrap>" + htmlCell(cell(r, c));
            }
            out += L"\r\n";
        }
        out += L"</table>\r\n\r\n</body></html>";
        break;
    }
    case ExportFormat::HtmlVertical:
    {
        htmlHeader(out, req.reportTitle);
        for (int r = 0; r < req.rowCount; ++r)
        {
            out += L"<table border=\"1\" cellpadding=\"5\">\r\n";
            for (int c : cols)
            {
                out += L"<tr><td bgcolor=\"E0E0E0\" nowrap><b>" + title(c) + L"</b><td bgcolor=#FFFFFF nowrap>" +
                       htmlCell(cell(r, c)) + L"\r\n";
            }
            out += L"</table><p>\r\n";
        }
        out += L"\r\n</body></html>";
        break;
    }
    case ExportFormat::Xml:
    {
        const std::wstring root = xmlTag(req.reportTitle);
        out += L"<?xml version=\"1.0\" ?>\r\n<" + root + L">\r\n";
        for (int r = 0; r < req.rowCount; ++r)
        {
            out += L"<item>\r\n";
            for (int c : cols)
            {
                const std::wstring tag = xmlTag(title(c));
                out += L"<" + tag + L">" + xmlText(cell(r, c)) + L"</" + tag + L">\r\n";
            }
            out += L"</item>\r\n";
        }
        out += L"</" + root + L">\r\n";
        break;
    }
    }
    return out;
}

bool WriteReportTo(HANDLE file, const ExportRequest& req, ExportFormat format)
{
    return rews::WriteAll(file, encode(BuildReport(req, format), format));
}

bool WriteReport(const std::wstring& path, const ExportRequest& req, ExportFormat format)
{
    // An empty filename ("") sends the output to stdout (readme v1.86), in the
    // same bytes a file would get.
    if (path.empty())
    {
        return WriteReportTo(::GetStdHandle(STD_OUTPUT_HANDLE), req, format);
    }
    const rews::UniqueFile f(::CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                           FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!f)
    {
        return false;
    }
    return WriteReportTo(f.get(), req, format);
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
    if (_wcsicmp(sw.c_str(), L"/scomma") == 0)
    {
        out = ExportFormat::Comma;
        return true;
    }
    if (_wcsicmp(sw.c_str(), L"/stabular") == 0)
    {
        out = ExportFormat::Tabular;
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
