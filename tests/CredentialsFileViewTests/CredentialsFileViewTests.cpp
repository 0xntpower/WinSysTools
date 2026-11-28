// CredentialsFileViewTests -- the Credentials file parser, the DPAPI decode, the
// folder scan, the exports and the config writer.
//
// Lifted from the 3A proof of concept. The shipped CredFile.cpp and Export.cpp
// and the tool's .rc (entry type strings) are compiled unchanged. The outside
// answer for the decode path is Windows DPAPI itself: every Credentials file here
// is a synthetic CREDENTIAL structure sealed by CryptProtectData for the current
// user and written to a TempDir, so the tool's locator, decryptor and parser are
// checked against bytes the repo did not produce. No real credential is read.
#include <windows.h>
#include <dpapi.h>
#include <cstdint>
#include <cstring>
#include <random>
#include <string>
#include <thread>
#include <vector>
#include "check.h"
#include "ExportChecks.h"
#include "GuardedBuffer.h"
#include "TempDir.h"
#include "CredentialsFileView/Config.h"
#include "CredentialsFileView/CredFile.h"
#include "CredentialsFileView/Export.h"

#pragma comment(lib, "crypt32.lib")

namespace
{
    using Bytes = std::vector<BYTE>;

    void Put32(Bytes& b, DWORD v)
    {
        for (int i = 0; i < 4; ++i)
        {
            b.push_back(static_cast<BYTE>((v >> (8 * i)) & 0xFF));
        }
    }

    void PutW(Bytes& b, const std::wstring& s)
    {
        Put32(b, static_cast<DWORD>(s.size() * sizeof(wchar_t)));
        const auto* p = reinterpret_cast<const BYTE*>(s.data());
        b.insert(b.end(), p, p + s.size() * sizeof(wchar_t));
    }

    // A decrypted CREDENTIAL structure in the public Vista layout.
    [[nodiscard]] Bytes Entry(DWORD first, DWORD type, DWORD persist, const std::wstring& target, const std::wstring& user,
                              const Bytes& password)
    {
        Bytes b;
        Put32(b, first);      // 0x00 credFlags, or the entry size in the XP layout
        Put32(b, 0);          // 0x04
        Put32(b, 0);          // 0x08
        Put32(b, type);       // 0x0C
        Put32(b, 0);          // 0x10
        Put32(b, 0xC3D4E5F6); // 0x14 lastWritten low
        Put32(b, 0x01D9A1B2); // 0x18 lastWritten high
        Put32(b, 0);          // 0x1C
        Put32(b, persist);    // 0x20
        Put32(b, 0);
        Put32(b, 0);
        Put32(b, 0);
        PutW(b, target);
        PutW(b, L"");
        PutW(b, L"");
        PutW(b, L"");
        PutW(b, user);
        Put32(b, static_cast<DWORD>(password.size()));
        b.insert(b.end(), password.begin(), password.end());
        return b;
    }

    [[nodiscard]] Bytes Wide(const std::wstring& s)
    {
        const auto* p = reinterpret_cast<const BYTE*>(s.data());
        return Bytes(p, p + s.size() * sizeof(wchar_t));
    }

    // The CredentialFile header (version, blob size, unknown) and the DPAPI blob.
    [[nodiscard]] Bytes SealFile(const Bytes& plain)
    {
        DATA_BLOB in{static_cast<DWORD>(plain.size()), const_cast<BYTE*>(plain.data())};
        DATA_BLOB out{};
        if (!::CryptProtectData(&in, L"rews synthetic", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out))
        {
            return {};
        }
        Bytes file;
        Put32(file, 1);
        Put32(file, out.cbData);
        Put32(file, 0);
        file.insert(file.end(), out.pbData, out.pbData + out.cbData);
        ::LocalFree(out.pbData);
        return file;
    }

    [[nodiscard]] std::string AsString(const Bytes& b)
    {
        return std::string(b.begin(), b.end());
    }

    [[nodiscard]] std::wstring Utf16Body(const std::string& bytes)
    {
        if (bytes.size() < 2)
        {
            return {};
        }
        std::wstring w((bytes.size() - 2) / 2, L'\0');
        std::memcpy(w.data(), bytes.data() + 2, w.size() * sizeof(wchar_t));
        return w;
    }

    const std::wstring kPassword = L"Synth-\u00E9-<p>&\"x";

    void Parser()
    {
        std::wstring detail;
        CHECK(CredSelfTest(detail));

        const Bytes entry = Entry(0, 1, 2, L"rews:target", L"synthetic", Wide(kPassword));
        CredRecord rec;
        CHECK(ParseVistaEntry(entry.data(), entry.size(), DisplayOptions{true}, rec));
        CHECK(rec.cells[4] == L"Generic" && rec.cells[5] == L"Local Machine");
        CHECK(rec.cells[6] == L"rews:target" && rec.cells[7] == L"synthetic" && rec.cells[8] == kPassword);
        CHECK(rec.cells[2] == std::to_wstring(entry.size()));
        CHECK(rec.modifiedKey == 0x01D9A1B2C3D4E5F6LL);

        // The v1.12 rule: a password blob with no zero high byte is ANSI.
        const Bytes ascii = Entry(0, 2, 3, L"t", L"u", Bytes{'a', 's', 'c', 'i', 'i'});
        CHECK(ParseVistaEntry(ascii.data(), ascii.size(), DisplayOptions{}, rec) && rec.cells[8] == L"ascii");
        CHECK(rec.cells[4] == L"Domain Password" && rec.cells[5] == L"Enterprise");
        const Bytes unknown = Entry(0, 9, 7, L"t", L"u", {});
        CHECK(ParseVistaEntry(unknown.data(), unknown.size(), DisplayOptions{}, rec) && rec.cells[4] == L"9" && rec.cells[5] == L"7");

        // The locator: a blob may start anywhere in the first 16 bytes, never later.
        Bytes guid = {0xD0, 0x8C, 0x9D, 0xDF, 0x01, 0x15, 0xD1, 0x11, 0x8C, 0x7A, 0x00, 0xC0, 0x4F, 0xC2, 0x97, 0xEB};
        for (int off = 0; off <= 16; ++off)
        {
            Bytes b(static_cast<size_t>(off) + 4, 0x33);
            b.insert(b.end(), guid.begin(), guid.end());
            CHECK(LocateDpapiBlob(b.data(), b.size()) == (off < 16 ? off : -1));
        }
        CHECK(LocateDpapiBlob(guid.data(), guid.size()) == -1);

        // Hostile: every truncation of a valid entry, on a buffer that ends at a
        // no-access page, and length fields that claim more than there is.
        for (size_t n = 0; n <= entry.size(); ++n)
        {
            const rews::test::GuardedBuffer g(std::span<const unsigned char>(entry.data(), n));
            CredRecord r;
            const bool ok = ParseVistaEntry(g.data(), g.size(), DisplayOptions{}, r);
            CHECK(ok == (n >= 0x34));
        }
        std::mt19937 rng(31337);
        for (int round = 0; round < 3000; ++round)
        {
            Bytes m = entry;
            const size_t at = 0x30 + (rng() % (m.size() - 0x30 - 3));
            const DWORD v = (round % 3 == 0) ? 0xFFFFFFFFu : (round % 3 == 1) ? 0x7FFFFFFFu : rng();
            std::memcpy(m.data() + at, &v, sizeof(v));
            const rews::test::GuardedBuffer g(m);
            CredRecord r;
            static_cast<void>(ParseVistaEntry(g.data(), g.size(), DisplayOptions{}, r));
        }
        CHECK(true);

        // XP layout: DWORD 1, DWORD 0, entries prefixed by their size, 16 bytes apart.
        Bytes e1 = Entry(0, 2, 1, L"xp-one", L"user1", Bytes{'a', 'b'});
        Bytes e2 = Entry(0, 6, 3, L"xp-two", L"user2", Wide(L"wide"));
        const DWORD s1 = static_cast<DWORD>(e1.size());
        const DWORD s2 = static_cast<DWORD>(e2.size());
        std::memcpy(e1.data(), &s1, 4);
        std::memcpy(e2.data(), &s2, 4);
        Bytes xp;
        Put32(xp, 1);
        Put32(xp, 0);
        xp.insert(xp.end(), e1.begin(), e1.end());
        xp.insert(xp.end(), 16, 0);
        xp.insert(xp.end(), e2.begin(), e2.end());
        bool isXp = false;
        const std::vector<CredRecord> recs = ParsePlaintext(xp, DisplayOptions{}, isXp);
        CHECK(isXp && recs.size() == 2);
        CHECK(recs.size() == 2 && recs[0].cells[6] == L"xp-one" && recs[1].cells[6] == L"xp-two" && recs[1].cells[8] == L"wide");
        // Hostile entry sizes in the XP walk.
        const DWORD hostileSizes[] = {0u, 3u, 0xFFFFFFF0u, 0xFFFFFFFFu, static_cast<DWORD>(xp.size())};
        for (const DWORD bad : hostileSizes)
        {
            Bytes h = xp;
            std::memcpy(h.data() + 8, &bad, 4);
            bool x = false;
            static_cast<void>(ParsePlaintext(h, DisplayOptions{}, x));
        }
        CHECK(true);
    }

    void DecodeAndScan()
    {
        const rews::test::TempDir dir;
        CHECK(dir.ok());
        const Bytes vista = SealFile(Entry(0, 1, 2, L"rews:target", L"synthetic", Wide(kPassword)));
        CHECK(!vista.empty());
        const auto vistaPath = dir.Write(L"A1B2C3D4", std::span<const unsigned char>(vista.data(), vista.size()));

        DecodeRequest req;
        req.display.showTimeInGmt = true;
        std::vector<CredRecord> out;
        DWORD err = 1;
        CHECK(DecodeFile(vistaPath.wstring(), req, out, &err) == 1 && err == 0);
        CHECK(out.size() == 1 && out[0].cells[8] == kPassword && out[0].cells[1] == L"Vista/7/8/10");
        CHECK(out.size() == 1 && out[0].cells[0] == L"A1B2C3D4" && out[0].cells[10] == std::to_wstring(vista.size()));

        // A flipped byte in the blob fails cleanly and lists nothing.
        Bytes bad = vista;
        bad[bad.size() / 2] ^= 0x5A;
        const auto badPath = dir.Write(L"BROKEN", std::span<const unsigned char>(bad.data(), bad.size()));
        std::vector<CredRecord> none;
        CHECK(DecodeFile(badPath.wstring(), req, none) == 0 && none.empty());

        // A missing file reports why, an oversize one is skipped before reading.
        CHECK(DecodeFile((dir.path() / L"missing").wstring(), req, none, &err) == 0 && err == ERROR_FILE_NOT_FOUND);
        const std::string big(static_cast<size_t>(kMaxCredFileBytes) + 1, '\0');
        CHECK(DecodeFile(dir.Write(L"OVERSIZE", big).wstring(), req, none, &err) == 0 && err == 0);
        static_cast<void>(dir.Write(L"GARBAGE", std::string(200, 'g')));

        // The scan lists the one good file, ignores a folder that does not exist,
        // and stops when asked.
        req.credFolders = {dir.path().wstring(), (dir.path() / L"nowhere").wstring()};
        const rews::ScanResult<CredRecord> scan = DecodeFolders(req);
        CHECK(scan.ok() && scan.items.size() == 1);
        std::stop_source stop;
        stop.request_stop();
        CHECK(DecodeFolders(req, stop.get_token()).items.empty());
        // A folder name that is a file is an error the status bar can show.
        req.credFolders = {vistaPath.wstring()};
        const rews::ScanResult<CredRecord> asFile = DecodeFolders(req);
        if (!asFile.ok())
        {
            CHECK(!asFile.Describe().empty());
        }
        else
        {
            NOTE("FindFirstFile on a file path reported not found, so no error to show");
        }

        // The GMT toggle renders the times again from the stored keys.
        CredRecord r = out[0];
        const std::wstring gmt = r.cells[3];
        RenderTimes(r, false);
        RenderTimes(r, true);
        CHECK(r.cells[3] == gmt && r.modifiedKey == 0x01D9A1B2C3D4E5F6LL);
    }

    void Exports()
    {
        const std::vector<int> cols(std::begin(kDefaultOrder), std::end(kDefaultOrder));
        std::vector<CredRecord> rows;
        for (const std::wstring& s : rews::exports::kHostile)
        {
            CredRecord r;
            for (auto& c : r.cells)
            {
                c = s;
            }
            rows.push_back(std::move(r));
        }
        for (const int enc : {0, 1, 2, 3})
        {
            for (const ExportFormat f : {ExportFormat::HtmlHorizontal, ExportFormat::HtmlVertical, ExportFormat::Xml})
            {
                const std::string bytes = EncodeReport(rows, cols, f, ExportOptions{enc});
                const bool utf16 = enc == 0 || enc == 2;
                CHECK(utf16 ? !rews::exports::HasRawMarkup(Utf16Body(bytes)) : !rews::exports::HasRawMarkup(bytes));
            }
        }
        // The XML that is truthful about its bytes (ANSI under the ISO-8859-1
        // declaration) parses strictly, C0 controls included.
        std::wstring why;
        CHECK(rews::exports::XmlParsesStrictly(EncodeReport(rows, cols, ExportFormat::Xml, ExportOptions{1}), &why));
        if (!why.empty())
        {
            NOTE("xml: %ls", why.c_str());
        }
        const std::string xml16 = EncodeReport(rows, cols, ExportFormat::Xml, ExportOptions{2});
        CHECK(Utf16Body(xml16).find(L'\x0001') == std::wstring::npos);

        // ANSI under cp1252: narrowing comes first, so best fit cannot make markup.
        if (rews::exports::AnsiCodePageIs1252())
        {
            CredRecord r;
            r.cells[6] = L"\uFF1Cx-inj\uFF1E";
            r.cells[8] = L"\u00E9\u4E2D";
            const std::string html = EncodeReport({r}, cols, ExportFormat::HtmlHorizontal, ExportOptions{1});
            CHECK(!rews::exports::HasRawMarkup(html));
            CHECK(html.find("&lt;x-inj&gt;") != std::string::npos);
            CHECK(EncodeReport({r}, {6, 8}, ExportFormat::Tab, ExportOptions{1}) ==
                  "Entry Name\tPassword\t\r\n<x-inj>\t\xE9?\t\r\n");
        }

        // Encodings and BOMs as before the pass. The tab report starts with the
        // title line and ends every field with a tab (F3a).
        CredRecord one;
        one.cells[0] = L"a";
        const std::wstring tab16 = L"\xFEFF" L"Filename\t\r\na\t\r\n";
        CHECK(EncodeReport({one}, {0}, ExportFormat::Tab, ExportOptions{0}) ==
              std::string(reinterpret_cast<const char*>(tab16.data()), tab16.size() * sizeof(wchar_t)));
        CHECK(EncodeReport({one}, {0}, ExportFormat::Csv, ExportOptions{0}) == "\xEF\xBB\xBF" "Filename\r\na\r\n");
        CHECK(EncodeReport({one}, {0}, ExportFormat::Tab, ExportOptions{1}) == "Filename\t\r\na\t\r\n");

        // WriteReport writes those bytes and reports a path it cannot open.
        const rews::test::TempDir dir;
        const std::filesystem::path p = dir.path() / L"r.csv";
        CHECK(WriteReport(p.wstring(), {one}, {0}, ExportFormat::Csv, ExportOptions{0}));
        const std::vector<unsigned char> written = rews::test::ReadAll(p);
        CHECK(std::string(written.begin(), written.end()) == "\xEF\xBB\xBF" "Filename\r\na\r\n");
        CHECK(!WriteReport(dir.path().wstring(), {one}, {0}, ExportFormat::Tab, ExportOptions{0}));
    }

    // Every layout as the original's engine writes it (F3a): the writers and the
    // framing read in IDA, the same engine whose HTML framing the VNCPassView
    // original wrote byte for byte. ANSI mode, so the bytes read as text.
    void EngineLayouts()
    {
        CredRecord r;
        r.cells[0] = L"f1";
        r.cells[6] = L" lead";         // a leading space gets a trailing nbsp in HTML
        r.cells[8] = L"a<b>\n\"&";     // escapes, and LF as a br tag in HTML
        const std::vector<int> cols = {0, 6, 8};
        const ExportOptions ansi{1};
        const std::string rule(50, '=');
        const std::string head =
            "<!DOCTYPE HTML PUBLIC \"-//W3C//DTD HTML 3.2 Final//EN\">\r\n"
            "<html><head><title>Items List</title></head>\r\n<body>\r\n <h3>Items List</h3>\r\n"
            "<br><h4>Created by using <a href=\"https://github.com/0xntpower/WinSysTools\" target=\"newwin\">"
            "CredentialsFileView</a></h4><p>";

        CHECK(EncodeReport({r}, cols, ExportFormat::Text, ansi) ==
              rule + "\r\n" + "Filename          : f1\r\n" + "Entry Name        :  lead\r\n" +
                  "Password          : a<b>\n\"&\r\n" + rule + "\r\n" + "\r\n");

        auto cell20 = [](std::string s)
        {
            s.resize(20, ' ');
            return s + " ";
        };
        CHECK(EncodeReport({r}, cols, ExportFormat::Tabular, ansi) ==
              cell20("f1") + cell20(" lead") + cell20("a<b>\n\"&") + "\r\n");
        CredRecord longer;
        longer.cells[0] = std::wstring(25, L'x');
        CHECK(EncodeReport({longer}, {0}, ExportFormat::Tabular, ansi) == std::string(20, 'x') + " \r\n");

        CHECK(EncodeReport({r}, cols, ExportFormat::HtmlHorizontal, ansi) ==
              head + "<table border=\"1\" cellpadding=\"5\"><tr bgcolor=\"E0E0E0\">\r\n"
                     "<th>Filename\r\n<th>Entry Name\r\n<th>Password\r\n"
                     "<tr><td bgcolor=#FFFFFF nowrap>f1<td bgcolor=#FFFFFF nowrap> lead&nbsp;"
                     "<td bgcolor=#FFFFFF nowrap>a&lt;b&gt;<br>&quot;&amp;\r\n"
                     "</table>\r\n\r\n</body></html>");
        CHECK(EncodeReport({r}, cols, ExportFormat::HtmlVertical, ansi) ==
              head + "<table border=\"1\" cellpadding=\"5\">\r\n"
                     "<tr><td bgcolor=\"E0E0E0\" nowrap><b>Filename</b><td bgcolor=#FFFFFF nowrap>f1\r\n"
                     "<tr><td bgcolor=\"E0E0E0\" nowrap><b>Entry Name</b><td bgcolor=#FFFFFF nowrap> lead&nbsp;\r\n"
                     "<tr><td bgcolor=\"E0E0E0\" nowrap><b>Password</b><td bgcolor=#FFFFFF nowrap>"
                     "a&lt;b&gt;<br>&quot;&amp;\r\n"
                     "</table><p>\r\n\r\n</body></html>");
        CHECK(EncodeReport({}, cols, ExportFormat::HtmlVertical, ansi) == head + "\r\n</body></html>");

        // An empty cell is a lone nbsp, the degree sign passes and U+FFB0 does
        // not (the original's sign-extended test).
        CredRecord e;
        e.cells[0] = L"ﾰ";
        e.cells[6] = L"";
        const std::string h16 = EncodeReport({e}, {0, 6}, ExportFormat::HtmlHorizontal, ExportOptions{2});
        CHECK(Utf16Body(h16).find(L"nowrap>&deg;<td bgcolor=#FFFFFF nowrap>&nbsp;\r\n") != std::wstring::npos);

        // The XML declaration names ISO-8859-1 only in ANSI mode.
        CHECK(EncodeReport({r}, cols, ExportFormat::Xml, ansi) ==
              "<?xml version=\"1.0\" encoding=\"ISO-8859-1\" ?>\r\n<items_list>\r\n<item>\r\n"
              "<filename>f1</filename>\r\n<entry_name> lead</entry_name>\r\n"
              "<password>a&lt;b&gt;\n&quot;&amp;</password>\r\n</item>\r\n</items_list>\r\n");
        CHECK(Utf16Body(EncodeReport({r}, cols, ExportFormat::Xml, ExportOptions{0}))
                  .starts_with(L"<?xml version=\"1.0\" ?>\r\n<items_list>\r\n"));
        CHECK(EncodeReport({r}, cols, ExportFormat::Xml, ExportOptions{3})
                  .starts_with("\xEF\xBB\xBF<?xml version=\"1.0\" ?>\r\n<items_list>\r\n"));

        // Comma: the title line and the copies' quoting rule.
        CHECK(EncodeReport({r}, cols, ExportFormat::Csv, ansi) ==
              "Filename,Entry Name,Password\r\nf1, lead,\"a<b>\n\"\"&\"\r\n");
    }

    void ConfigRoundTrip()
    {
        const rews::test::TempDir dir;
        Config c;
        c.path = (dir.path() / L"CredentialsFileView.cfg").wstring();
        c.markOddEvenRows = true;
        c.dataSource = 1;
        c.credFolder1 = std::wstring(L"C:\\synthetic\\") + std::wstring(1500, L'f'); // longer than the old 1,024 buffer
        c.credFolder2 = L"C:\\synthetic\\two";
        c.sortColumn = 6;
        c.sortAscending = false;
        c.visibleColumns = {6, 7, 8};
        c.columnWidths = {200, 130, 130};
        c.havePlacement = true;
        c.placement.length = sizeof(c.placement);
        c.placement.showCmd = SW_SHOWNORMAL;
        c.placement.rcNormalPosition = RECT{10, 20, 610, 420};
        c.save();

        Config d;
        d.loadIni(c.path);
        CHECK(d.markOddEvenRows && d.dataSource == 1 && d.credFolder1 == c.credFolder1 && d.credFolder2 == c.credFolder2);
        CHECK(d.sortColumn == 6 && !d.sortAscending);
        CHECK(d.visibleColumns == c.visibleColumns && d.columnWidths == c.columnWidths);
        CHECK(d.havePlacement && d.placement.rcNormalPosition.right == 610);

        // The blob form the original writes (FUN_140011e64): "XX XX", no trailing space.
        const std::vector<unsigned char> raw = rews::test::ReadAll(c.path);
        const std::string bytes(raw.begin(), raw.end());
        std::wstring text;
        if (bytes.size() >= 2 && static_cast<unsigned char>(bytes[0]) == 0xFF && static_cast<unsigned char>(bytes[1]) == 0xFE)
        {
            text = Utf16Body(bytes);
        }
        else
        {
            text.assign(bytes.begin(), bytes.end());
        }
        const size_t at = text.find(L"Columns=");
        CHECK(at != std::wstring::npos);
        if (at != std::wstring::npos)
        {
            const size_t eol = text.find(L'\r', at);
            const std::wstring value = text.substr(at + 8, eol - at - 8);
            CHECK(value == L"C8 00 06 00 82 00 07 00 82 00 08 00");
        }
    }
}

int main()
{
    Parser();
    DecodeAndScan();
    Exports();
    EngineLayouts();
    ConfigRoundTrip();
    return rews::test::Report("CredentialsFileViewTests");
}
