// rdpvTests -- the .rdp parser, the hex and DPAPI path and the six export formats.
//
// Lifted from the 3A proof of concept. The shipped Dpapi.cpp, RdpEnumerator.cpp
// and Export.cpp are compiled unchanged. The outside answers are Windows' own
// DPAPI through Oracles.h (a password sealed in the mstsc layout, opened back by
// CryptUnprotectData) and the layout the shared NirSoft export engine wrote in the
// VNCPassView original. Every .rdp file is synthetic and lives in a TempDir. The
// only secret is an invented string sealed and opened by this process.
#include <windows.h>
#include <cstdint>
#include <random>
#include <string>
#include <vector>
#include "check.h"
#include "ExportChecks.h"
#include "Oracles.h"
#include "TempDir.h"
#include "rdpv/Columns.h"
#include "rdpv/Dpapi.h"
#include "rdpv/Export.h"
#include "rdpv/RdpPassword.h"

namespace
{
    const std::wstring kSynthetic = L"Synthetic-Only-42";

    [[nodiscard]] std::string Utf16(const std::wstring& w, bool bom)
    {
        std::string b = bom ? std::string("\xFF\xFE", 2) : std::string();
        b.append(reinterpret_cast<const char*>(w.data()), w.size() * sizeof(wchar_t));
        return b;
    }

    [[nodiscard]] std::vector<int> AllColumns()
    {
        std::vector<int> cols;
        for (int c = 0; c < kColumnCount; ++c)
        {
            cols.push_back(c);
        }
        return cols;
    }

    void HexAndDpapi()
    {
        CHECK(dpapi::selfTest());

        // T-L9: today's decoder pinned. Two characters per byte through wcstoul, as
        // sub_407FCE does (analysis\rdpv.md, rea evidence). A trailing odd digit is
        // dropped and a non-hex pair reads as far as wcstoul gets.
        CHECK(HexToBytes(L"").empty());
        CHECK(HexToBytes(L"ABC") == std::vector<BYTE>{0xAB});
        CHECK(HexToBytes(L"00FF10aB") == (std::vector<BYTE>{0x00, 0xFF, 0x10, 0xAB}));
        CHECK(HexToBytes(L"zz") == std::vector<BYTE>{0x00});
        CHECK(HexToBytes(L"1z") == std::vector<BYTE>{0x01});
        CHECK(HexToBytes(L" 1") == std::vector<BYTE>{0x01});

        // The original's gate: a blob of 0x20 bytes or less is never handed to DPAPI.
        CHECK(RecoverRdpPassword(std::vector<BYTE>(0x20, 0xAA)).empty());
        CHECK(RecoverRdpPassword(std::vector<BYTE>(0x21, 0xAA)).empty());   // garbage fails cleanly

        // The oracle seals in the mstsc layout, the tool's decoder and DPAPI path open it.
        const std::wstring hex = rews::oracle::SealRdpPasswordHex(kSynthetic);
        CHECK(!hex.empty());
        CHECK(RecoverRdpPasswordHex(hex) == kSynthetic);
        // The tool's hex decoder hands DPAPI exactly the bytes the oracle sealed.
        std::vector<uint8_t> plain;
        std::wstring description;
        const std::vector<BYTE> blob = HexToBytes(hex);
        CHECK(rews::oracle::Unseal(blob, plain, &description));
        CHECK(description == L"psw");
        CHECK(plain.size() == kSynthetic.size() * sizeof(wchar_t));
        // Lowercase hex decodes the same.
        std::wstring lower = hex;
        for (auto& ch : lower)
        {
            ch = static_cast<wchar_t>(towlower(ch));
        }
        CHECK(RecoverRdpPasswordHex(lower) == kSynthetic);
        // A flipped byte inside the blob fails cleanly.
        std::vector<BYTE> bad = blob;
        bad[bad.size() / 2] ^= 0x5A;
        CHECK(RecoverRdpPassword(bad).empty());
    }

    void Parser()
    {
        const rews::test::TempDir dir;
        CHECK(dir.ok());

        // mstsc layout, UTF-16 with no BOM, and the same file with a BOM.
        const std::wstring body = L"screen mode id:i:2\r\nfull address:s:host.example.test\r\n"
                                  L"username:s:synthetic\r\ndomain:s:EXAMPLE\r\npassword 51:b:" +
                                  rews::oracle::SealRdpPasswordHex(kSynthetic) + L"\r\n";
        for (const bool bom : {false, true})
        {
            const auto p = dir.Write(bom ? L"bom.rdp" : L"nobom.rdp", Utf16(body, bom));
            RdpPassword r;
            CHECK(ParseRdpFile(p.wstring(), r));
            CHECK(r.computer == L"host.example.test" && r.userName == L"synthetic" && r.domain == L"EXAMPLE");
            CHECK(r.password == kSynthetic);
            CHECK(r.fileName == p.wstring());
        }

        // T-M3: the original ignores files of 0x4000 bytes or more and reads the rest.
        const auto sized = [&](const wchar_t* name, size_t bytes) {
            std::wstring text = L"full address:s:sized.example.test\r\n";
            while (text.size() * sizeof(wchar_t) < bytes)
            {
                text += L'x';
            }
            text.resize(bytes / sizeof(wchar_t));
            return dir.Write(name, Utf16(text, false));
        };
        {
            RdpPassword r;
            CHECK(!ParseRdpFile(sized(L"at4000.rdp", 0x4000).wstring(), r));
            CHECK(!ParseRdpFile(sized(L"over.rdp", 0x10000).wstring(), r));
            CHECK(ParseRdpFile(sized(L"under.rdp", 0x3FFE).wstring(), r));
            CHECK(r.computer.rfind(L"sized.example.test", 0) == 0);
        }

        // Lines with one colon, no newline at the end, an empty value.
        {
            const auto p = dir.Write(L"edge.rdp", Utf16(L"username:s:\r\nnocolon\r\nfull address:x", false));
            RdpPassword r;
            CHECK(ParseRdpFile(p.wstring(), r));
            CHECK(r.userName.empty() && r.computer.empty());
        }
        // An empty file, a missing file and a directory list nothing.
        {
            RdpPassword r;
            CHECK(!ParseRdpFile(dir.Write(L"empty.rdp", std::string()).wstring(), r));
            CHECK(!ParseRdpFile((dir.path() / L"missing.rdp").wstring(), r));
            CHECK(!ParseRdpFile(dir.path().wstring(), r));
        }

        // Hostile: random bytes of random sizes, odd lengths included, never fault.
        std::mt19937 rng(4242);
        for (int round = 0; round < 300; ++round)
        {
            std::string bytes(rng() % 600, '\0');
            for (auto& b : bytes)
            {
                b = static_cast<char>(rng());
            }
            if (round % 3 == 0 && bytes.size() > 40)
            {
                // A plausible key so the value paths run on garbage.
                const std::string key = Utf16(L"password 51:b:", false);
                bytes.replace(0, key.size(), key);
            }
            RdpPassword r;
            static_cast<void>(ParseRdpFile(dir.Write(L"random.rdp", bytes).wstring(), r));
        }
        CHECK(true);
    }

    [[nodiscard]] RdpPassword Row(std::wstring computer, std::wstring domain, std::wstring user, std::wstring pw)
    {
        RdpPassword r;
        r.computer = std::move(computer);
        r.domain = std::move(domain);
        r.userName = std::move(user);
        r.password = std::move(pw);
        r.fileName = L"C:\\synthetic\\a.rdp";
        return r;
    }

    void Exports()
    {
        const std::vector<int> cols = AllColumns();
        const std::vector<RdpPassword> rows = {Row(L"host<1>.example.test", L"EXAMPLE", L"a&\"b\"", L"pw")};

        // The engine's layouts with rdpv's title, product and tabular widths.
        CHECK(EncodeReport(rows, cols, ExportFormat::Tab) ==
              "host<1>.example.test\tEXAMPLE\ta&\"b\"\tpw\tC:\\synthetic\\a.rdp\t\r\n");
        const std::string tabular = EncodeReport(rows, cols, ExportFormat::Tabular);
        CHECK(tabular.size() == 33 * 4 + 101 + 2);
        CHECK(tabular.rfind("host<1>.example.test" + std::string(32 - 20 + 1, ' ') + "EXAMPLE", 0) == 0);
        CHECK(EncodeReport(rows, cols, ExportFormat::Text).rfind(
                  "==================================================\r\nComputer Name     : host<1>.example.test\r\n", 0) == 0);
        const std::string html = EncodeReport(rows, cols, ExportFormat::HtmlHorizontal);
        CHECK(html.find("<html><head><title>Remote Desktop List</title></head>\r\n<body>\r\n <h3>Remote Desktop List</h3>\r\n") !=
              std::string::npos);
        CHECK(html.find("target=\"newwin\">Remote Desktop PassView</a></h4><p><table border=\"1\" cellpadding=\"5\">") !=
              std::string::npos);
        CHECK(html.find("<td bgcolor=#FFFFFF nowrap>host&lt;1&gt;.example.test<td bgcolor=#FFFFFF nowrap>EXAMPLE"
                        "<td bgcolor=#FFFFFF nowrap>a&amp;&quot;b&quot;") != std::string::npos);
        CHECK(html.size() >= 14 && html.compare(html.size() - 14, 14, "</body></html>") == 0);
        const std::string xml = EncodeReport(rows, cols, ExportFormat::Xml);
        CHECK(xml.rfind("<?xml version=\"1.0\"  encoding=\"ISO-8859-1\" ?>\r\n<remote_desktop_list>\r\n<item>\r\n", 0) == 0);
        CHECK(rews::exports::XmlParsesStrictly(xml));

        // A tabular cell longer than its column is cut, as the engine's %-N.Ns does.
        const std::vector<RdpPassword> longRow = {Row(std::wstring(40, L'h'), L"", L"", L"")};
        CHECK(EncodeReport(longRow, {0}, ExportFormat::Tabular) == std::string(32, 'h') + " \r\n");

        // Hostile sentinels through the markup formats.
        std::vector<RdpPassword> hostile;
        for (const std::wstring& s : rews::exports::kHostile)
        {
            hostile.push_back(Row(s, s, s, s));
        }
        for (const ExportFormat f : {ExportFormat::HtmlHorizontal, ExportFormat::HtmlVertical, ExportFormat::Xml})
        {
            CHECK(!rews::exports::HasRawMarkup(BuildReport(hostile, cols, f)));
            CHECK(!rews::exports::HasRawMarkup(EncodeReport(hostile, cols, f)));
        }
        std::wstring why;
        CHECK(rews::exports::XmlParsesStrictly(EncodeReport(hostile, cols, ExportFormat::Xml), &why));
        if (!why.empty())
        {
            NOTE("xml: %ls", why.c_str());
        }
        CHECK(rews::exports::XmlParsesStrictly(EncodeReport({}, cols, ExportFormat::Xml)));

        // The ANSI writer narrows before it escapes, so best fit cannot make markup.
        if (rews::exports::AnsiCodePageIs1252())
        {
            const std::vector<RdpPassword> fw = {Row(L"\uFF1Cx-inj\uFF1E", L"", L"", L"\u00E9\u4E2D")};
            CHECK(!rews::exports::HasRawMarkup(EncodeReport(fw, cols, ExportFormat::HtmlHorizontal)));
            CHECK(EncodeReport(fw, {0, 3}, ExportFormat::Tab) == "<x-inj>\t\xE9?\t\r\n");
        }
        else
        {
            NOTE("ANSI code page is %u, not 1252: the best-fit checks are skipped", ::GetACP());
        }

        // WriteReport writes those bytes and reports a path it cannot open.
        const rews::test::TempDir dir;
        const std::filesystem::path out = dir.path() / L"r.xml";
        CHECK(WriteReport(out.wstring(), rows, cols, ExportFormat::Xml));
        const std::vector<unsigned char> written = rews::test::ReadAll(out);
        CHECK(std::string(written.begin(), written.end()) == xml);
        CHECK(!WriteReport(dir.path().wstring(), rows, cols, ExportFormat::Tab));

        ExportFormat f = ExportFormat::Text;
        CHECK(FormatFromSwitch(L"/STABULAR", f) && f == ExportFormat::Tabular);
        CHECK(!FormatFromSwitch(L"/scomma", f));
    }
}

int main()
{
    HexAndDpapi();
    Parser();
    Exports();
    return rews::test::Report("rdpvTests");
}
