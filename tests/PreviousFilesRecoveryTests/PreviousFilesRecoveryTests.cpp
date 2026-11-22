// PreviousFilesRecoveryTests -- PreviousFilesRecovery's report writers.
//
// The scan needs shadow copies, which this machine has none of, so the tests
// drive the writers with rows of the hostile sentinels: no markup may survive in
// the HTML and XML, the XML must parse strictly, and an ANSI save must narrow
// each value before it escapes it (S-M16). The original's framing was compared
// byte for byte on this machine's empty result (see analysis\PreviousFilesRecovery.md).
#include <windows.h>
#include <string>
#include <vector>
#include "check.h"
#include "ExportChecks.h"
#include "PreviousFilesRecovery/Columns.h"
#include "PreviousFilesRecovery/Export.h"

namespace
{
    ExportRequest Request(const std::vector<std::wstring>& values, int encoding)
    {
        ExportRequest r;
        for (int i = 0; i < kColumnCount; ++i) r.columns.push_back(i);
        r.rowCount = static_cast<int>(values.size());
        r.cell = [values](int row, int) { return values[static_cast<size_t>(row)]; };
        r.encoding = encoding;
        return r;
    }
}

int main()
{
    std::vector<std::wstring> hostile(std::begin(rews::exports::kHostile), std::end(rews::exports::kHostile));
    const ExportRequest req = Request(hostile, 0);
    for (const ExportFormat f : {ExportFormat::HtmlHorizontal, ExportFormat::HtmlVertical, ExportFormat::Xml})
        CHECK(!rews::exports::HasRawMarkup(BuildReport(req, f)));
    {
        std::vector<std::wstring> plain;
        for (const auto& h : hostile)
            if (h.find_first_of(L"\x01\x08\x1F") == std::wstring::npos) plain.push_back(h); // C0 is not XML 1.0 text
        std::wstring why;
        CHECK(rews::exports::XmlParsesStrictly(ReportBytes(Request(plain, 0), ExportFormat::Xml), &why));
        if (!why.empty()) std::wprintf(L"  xml: %s\n", why.c_str());
    }

    // ANSI save: narrow first, escape after.
    if (rews::exports::AnsiCodePageIs1252())
    {
        const ExportRequest ansi = Request(hostile, 1);
        for (const ExportFormat f : {ExportFormat::HtmlHorizontal, ExportFormat::HtmlVertical, ExportFormat::Xml})
        {
            const std::string bytes = ReportBytes(ansi, f);
            CHECK(!rews::exports::HasRawMarkup(bytes));
            CHECK(bytes.find("&lt;x-inj&gt;") != std::string::npos);
        }
    }
    else
    {
        NOTE("ANSI code page is not 1252, the best-fit case was not run");
    }

    // Encodings: CSV UTF-8 with a BOM by default, the rest UTF-16LE with a BOM.
    CHECK(ReportBytes(Request({}, 0), ExportFormat::Comma).rfind("\xEF\xBB\xBF", 0) == 0);
    CHECK(ReportBytes(Request({}, 0), ExportFormat::Text) == "\xFF\xFE");
    CHECK(ReportBytes(Request({L"x"}, 3), ExportFormat::Text).rfind("\xEF\xBB\xBF", 0) == 0);
    CHECK(!WriteReport(L"C:\\rews-missing-560cfa4f\\sub\\x.txt", req, ExportFormat::Text));

    return rews::test::Report("PreviousFilesRecoveryTests");
}
