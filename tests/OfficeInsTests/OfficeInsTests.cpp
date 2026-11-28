// OfficeInsTests -- the OfficeIns report writers against the original's bytes.
//
// The known answers are lines OfficeIns.exe (the original, x64 v1.20) wrote for
// the synthetic add-ins in regress.cases.psd1, with the credit link swapped for
// this project's, the one planned difference. The hostile sentinels from
// ExportChecks.h then go through every format: no markup may survive in the
// HTML and XML reports, the XML must parse strictly once the original's .Net
// columns (whose tags start with a dot) are left out, and the ANSI file must
// narrow first and escape after (S-M16).
#include <windows.h>
#include <iterator>
#include <string>
#include <vector>
#include "check.h"
#include "ExportChecks.h"
#include "common/Escape.h"
#include "OfficeIns/Addin.h"
#include "OfficeIns/Columns.h"
#include "OfficeIns/Export.h"

namespace
{
    constexpr UINT kCp1252 = 1252;

    Addin Synthetic(const wchar_t* progId, const std::wstring& description, DWORD loadBehavior)
    {
        Addin a;
        a.progId = progId;
        a.description = description;
        a.appIndex = 8; // FrontPage
        a.loadBehavior = loadBehavior;
        a.rootKey = HKEY_CURRENT_USER;
        a.regSubPath = std::wstring(L"Software\\Microsoft\\office\\FrontPage\\Addins\\") + progId;
        return a;
    }

    std::vector<int> AllColumns()
    {
        std::vector<int> v;
        for (int i = 0; i < kColumnCount; ++i) v.push_back(i);
        return v;
    }

    // Every column except the two .Net ones, whose tag names are not XML names.
    std::vector<int> XmlSafeColumns()
    {
        std::vector<int> v;
        for (int i = 0; i < kColumnCount; ++i)
        {
            if (i != 12 && i != 13) v.push_back(i);
        }
        return v;
    }

    const std::string kHead =
        "<!DOCTYPE HTML PUBLIC \"-//W3C//DTD HTML 3.2 Final//EN\">\r\n"
        "<html><head><title>Office Add-Ins List</title></head>\r\n"
        "<body>\r\n"
        " <h3>Office Add-Ins List</h3>\r\n"
        "<br><h4>Created by using <a href=\"https://github.com/0xntpower/WinSysTools\" target=\"newwin\">OfficeIns</a></h4><p>";
}

int main()
{
    const Addin markup = Synthetic(L"RewsSynth.Markup", L"<x-inj a=\"1\"> a&b \"quoted\"", 0);
    const Addin wide = Synthetic(L"RewsSynth.Wide", L"\xFF1Cx-inj\xFF1E wide", 8);
    const auto all = AllColumns();

    // Horizontal HTML, one record, every column: the original's exact bytes.
    {
        std::string expect = kHead + "<table border=\"1\" cellpadding=\"5\"><tr bgcolor=\"E0E0E0\">\r\n";
        for (const auto& c : kColumns) expect += std::string("<th>") + rews::ToAnsi(c.title, kCp1252, rews::AnsiMapping::BestFit) + "\r\n";
        expect += "<tr><td bgcolor=#FFFFFF nowrap>RewsSynth.Markup<td bgcolor=#FFFFFF nowrap>&lt;x-inj a=&quot;1&quot;&gt; a&amp;b &quot;quoted&quot;"
                  "<td bgcolor=#FFFFFF nowrap>FrontPage<td bgcolor=#FFFFFF nowrap>Disabled<td bgcolor=#FFFFFF nowrap>No"
                  "<td bgcolor=#FFFFFF nowrap>&nbsp;<td bgcolor=#FFFFFF nowrap>&nbsp;<td bgcolor=#FFFFFF nowrap>&nbsp;<td bgcolor=#FFFFFF nowrap>&nbsp;"
                  "<td bgcolor=#FFFFFF nowrap>N/A<td bgcolor=#FFFFFF nowrap>&nbsp;<td bgcolor=#FFFFFF nowrap>&nbsp;<td bgcolor=#FFFFFF nowrap>No"
                  "<td bgcolor=#FFFFFF nowrap>&nbsp;<td bgcolor=#FFFFFF nowrap>HKEY_CURRENT_USER\\Software\\Microsoft\\office\\FrontPage\\Addins\\RewsSynth.Markup\r\n";
        expect += "</table>\r\n\r\n</body></html>";
        CHECK(BuildReportAnsi({markup}, all, ExportFormat::HtmlHorizontal, kCp1252) == expect);
    }

    // Vertical HTML, two records, two columns.
    {
        const std::string expect = kHead +
            "<table border=\"1\" cellpadding=\"5\">\r\n"
            "<tr><td bgcolor=\"E0E0E0\" nowrap><b>ProgID</b><td bgcolor=#FFFFFF nowrap>RewsSynth.Markup\r\n"
            "<tr><td bgcolor=\"E0E0E0\" nowrap><b>Product Name</b><td bgcolor=#FFFFFF nowrap>&nbsp;\r\n"
            "</table><p>\r\n"
            "<table border=\"1\" cellpadding=\"5\">\r\n"
            "<tr><td bgcolor=\"E0E0E0\" nowrap><b>ProgID</b><td bgcolor=#FFFFFF nowrap>RewsSynth.Wide\r\n"
            "<tr><td bgcolor=\"E0E0E0\" nowrap><b>Product Name</b><td bgcolor=#FFFFFF nowrap>&nbsp;\r\n"
            "</table><p>\r\n"
            "\r\n</body></html>";
        CHECK(BuildReportAnsi({markup, wide}, {0, 5}, ExportFormat::HtmlVertical, kCp1252) == expect);
    }

    // XML: the original's declaration, empty cells stay empty, the fullwidth
    // pair narrows to markup and is then escaped.
    {
        const std::string xml = BuildReportAnsi({wide}, {0, 1, 5, 12}, ExportFormat::Xml, kCp1252);
        const std::string expect =
            "<?xml version=\"1.0\"  encoding=\"ISO-8859-1\" ?>\r\n<office_add-ins_list>\r\n<item>\r\n"
            "<progid>RewsSynth.Wide</progid>\r\n"
            "<description>&lt;x-inj&gt; wide</description>\r\n"
            "<product_name></product_name>\r\n"
            "<.net_add-in>No</.net_add-in>\r\n"
            "</item>\r\n</office_add-ins_list>\r\n";
        CHECK(xml == expect);
    }

    // Text, tab and tabular, known layouts (byte-identical to the original in regress).
    {
        const std::string text = BuildReportAnsi({markup}, {0, 3}, ExportFormat::Text, kCp1252);
        CHECK(text == std::string(50, '=') + "\r\nProgID     : RewsSynth.Markup\r\nStart Mode : Disabled\r\n" + std::string(50, '=') + "\r\n\r\n");
        CHECK(BuildReportAnsi({markup}, {0, 4}, ExportFormat::Tab, kCp1252) == "RewsSynth.Markup\tNo\t\r\n");
        Addin longName = markup;
        longName.progId = std::wstring(100, L'p');
        const std::string tabular = BuildReportAnsi({longName}, {0}, ExportFormat::Tabular, kCp1252);
        CHECK(tabular == std::string(50, 'p') + " \r\n");
    }

    // The clipboard copy keeps every UTF-16 character.
    CHECK(BuildReport({wide}, {1}, ExportFormat::Tab) == std::wstring(L"\xFF1Cx-inj\xFF1E wide\t\r\n"));

    // Hostile sentinels through every markup format, narrowed under cp1252 and wide.
    std::vector<Addin> hostile;
    for (const auto& h : rews::exports::kHostile)
    {
        Addin a = Synthetic(L"RewsSynth.Hostile", h, 3);
        a.fileName = h;
        a.productName = h;
        hostile.push_back(a);
    }
    for (const ExportFormat f : {ExportFormat::HtmlHorizontal, ExportFormat::HtmlVertical, ExportFormat::Xml})
    {
        const std::string ansi = BuildReportAnsi(hostile, all, f, kCp1252);
        CHECK(!rews::exports::HasRawMarkup(ansi));
        CHECK(!rews::exports::HasRawMarkup(BuildReport(hostile, all, f)));
        // Escape first, narrow second would let best fit make markup. Show the
        // narrowing really produces it, so the check above means something.
        CHECK(rews::exports::NarrowAnsi(L"\xFF1Cx-inj\xFF1E", kCp1252) == "<x-inj>");
    }
    {
        std::wstring why;
        const std::string xml = BuildReportAnsi(hostile, XmlSafeColumns(), ExportFormat::Xml, kCp1252);
        CHECK(rews::exports::XmlParsesStrictly(xml, &why));
        if (!why.empty()) std::wprintf(L"  xml: %s\n", why.c_str());
        CHECK(xml.find('\x01') == std::string::npos); // C0 dropped (S-L10)
        CHECK(xml.find("tab\there") != std::string::npos);
    }

    // An empty list still writes a well-formed frame.
    CHECK(BuildReportAnsi({}, all, ExportFormat::HtmlHorizontal, kCp1252).find("</table>\r\n\r\n</body></html>") != std::string::npos);
    CHECK(BuildReportAnsi({}, XmlSafeColumns(), ExportFormat::Xml, kCp1252) ==
          "<?xml version=\"1.0\"  encoding=\"ISO-8859-1\" ?>\r\n<office_add-ins_list>\r\n</office_add-ins_list>\r\n");

    // WriteReport fails cleanly on a path it cannot create.
    CHECK(!WriteReport(L"C:\\rews-missing-6d4c4953\\sub\\x.txt", {markup}, all, ExportFormat::Text));

    // The switch table.
    ExportFormat f = ExportFormat::Text;
    CHECK(FormatFromSwitch(L"/SXML", f) && f == ExportFormat::Xml);
    CHECK(FormatFromSwitch(L"/sverhtml", f) && f == ExportFormat::HtmlVertical);
    CHECK(!FormatFromSwitch(L"/scomma", f));

    return rews::test::Report("OfficeInsTests");
}
