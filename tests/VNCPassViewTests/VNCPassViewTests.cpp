// VNCPassViewTests -- the VNC decode path and the six export formats against outside answers.
//
// The shipped Des.cpp, VncEnumerator.cpp and Export.cpp are compiled unchanged.
// Every answer comes from outside the code: the FIPS DES vector, the key bytes of
// the original binary (sub_4088EF), the published VNC ciphertext of "Secure!",
// Windows CNG DES-ECB over random keys and blocks, and the bytes the original
// VNCPassView.exe wrote for two seeded synthetic values (2026-11-22, see
// analysis\VNCPassView.md). No real VNC password is read.
#include <windows.h>
#include <cstdint>
#include <cstring>
#include <random>
#include <string>
#include <vector>
#include "check.h"
#include "ExportChecks.h"
#include "GuardedBuffer.h"
#include "Oracles.h"
#include "TempDir.h"
#include "VNCPassView/Columns.h"
#include "VNCPassView/Des.h"
#include "VNCPassView/Export.h"
#include "VNCPassView/VncPassword.h"

namespace
{
    // The bit order d3des uses for each key byte is the reverse of textbook DES.
    [[nodiscard]] uint8_t Mirror(uint8_t b)
    {
        uint8_t r = 0;
        for (int i = 0; i < 8; ++i)
        {
            r = static_cast<uint8_t>(r | (((b >> i) & 1u) << (7 - i)));
        }
        return r;
    }

    // Published VNC ciphertext of "Secure!".
    const uint8_t kSecure[8] = {0xD7, 0xA5, 0x14, 0xD8, 0xC5, 0x56, 0xAA, 0xDE};

    // Synthetic 48-byte blob, made with .NET DES (outside this code). Its plaintext is
    // <b>&"q' then byte E9, ABCDEFGHIJKLMNOP, byte 01, QRSTUVWXYZ012345, then NULs.
    const uint8_t kHostileBlob[48] = {
        0xBF, 0xDA, 0x55, 0x53, 0x74, 0x33, 0xD4, 0x69, 0x59, 0xA0, 0x48, 0x00, 0xB1, 0x11, 0xAD, 0xB0,
        0x21, 0x64, 0xDC, 0x5C, 0xCD, 0x52, 0xF0, 0x0F, 0x3A, 0xDD, 0xBA, 0xE1, 0xE4, 0x17, 0xAA, 0xD5,
        0x83, 0xC7, 0x41, 0xFB, 0xBE, 0x4A, 0x7F, 0xD0, 0x7E, 0xFA, 0x1A, 0x84, 0x6C, 0x31, 0x1C, 0x61,
    };
    const wchar_t* const kHostilePlain = L"<b>&\"q'\u00E9" L"ABCDEFGHIJKLMNOP\x0001" L"QRSTUVWXYZ012345";

    // What the original wrote for the two seeded values, the ORL WinVNC3 one holding
    // kHostileBlob and the TightVNC one holding kSecure. The credit link is the
    // recreation's, the rest is the original's bytes.
    const char* const kOrigText =
        "==================================================\r\n"
        "Password Type     : Current User\r\n"
        "Version           : 3\r\n"
        "Password          : <b>&\"q'\xE9" "ABCDEFGHIJKLMNOP\x01" "QRSTUVWXYZ012345\r\n"
        "==================================================\r\n"
        "\r\n"
        "==================================================\r\n"
        "Password Type     : Current User\r\n"
        "Version           : \r\n"
        "Password          : Secure!\r\n"
        "==================================================\r\n"
        "\r\n";

    const char* const kOrigTab =
        "Current User\t3\t<b>&\"q'\xE9" "ABCDEFGHIJKLMNOP\x01" "QRSTUVWXYZ012345\t\r\n"
        "Current User\t\tSecure!\t\r\n";

    const char* const kOrigTabular =
        "Current User                   3                              <b>&\"q'\xE9" "ABCDEFGHIJKLMNOP\x01" "QRSTU \r\n"
        "Current User                                                  Secure!                        \r\n";

    const char* const kOrigHtml =
        "<!DOCTYPE HTML PUBLIC \"-//W3C//DTD HTML 3.2 Final//EN\">\r\n"
        "<html><head><title>VNC Passwords</title></head>\r\n"
        "<body>\r\n"
        " <h3>VNC Passwords</h3>\r\n"
        "<br><h4>Created by using <a href=\"https://github.com/0xntpower/WinSysTools\" target=\"newwin\">VNCPassView</a></h4><p><table border=\"1\" cellpadding=\"5\"><tr bgcolor=\"E0E0E0\">\r\n"
        "<th>Password Type\r\n"
        "<th>Version\r\n"
        "<th>Password\r\n"
        "<tr><td bgcolor=#FFFFFF nowrap>Current User<td bgcolor=#FFFFFF nowrap>3<td bgcolor=#FFFFFF nowrap>&lt;b&gt;&amp;&quot;q'\xE9" "ABCDEFGHIJKLMNOP\x01" "QRSTUVWXYZ012345\r\n"
        "<tr><td bgcolor=#FFFFFF nowrap>Current User<td bgcolor=#FFFFFF nowrap>&nbsp;<td bgcolor=#FFFFFF nowrap>Secure!\r\n"
        "</table>\r\n"
        "\r\n"
        "</body></html>";

    const char* const kOrigVerHtml =
        "<!DOCTYPE HTML PUBLIC \"-//W3C//DTD HTML 3.2 Final//EN\">\r\n"
        "<html><head><title>VNC Passwords</title></head>\r\n"
        "<body>\r\n"
        " <h3>VNC Passwords</h3>\r\n"
        "<br><h4>Created by using <a href=\"https://github.com/0xntpower/WinSysTools\" target=\"newwin\">VNCPassView</a></h4><p><table border=\"1\" cellpadding=\"5\">\r\n"
        "<tr><td bgcolor=\"E0E0E0\" nowrap><b>Password Type</b><td bgcolor=#FFFFFF nowrap>Current User\r\n"
        "<tr><td bgcolor=\"E0E0E0\" nowrap><b>Version</b><td bgcolor=#FFFFFF nowrap>3\r\n"
        "<tr><td bgcolor=\"E0E0E0\" nowrap><b>Password</b><td bgcolor=#FFFFFF nowrap>&lt;b&gt;&amp;&quot;q'\xE9" "ABCDEFGHIJKLMNOP\x01" "QRSTUVWXYZ012345\r\n"
        "</table><p>\r\n"
        "<table border=\"1\" cellpadding=\"5\">\r\n"
        "<tr><td bgcolor=\"E0E0E0\" nowrap><b>Password Type</b><td bgcolor=#FFFFFF nowrap>Current User\r\n"
        "<tr><td bgcolor=\"E0E0E0\" nowrap><b>Version</b><td bgcolor=#FFFFFF nowrap>&nbsp;\r\n"
        "<tr><td bgcolor=\"E0E0E0\" nowrap><b>Password</b><td bgcolor=#FFFFFF nowrap>Secure!\r\n"
        "</table><p>\r\n"
        "\r\n"
        "</body></html>";

    // The original keeps the 01 byte, which no XML parser accepts. The recreation
    // drops C0 controls in XML (S-L10), the only byte that differs.
    const char* const kOrigXmlWithoutC0 =
        "<?xml version=\"1.0\"  encoding=\"ISO-8859-1\" ?>\r\n"
        "<vnc_passwords>\r\n"
        "<item>\r\n"
        "<password_type>Current User</password_type>\r\n"
        "<version>3</version>\r\n"
        "<password>&lt;b&gt;&amp;&quot;q'\xE9" "ABCDEFGHIJKLMNOPQRSTUVWXYZ012345</password>\r\n"
        "</item>\r\n"
        "<item>\r\n"
        "<password_type>Current User</password_type>\r\n"
        "<version></version>\r\n"
        "<password>Secure!</password>\r\n"
        "</item>\r\n"
        "</vnc_passwords>\r\n";

    [[nodiscard]] std::vector<int> AllColumns()
    {
        std::vector<int> cols;
        for (int c = 0; c < kColumnCount; ++c)
        {
            cols.push_back(c);
        }
        return cols;
    }

    [[nodiscard]] VncPassword Row(Hive hive, VncVersion ver, std::wstring password)
    {
        VncPassword r;
        r.hive = hive;
        r.version = ver;
        r.password = std::move(password);
        return r;
    }

    void DesCore()
    {
        CHECK(des::selfTest());

        // FIPS 46 style vector, key 133457799BBCDFF1.
        const uint8_t fipsKey[8] = {0x13, 0x34, 0x57, 0x79, 0x9B, 0xBC, 0xDF, 0xF1};
        const uint8_t fipsPlain[8] = {0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF};
        const uint8_t fipsCipher[8] = {0x85, 0xE8, 0x13, 0x54, 0x0F, 0x0A, 0xB4, 0x05};
        uint8_t got[8] = {};
        des::encryptBlock(fipsKey, fipsPlain, got);
        CHECK(std::memcmp(got, fipsCipher, 8) == 0);
        des::decryptBlock(fipsKey, fipsCipher, got);
        CHECK(std::memcmp(got, fipsPlain, 8) == 0);

        // The original writes 17 52 6B 06 23 4E 58 07 in sub_4088EF and d3des reads it low bit first.
        const uint8_t d3desKey[8] = {0x17, 0x52, 0x6B, 0x06, 0x23, 0x4E, 0x58, 0x07};
        for (int i = 0; i < 8; ++i)
        {
            CHECK(des::kVncKey[static_cast<size_t>(i)] == Mirror(d3desKey[i]));
        }

        CHECK(des::vncDecrypt(kSecure, 8) == "Secure!");

        // Under one whole block there is nothing to decrypt.
        CHECK(des::vncDecrypt(kSecure, 0).empty());
        CHECK(des::vncDecrypt(kSecure, 7).empty());

        // Differential against CNG over random keys and blocks, both directions.
        std::mt19937_64 rng(12345);
        int agree = 0;
        bool cngOk = true;
        constexpr int kRounds = 2000;
        for (int n = 0; n < kRounds && cngOk; ++n)
        {
            uint8_t key[8] = {};
            uint8_t in[8] = {};
            uint8_t mine[8] = {};
            uint8_t os[8] = {};
            for (auto& x : key)
            {
                x = static_cast<uint8_t>(rng());
            }
            for (auto& x : in)
            {
                x = static_cast<uint8_t>(rng());
            }
            des::encryptBlock(key, in, mine);
            cngOk = rews::oracle::DesEcb(key, in, os, false);
            agree += std::memcmp(mine, os, 8) == 0 ? 1 : 0;
            des::decryptBlock(key, in, mine);
            cngOk = cngOk && rews::oracle::DesEcb(key, in, os, true);
            agree += std::memcmp(mine, os, 8) == 0 ? 1 : 0;
        }
        CHECK(cngOk);
        CHECK(agree == 2 * kRounds);
    }

    void DecodePath()
    {
        // The registry path and the UltraVNC passwd= hex path end in the same decoder.
        CHECK(DecodeVncPassword(kSecure, 8) == L"Secure!");
        CHECK(VncHexToBytes(L"d7a514d8c556aade") == std::vector<unsigned char>(kSecure, kSecure + 8));
        CHECK(VncHexToBytes(L"D7 A5 14 D8 C5 56 AA DE") == std::vector<unsigned char>(kSecure, kSecure + 8));
        const std::vector<unsigned char> fromIni = VncHexToBytes(L"d7a514d8c556aade");
        CHECK(DecodeVncPassword(fromIni.data(), fromIni.size()) == L"Secure!");

        // Pinned edges of sub_403382 as recreated: a trailing odd digit is ignored,
        // blank text gives nothing, and a pair stops at the first non-hex digit.
        CHECK(VncHexToBytes(L"d7a") == std::vector<unsigned char>{0xD7});
        CHECK(VncHexToBytes(L"").empty());
        CHECK(VncHexToBytes(L"   ").empty());
        CHECK(VncHexToBytes(L"zz41") == (std::vector<unsigned char>{0x00, 0x41}));

        // A byte of 0x80 or more is one ANSI character, never a sign-extended one.
        const std::wstring hostile = DecodeVncPassword(kHostileBlob, sizeof(kHostileBlob));
        if (rews::exports::AnsiCodePageIs1252())
        {
            CHECK(hostile == kHostilePlain);
        }
        else
        {
            NOTE("ANSI code page is %u, not 1252: the E9 byte check is skipped", ::GetACP());
        }
        bool noSignExtension = true;
        for (const wchar_t ch : hostile)
        {
            noSignExtension = noSignExtension && ch < 0xFF00;
        }
        CHECK(noSignExtension);

        // CNG encrypts random passwords with the VNC key, the tool decrypts them back.
        std::mt19937 rng(777);
        int agree = 0;
        constexpr int kRounds = 500;
        for (int n = 0; n < kRounds; ++n)
        {
            uint8_t plain[8] = {};
            const int len = 1 + static_cast<int>(rng() % 8);
            std::wstring expect;
            for (int i = 0; i < len; ++i)
            {
                plain[i] = static_cast<uint8_t>(0x21 + rng() % 0x5E);
                expect += static_cast<wchar_t>(plain[i]);
            }
            uint8_t cipher[8] = {};
            if (rews::oracle::DesEcb(des::kVncKey.data(), plain, cipher, false) && DecodeVncPassword(cipher, 8) == expect)
            {
                ++agree;
            }
        }
        CHECK(agree == kRounds);
    }

    void HostileInputs()
    {
        // Every length from 0 to 64 over a buffer that ends at a no-access page.
        std::mt19937 rng(99);
        bool sane = true;
        for (size_t n = 0; n <= 64; ++n)
        {
            std::vector<unsigned char> bytes(n);
            for (auto& b : bytes)
            {
                b = static_cast<unsigned char>(rng());
            }
            const rews::test::GuardedBuffer g(bytes);
            CHECK(g.ok());
            const std::wstring pw = DecodeVncPassword(g.data(), g.size());
            sane = sane && pw.size() <= n;
        }
        CHECK(sane);

        // Random hex-ish text, including odd lengths and stray characters.
        const wchar_t kAlphabet[] = L"0123456789abcdefABCDEF xyz";
        bool bounded = true;
        for (int round = 0; round < 2000; ++round)
        {
            std::wstring s(rng() % 80, L' ');
            for (auto& ch : s)
            {
                ch = kAlphabet[rng() % (std::size(kAlphabet) - 1)];
            }
            bounded = bounded && VncHexToBytes(s).size() <= s.size() / 2;
        }
        CHECK(bounded);
    }

    void ExportsMatchOriginal()
    {
        if (!rews::exports::AnsiCodePageIs1252())
        {
            NOTE("ANSI code page is %u, not 1252: the byte comparison with the original is skipped", ::GetACP());
            return;
        }
        // The two rows the original listed, in its order.
        const std::vector<VncPassword> rows = {
            Row(Hive::CurrentUser, VncVersion::Vnc3, DecodeVncPassword(kHostileBlob, sizeof(kHostileBlob))),
            Row(Hive::CurrentUser, VncVersion::TightVNC, DecodeVncPassword(kSecure, 8)),
        };
        const std::vector<int> cols = AllColumns();
        CHECK(EncodeReport(rows, cols, ExportFormat::Text) == kOrigText);
        CHECK(EncodeReport(rows, cols, ExportFormat::Tab) == kOrigTab);
        CHECK(EncodeReport(rows, cols, ExportFormat::Tabular) == kOrigTabular);
        CHECK(EncodeReport(rows, cols, ExportFormat::HtmlHorizontal) == kOrigHtml);
        CHECK(EncodeReport(rows, cols, ExportFormat::HtmlVertical) == kOrigVerHtml);
        CHECK(EncodeReport(rows, cols, ExportFormat::Xml) == kOrigXmlWithoutC0);
        CHECK(rews::exports::XmlParsesStrictly(EncodeReport(rows, cols, ExportFormat::Xml)));

        // WriteReport writes exactly those bytes, and reports a path it cannot open.
        const rews::test::TempDir dir;
        CHECK(dir.ok());
        const std::filesystem::path out = dir.path() / L"vnc.html";
        CHECK(WriteReport(out.wstring(), rows, cols, ExportFormat::HtmlHorizontal));
        const std::vector<unsigned char> written = rews::test::ReadAll(out);
        CHECK(std::string(written.begin(), written.end()) == kOrigHtml);
        CHECK(!WriteReport(dir.path().wstring(), rows, cols, ExportFormat::Tab));
    }

    void ExportsUnderHostileText()
    {
        const std::vector<int> cols = AllColumns();
        std::vector<VncPassword> rows;
        for (const std::wstring& s : rews::exports::kHostile)
        {
            rows.push_back(Row(Hive::System, VncVersion::UltraVNC, s));
        }
        for (const ExportFormat f : {ExportFormat::HtmlHorizontal, ExportFormat::HtmlVertical, ExportFormat::Xml})
        {
            CHECK(!rews::exports::HasRawMarkup(BuildReport(rows, cols, f)));
            CHECK(!rews::exports::HasRawMarkup(EncodeReport(rows, cols, f)));
        }
        std::wstring why;
        CHECK(rews::exports::XmlParsesStrictly(EncodeReport(rows, cols, ExportFormat::Xml), &why));
        if (!why.empty())
        {
            NOTE("xml: %ls", why.c_str());
        }
        CHECK(rews::exports::XmlParsesStrictly(EncodeReport({}, cols, ExportFormat::Xml)));

        // The ANSI writer under cp1252: best fit would turn the fullwidth sentinel into
        // markup if it narrowed after escaping. It narrows first.
        if (rews::exports::AnsiCodePageIs1252())
        {
            CHECK(rews::exports::NarrowAnsi(L"\uFF1Cx-inj\uFF1E", 1252) == "<x-inj>");
            const std::vector<VncPassword> one = {Row(Hive::System, VncVersion::Vnc3, L"\uFF1Cx-inj\uFF1E")};
            CHECK(!rews::exports::HasRawMarkup(EncodeReport(one, cols, ExportFormat::HtmlHorizontal)));
            CHECK(EncodeReport(one, cols, ExportFormat::Tab) == "System\t3\t<x-inj>\t\r\n");
        }
    }

    void Switches()
    {
        ExportFormat f = ExportFormat::Text;
        CHECK(FormatFromSwitch(L"/STAB", f) && f == ExportFormat::Tab);
        CHECK(FormatFromSwitch(L"/sXml", f) && f == ExportFormat::Xml);
        CHECK(FormatFromSwitch(L"/stabular", f) && f == ExportFormat::Tabular);
        CHECK(!FormatFromSwitch(L"/stabx", f));
        CHECK(!FormatFromSwitch(L"stab", f));
    }
}

int main()
{
    DesCore();
    DecodePath();
    HostileInputs();
    ExportsMatchOriginal();
    ExportsUnderHostileText();
    Switches();
    return rews::test::Report("VNCPassViewTests");
}
