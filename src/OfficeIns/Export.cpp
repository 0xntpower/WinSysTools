// Export.cpp -- report builders for the six OfficeIns save formats.
//
// The original is an ANSI app. Its strings arrive already narrowed to the ANSI
// code page by the A registry calls and are escaped after that, so a saved file
// narrows each value first and escapes it second (S-M16). Escaping UTF-16 first
// would let best fit turn a fullwidth less-than sign into real markup after the
// escaper ran. The same builder runs on wchar_t for the clipboard copy, which
// keeps every character.
//
// The HTML and XML layouts are the original's, captured from OfficeIns.exe on
// the same seeded add-ins (tests\OfficeInsTests\regress.cases.psd1). The one
// planned difference is the credit link, which points at this project.
#include "Export.h"
#include "Columns.h"
#include "../common/Escape.h"
#include "../common/FileOut.h"
#include <windows.h>
#include <fstream>
#include <algorithm>
#include <cwctype>

namespace
{
    constexpr wchar_t kReportTitle[] = L"Office Add-Ins List";   // STRINGTABLE id 8
    constexpr char kHomePage[] = "https://github.com/0xntpower/WinSysTools";
    constexpr char kProduct[] = "OfficeIns";
    constexpr size_t kTextSeparator = 50;

    // The XML element names are the lowercased title with spaces turned into
    // underscores: "Start Mode" -> "start_mode". The titles are ASCII.
    std::wstring xmlTag(const std::wstring& title)
    {
        std::wstring t = title;
        std::transform(t.begin(), t.end(), t.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
        std::replace(t.begin(), t.end(), L' ', L'_');
        return t;
    }

    // One report in characters of Ch. A cell goes through Cell (narrowing for
    // the ANSI file) before it is escaped, padded or cut.
    template <class Ch>
    class Builder
    {
    public:
        using Str = std::basic_string<Ch>;

        explicit Builder(UINT codePage) : m_codePage(codePage) {}

        void Lit(const char* text)
        {
            for (const char* p = text; *p != '\0'; ++p) m_out += static_cast<Ch>(*p);
        }
        void Put(const Str& s) { m_out += s; }

        [[nodiscard]] Str Cell(const std::wstring& w) const
        {
            if constexpr (std::is_same_v<Ch, wchar_t>)
                return w;
            else
                return rews::ToAnsi(w, m_codePage, rews::AnsiMapping::BestFit);
        }

        [[nodiscard]] Str Html(const std::wstring& w) const
        {
            return rews::EscapeHtml(std::basic_string_view<Ch>(Cell(w)), rews::Quotes::Escape);
        }

        [[nodiscard]] Str Xml(const std::wstring& w) const
        {
            return rews::EscapeXml(std::basic_string_view<Ch>(Cell(w)), rews::Quotes::Escape, rews::Controls::DropC0);
        }

        Str Take() { return std::move(m_out); }

    private:
        UINT m_codePage;
        Str m_out;
    };

    template <class Ch>
    void htmlHeader(Builder<Ch>& b)
    {
        b.Lit("<!DOCTYPE HTML PUBLIC \"-//W3C//DTD HTML 3.2 Final//EN\">\r\n<html><head><title>");
        b.Put(b.Html(kReportTitle));
        b.Lit("</title></head>\r\n<body>\r\n <h3>");
        b.Put(b.Html(kReportTitle));
        b.Lit("</h3>\r\n<br><h4>Created by using <a href=\"");
        b.Lit(kHomePage);
        b.Lit("\" target=\"newwin\">");
        b.Lit(kProduct);
        b.Lit("</a></h4><p>");
    }

    template <class Ch>
    std::basic_string<Ch> build(const std::vector<Addin>& items, const std::vector<int>& columns,
                                ExportFormat format, UINT codePage)
    {
        Builder<Ch> b(codePage);
        const std::basic_string<Ch> nl = {static_cast<Ch>('\r'), static_cast<Ch>('\n')};

        switch (format)
        {
        case ExportFormat::Text:
        {
            // The /stext mode wraps each record with a 50-char separator above and
            // below, titles left-padded to the widest column title, separator " : ".
            const std::basic_string<Ch> sep(kTextSeparator, static_cast<Ch>('='));
            size_t titleW = 0;
            for (int c : columns) titleW = std::max(titleW, wcslen(kColumns[c].title));
            for (const auto& m : items)
            {
                b.Put(sep + nl);
                for (int c : columns)
                {
                    auto title = b.Cell(kColumns[c].title);
                    title.resize(std::max(title.size(), titleW), static_cast<Ch>(' '));
                    b.Put(title);
                    b.Lit(" : ");
                    b.Put(b.Cell(m.column(c)) + nl);
                }
                b.Put(sep + nl + nl);
            }
            break;
        }
        case ExportFormat::Tab:
        {
            // The /stab mode appends a tab after every column, including the last.
            for (const auto& m : items)
            {
                for (int c : columns)
                {
                    b.Put(b.Cell(m.column(c)));
                    b.Lit("\t");
                }
                b.Put(nl);
            }
            break;
        }
        case ExportFormat::Tabular:
        {
            // Fixed per-column widths, each value truncated to width-1 then padded to
            // width. No header row, matching the original /stabular output.
            for (const auto& m : items)
            {
                for (int c : columns)
                {
                    const size_t w = static_cast<size_t>(kTabularWidth[c]);
                    auto v = b.Cell(m.column(c));
                    if (v.size() > w - 1) v.resize(w - 1);
                    v.resize(w, static_cast<Ch>(' '));
                    b.Put(v);
                }
                b.Put(nl);
            }
            break;
        }
        case ExportFormat::HtmlHorizontal:
        {
            htmlHeader(b);
            b.Lit("<table border=\"1\" cellpadding=\"5\"><tr bgcolor=\"E0E0E0\">\r\n");
            for (int c : columns)
            {
                b.Lit("<th>");
                b.Put(b.Html(kColumns[c].title) + nl);
            }
            for (const auto& m : items)
            {
                b.Lit("<tr>");
                for (int c : columns)
                {
                    b.Lit("<td bgcolor=#FFFFFF nowrap>");
                    const auto v = b.Html(m.column(c));
                    if (v.empty()) b.Lit("&nbsp;");
                    else b.Put(v);
                }
                b.Put(nl);
            }
            b.Lit("</table>\r\n\r\n</body></html>");
            break;
        }
        case ExportFormat::HtmlVertical:
        {
            htmlHeader(b);
            for (const auto& m : items)
            {
                b.Lit("<table border=\"1\" cellpadding=\"5\">\r\n");
                for (int c : columns)
                {
                    b.Lit("<tr><td bgcolor=\"E0E0E0\" nowrap><b>");
                    b.Put(b.Html(kColumns[c].title));
                    b.Lit("</b><td bgcolor=#FFFFFF nowrap>");
                    const auto v = b.Html(m.column(c));
                    if (v.empty()) b.Lit("&nbsp;");
                    else b.Put(v);
                    b.Put(nl);
                }
                b.Lit("</table><p>\r\n");
            }
            b.Lit("\r\n</body></html>");
            break;
        }
        case ExportFormat::Xml:
        {
            // ISO-8859-1 as the original declares it, the bytes are the ANSI code
            // page. The .Net column tags start with a dot, as in the original.
            const auto root = b.Cell(xmlTag(kReportTitle));
            b.Lit("<?xml version=\"1.0\"  encoding=\"ISO-8859-1\" ?>\r\n<");
            b.Put(root);
            b.Lit(">\r\n");
            for (const auto& m : items)
            {
                b.Lit("<item>\r\n");
                for (int c : columns)
                {
                    const auto tag = b.Cell(xmlTag(kColumns[c].title));
                    b.Lit("<");
                    b.Put(tag);
                    b.Lit(">");
                    b.Put(b.Xml(m.column(c)));
                    b.Lit("</");
                    b.Put(tag);
                    b.Lit(">\r\n");
                }
                b.Lit("</item>\r\n");
            }
            b.Lit("</");
            b.Put(root);
            b.Lit(">\r\n");
            break;
        }
        }
        return b.Take();
    }
}

std::wstring BuildReport(const std::vector<Addin>& items,
                         const std::vector<int>& columns,
                         ExportFormat format)
{
    return build<wchar_t>(items, columns, format, CP_ACP);
}

std::string BuildReportAnsi(const std::vector<Addin>& items,
                            const std::vector<int>& columns,
                            ExportFormat format,
                            UINT codePage)
{
    return build<char>(items, columns, format, codePage);
}

bool WriteReport(const std::wstring& path,
                 const std::vector<Addin>& items,
                 const std::vector<int>& columns,
                 ExportFormat format)
{
    std::ofstream f(path, std::ios::binary);
    if (!f) return false;
    f << BuildReportAnsi(items, columns, format, CP_ACP);
    return rews::FlushOk(f);
}

bool FormatFromSwitch(const std::wstring& sw, ExportFormat& out)
{
    if (_wcsicmp(sw.c_str(), L"/stext")    == 0) { out = ExportFormat::Text;           return true; }
    if (_wcsicmp(sw.c_str(), L"/stab")     == 0) { out = ExportFormat::Tab;            return true; }
    if (_wcsicmp(sw.c_str(), L"/stabular") == 0) { out = ExportFormat::Tabular;        return true; }
    if (_wcsicmp(sw.c_str(), L"/shtml")    == 0) { out = ExportFormat::HtmlHorizontal; return true; }
    if (_wcsicmp(sw.c_str(), L"/sverhtml") == 0) { out = ExportFormat::HtmlVertical;   return true; }
    if (_wcsicmp(sw.c_str(), L"/sxml")     == 0) { out = ExportFormat::Xml;            return true; }
    return false;
}
