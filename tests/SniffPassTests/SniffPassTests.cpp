// SniffPassTests -- the SniffPass parser, Base64, exports and config, against
// answers from outside the code.
//
// Base64: RFC 4648 section 10, Windows' own CryptStringToBinaryA on 2,000 random
// canonical encodings, and the eight non-canonical inputs pinned to the bytes the
// original's sub_140001CA8 produces (derived from its decompiled loop, T-M4).
// Parser: the shipped vectors, the 3A negative vectors and the quirks of the
// original's sub_14000DCF0, with the expected result read from its decompiled
// control flow, then hostile connections and random fragment soup (run under ASan
// in the Asan configuration). Exports: the shared hostile sentinels in every
// format (T-H5). Config: the .cfg the original wrote, with an invented adapter id,
// loaded and saved byte for byte (T-M9). Every value is invented. No capture runs.
#include <windows.h>
#include <random>
#include <string>
#include <vector>
#include "check.h"
#include "ExportChecks.h"
#include "Oracles.h"
#include "TempDir.h"
#include "SniffPass/CredParser.h"
#include "SniffPass/Columns.h"
#include "SniffPass/Records.h"
#include "SniffPass/Export.h"
#include "SniffPass/Config.h"
#include "SniffPass/Capture.h"
#include "common/DllSearch.h"

namespace
{
    Connection Conn(std::vector<std::string> segs, uint16_t port = 110)
    {
        Connection c;
        c.aIP = 0x0100007F;
        c.bIP = 0x0101A8C0;
        c.aPort = 1050;
        c.bPort = port;
        c.segments = std::move(segs);
        return c;
    }

    std::vector<Credential> Parse(std::vector<std::string> segs, uint16_t port = 110)
    {
        std::vector<Credential> out;
        ParseConnection(Conn(std::move(segs), port), out);
        return out;
    }

    bool One(const std::vector<Credential>& got, int proto, const std::string& user, const std::string& pass)
    {
        return got.size() == 1 && got[0].protocol == proto && got[0].user == user && got[0].pass == pass;
    }

    std::string Hex(const std::string& s)
    {
        static const char* hx = "0123456789abcdef";
        std::string out;
        for (const char c : s)
        {
            const auto b = static_cast<unsigned char>(c);
            out += hx[b >> 4];
            out += hx[b & 0xF];
        }
        return out;
    }

    void Base64()
    {
        // RFC 4648 section 10.
        const char* rfc[][2] = {{"", ""},         {"Zg==", "f"},         {"Zm8=", "fo"},      {"Zm9v", "foo"},
                                {"Zm9vYg==", "foob"}, {"Zm9vYmE=", "fooba"}, {"Zm9vYmFy", "foobar"}};
        for (auto& v : rfc)
        {
            CHECK(Base64Decode(v[0]) == v[1]);
        }

        // Every canonical encoding of random bytes decodes as the OS decodes it.
        std::mt19937 rng(99);
        int agree = 0;
        constexpr int kRounds = 2000;
        for (int n = 0; n < kRounds; ++n)
        {
            std::string raw(rng() % 64 + 1, '\0');
            for (char& c : raw)
            {
                c = static_cast<char>(rng());
            }
            std::string os;
            const std::string enc = rews::oracle::Base64Encode(raw);
            agree += (rews::oracle::Base64Decode(enc, os) && os == raw && Base64Decode(enc) == raw) ? 1 : 0;
        }
        CHECK(agree == kRounds);

        // The eight non-canonical inputs, as hex of the bytes the original returns.
        // Under three characters nothing is decoded. A short last group reads the
        // terminator as 0. Characters outside the alphabet count as 0. The OS differs
        // on all but one of these.
        CHECK(Hex(Base64Decode("Zm9")) == "666f40");
        CHECK(Base64Decode("Zm").empty());
        CHECK(Base64Decode("Z").empty());
        CHECK(Hex(Base64Decode("Zm9v YmFy")) == "666f6f018985");
        CHECK(Hex(Base64Decode("Zm9v\r\nYmFy")) == "666f6f000626");
        CHECK(Hex(Base64Decode("!!!!")) == "000000");
        CHECK(Hex(Base64Decode("Zm9v===")) == "666f6f00");
        CHECK(Hex(Base64Decode("=Zm9v")) == "0199bd");
        // The input is read as a C string.
        CHECK(Base64Decode(std::string("Zm9v\0YmFy", 9)) == "foo");
    }

    void ParserVectors()
    {
        std::string report;
        CHECK(RunParserSelfTest(report));
        CHECK(report.find("FAIL") == std::string::npos);

        // 3A negative vectors. The original never reads the server's verdict.
        CHECK(One(Parse({"USER alice\r\n", "+OK\r\n", "PASS wrong\r\n", "-ERR auth failed\r\n"}), PROTO_POP3, "alice", "wrong"));
        CHECK(One(Parse({"USER bob\r\n", "331 Password required\r\n", "PASS x\r\n", "530 Login incorrect\r\n"}, 21), PROTO_FTP, "bob", "x"));
        CHECK(One(Parse({"a1 LOGIN \"carol x\" \"p w\"\r\n", "a1 NO\r\n"}, 143), PROTO_IMAP, "carol x", "p w"));
        // A second USER keeps the first, and its line is the "reply" that decides the protocol.
        CHECK(One(Parse({"USER a\r\n", "USER b\r\n", "+OK\r\n", "PASS p\r\n"}), PROTO_UNKNOWN, "a", "p"));
        CHECK(One(Parse({"user a\r\n", "+ok\r\n", "pass p\r\n"}), PROTO_POP3, "a", "p"));
        CHECK(Parse({"PASS early\r\n", "USER late\r\n"}).empty());
        CHECK(Parse({"AUTH PLAIN AGFsaWNlAHNlY3JldA==\r\n", "235 ok\r\n"}, 25).empty());
        CHECK(Parse({"AUTH PLAIN\r\n", "334\r\n", "AGFsaWNlAHNlY3JldA==\r\n", "235 ok\r\n"}, 25).empty());
        const auto two = Parse({"USER a\r\n", "+OK\r\n", "PASS 1\r\n", "USER b\r\n", "+OK\r\n", "PASS 2\r\n"});
        CHECK(two.size() == 2 && two[0].user == "a" && two[0].pass == "1" && two[1].user == "b" && two[1].pass == "2");
        CHECK(two.size() == 2 && two[0].protocol == PROTO_POP3 && two[1].protocol == PROTO_POP3);

        // Quirks of sub_14000DCF0 the recreation now follows.
        // An empty PASS does not close the record, a later PASS does.
        CHECK(Parse({"USER a\r\n", "+OK\r\n", "PASS \r\n"}).empty());
        CHECK(One(Parse({"USER a\r\n", "+OK\r\n", "PASS \r\n", "PASS late\r\n"}), PROTO_POP3, "a", "late"));
        // An empty IMAP tag matches the next line, whatever it is.
        CHECK(One(Parse({"\"\" LOGIN x y\r\n", "* BYE\r\n"}, 143), PROTO_IMAP, "x", "y"));
        // The end of the line closes an open quote.
        CHECK(One(Parse({"a1 LOGIN x \"y z\r\n", "a1 OK\r\n"}, 143), PROTO_IMAP, "x", "y z"));
        // Leading spaces inside quotes are dropped by a counting loop that stops early.
        CHECK(One(Parse({"a1 LOGIN \" u\" \"    p\"\r\n", "a1 OK\r\n"}, 143), PROTO_IMAP, "u", " p"));
        // A token runs from the first opening quote to the last closing one.
        CHECK(One(Parse({"a1 LOGIN \"a\"\"b\" c\r\n", "a1 OK\r\n"}, 143), PROTO_IMAP, "a\"\"b", "c"));
        // A double space makes an empty token, so five tokens and no login.
        CHECK(Parse({"a1  LOGIN x y\r\n", "a1 OK\r\n"}, 143).empty());
        // A decoded NUL ends the value, so a colon after it is never seen.
        CHECK(Parse({"GET / HTTP/1.1\r\nAuthorization: Basic " + rews::oracle::Base64Encode(std::string("ab\0c:d", 6)) +
                     "\r\n\r\n"}, 80).empty());
        // GET must be the first line of its segment.
        CHECK(Parse({"Host: x\r\nGET / HTTP/1.1\r\nAuthorization: Basic d2VidXNlcjp3M2JwNHNz\r\n\r\n"}, 80).empty());
        // HTTP keeps the endpoints as seen, the others swap them.
        const auto http = Parse({"GET / HTTP/1.1\r\nAuthorization: Basic d2VidXNlcjp3M2JwNHNz\r\n\r\n"}, 80);
        CHECK(http.size() == 1 && http[0].localIP == 0x0100007F && http[0].localPort == 1050 && http[0].remotePort == 80);
        const auto pop = Parse({"USER a\r\n", "+OK\r\n", "PASS p\r\n"});
        CHECK(pop.size() == 1 && pop[0].localIP == 0x0101A8C0 && pop[0].localPort == 110 && pop[0].remotePort == 1050);
    }

    void ParserHostile()
    {
        const std::vector<Connection> hostile = {
            Conn({}),
            Conn({"", "", ""}),
            Conn({std::string("USER \0x\r\n", 9), "+OK\r\n", "PASS \r\n"}),
            Conn({"USER\r\n", "PASS\r\n"}, 21),
            Conn({"a1 LOGIN \"\" \"\"\r\n", "a1 OK\r\n"}, 143),
            Conn({"a1 LOGIN \"unterminated pass\r\n", "a1 OK\r\n"}, 143),
            Conn({"\"\"\"\" LOGIN x y\r\n", "\"\" OK\r\n"}, 143),
            Conn({"AUTH LOGIN\r\n", "334 x\r\n", "====\r\n", "334 y\r\n", "@@@@\r\n"}, 25),
            Conn({"GET / HTTP/1.1\r\nAuthorization: Basic\r\n\r\n"}, 80),
            Conn({"GET / HTTP/1.1\r\nAuthorization: Basic =\r\n\r\n"}, 80),
            Conn({"GET / HTTP/1.1\r\nAuthorization: Basic " + std::string(100000, 'A') + "\r\n\r\n"}, 80),
            Conn({std::string(1 << 20, 'U')}),
            Conn({"\r\r\r\n\n\n\r\n"}),
            Conn({std::string(70000, ' ') + "USER " + std::string(70000, 'u') + "\r\n", "+\r\n", "PASS p\r\n"}),
        };
        size_t rows = 0;
        for (const Connection& c : hostile)
        {
            std::vector<Credential> out;
            ParseConnection(c, out);
            rows += out.size();
        }
        CHECK(rows < 100);

        std::mt19937 rng(7);
        const char* frags[] = {"USER ", "PASS ", "+OK", "-ERR", "331 ", "a1 ", "LOGIN ", "\"", "AUTH LOGIN",
                               "334 ", "GET ", "Authorization: Basic ", "ZGVtbw==", "\r\n", "\r", "\n", " ", "\t", "x", "="};
        for (int n = 0; n < 20000; ++n)
        {
            Connection c = Conn({});
            const int segs = static_cast<int>(rng() % 8);
            for (int s = 0; s < segs; ++s)
            {
                std::string seg;
                const int parts = static_cast<int>(rng() % 10);
                for (int p = 0; p < parts; ++p)
                {
                    seg += frags[rng() % (sizeof(frags) / sizeof(frags[0]))];
                }
                c.segments.push_back(seg);
            }
            std::vector<Credential> out;
            ParseConnection(c, out);
        }
        CHECK(true);
    }

    void Exports()
    {
        SYSTEMTIME st{};
        st.wYear = 2026;
        st.wMonth = 11;
        st.wDay = 17;
        st.wHour = 12;
        std::vector<PasswordRecord> recs;
        int idx = 1;
        for (const std::wstring& h : rews::exports::kHostile)
        {
            Credential c;
            c.protocol = PROTO_POP3;
            c.localIP = 0x0100007F;
            c.remoteIP = 0x0101A8C0;
            c.localPort = 1050;
            c.remotePort = 110;
            c.user = rews::exports::NarrowAnsi(h, CP_ACP);
            c.pass = c.user;
            PasswordRecord r = MakeRecord(c, idx++, st);
            r.cells[6] = h; // the display cells hold UTF-16, as a live row would
            r.cells[7] = h;
            recs.push_back(r);
        }
        ExportRequest req;
        for (int i = 0; i < kColumnCount; ++i)
        {
            req.columns.push_back(i);
        }
        req.addHeaderLine = true;
        req.rowCount = static_cast<int>(recs.size());
        req.cell = [&recs](int row, int col) { return recs[static_cast<size_t>(row)].column(col); };

        for (const ExportFormat f : {ExportFormat::HtmlHorizontal, ExportFormat::HtmlVertical, ExportFormat::Xml})
        {
            const std::string out = BuildReport(req, f);
            CHECK(!out.empty());
            CHECK(!rews::exports::HasRawMarkup(out));
            CHECK(out.find("a&amp;b") != std::string::npos);
        }
        std::wstring why;
        const std::string xml = BuildReport(req, ExportFormat::Xml);
        CHECK(rews::exports::XmlParsesStrictly(xml, &why));
        CHECK(xml.find('\x01') == std::string::npos && xml.find('\x1F') == std::string::npos);
        CHECK(xml.find("<user>tab\there</user>") != std::string::npos);
        // HTML keeps the controls, as the original does.
        CHECK(BuildReport(req, ExportFormat::HtmlHorizontal).find('\x01') != std::string::npos);

        // CSV: quoted where a cell holds a comma, a quote or a line break. Formula
        // cells pass through by design (S-L9, lead decision).
        const std::string csv = BuildReport(req, ExportFormat::Comma);
        CHECK(csv.find("\"\"\"quoted\"\"\"") != std::string::npos);
        CHECK(csv.find("\"line1\r\nline2\"") != std::string::npos);
        CHECK(!rews::exports::CsvFormulaCells(csv).empty());

        // Every format reaches the file byte for byte, and failures are reported.
        const rews::test::TempDir dir;
        CHECK(dir.ok());
        for (const ExportFormat f : {ExportFormat::Text, ExportFormat::Tab, ExportFormat::Tabular, ExportFormat::HtmlHorizontal,
                                     ExportFormat::HtmlVertical, ExportFormat::Xml, ExportFormat::Comma})
        {
            const std::filesystem::path p = dir.path() / L"r.txt";
            CHECK(WriteReport(p.wstring(), req, f));
            const std::vector<unsigned char> got = rews::test::ReadAll(p);
            CHECK(std::string(got.begin(), got.end()) == BuildReport(req, f));
        }
        CHECK(!WriteReport((dir.path() / L"missing" / L"r.txt").wstring(), req, ExportFormat::Tab));
        CHECK(WriteReport(std::wstring(), req, ExportFormat::Tab));
    }

    void ConfigRoundTrip()
    {
        const std::vector<unsigned char> original = rews::test::ReadAll(rews::test::FixturePath(L"cfg\\SniffPass_original.cfg"));
        CHECK(!original.empty());
        const rews::test::TempDir dir;
        CHECK(dir.ok());
        const std::filesystem::path in = dir.Write(L"in.cfg", std::span<const unsigned char>(original));
        Config cfg;
        cfg.path = in.wstring();
        cfg.load();
        CHECK(!cfg.showGridLines && cfg.saveFilterIndex == 0 && cfg.excludeDuplicates && !cfg.beepOnNewPassword);
        CHECK(!cfg.addExportHeaderLine && cfg.addToWindowsFirewall && cfg.captureMethod == 1);
        CHECK(cfg.adapterName == L"{0BADF00D-0000-4000-8000-0000000000A1}");
        CHECK(cfg.pcapAdapterName.empty() && cfg.netMonAdapterName.empty() && cfg.netMon3AdapterName.empty());
        CHECK(cfg.havePlacement && cfg.placement.length == sizeof(WINDOWPLACEMENT));
        CHECK(cfg.cols.visible.size() == static_cast<size_t>(kColumnCount) && cfg.cols.widths.size() == cfg.cols.visible.size());
        CHECK(cfg.cols.widths.size() == 9 && cfg.cols.widths[0] == 60 && cfg.cols.widths[2] == 100 && cfg.cols.widths[8] == 130);
        CHECK(cfg.cols.sortColumn == 0 && cfg.cols.sortAscending);

        // Saved into a new file, the bytes are the original's.
        cfg.path = (dir.path() / L"out.cfg").wstring();
        cfg.save();
        CHECK(rews::test::ReadAll(cfg.path) == original);
    }

    void CaptureProbe()
    {
        CHECK(IsBackendAvailable(CAP_RAW));
        const std::wstring nm = NetMon3DefaultPath();
        CHECK(nm.size() > 30 && nm.find(L"\\Microsoft Network Monitor 3\\NmApi.dll") != std::wstring::npos);
        CHECK(std::wstring(CaptureMethodName(CAP_NETMON3)) == L"Network Monitor Driver 3.x");
    }

    // Child mode: is a NmApi.dll that only PATH can reach found by a bare-name load?
    int NmApiProbe(const wchar_t* folder, bool harden)
    {
        std::wstring path = folder;
        std::wstring old(32767, L'\0');
        const DWORD n = ::GetEnvironmentVariableW(L"PATH", old.data(), static_cast<DWORD>(old.size()));
        if (n > 0 && n < old.size())
        {
            old.resize(n);
            path += L";" + old;
        }
        ::SetEnvironmentVariableW(L"PATH", path.c_str());
        if (harden)
        {
            HardenDllSearch();
        }
        return ::LoadLibraryW(L"NmApi.dll") != nullptr ? 1 : 0;
    }

    // D-M12. A stand-in NmApi.dll (a copy of version.dll) in a folder on PATH: the
    // default search finds it, the hardened one does not, which is why the
    // recreation also tries the Network Monitor 3 install folder by full path.
    void NetMon3Search()
    {
        const rews::test::TempDir dir;
        CHECK(dir.ok());
        wchar_t sys[MAX_PATH] = {};
        CHECK(::GetSystemDirectoryW(sys, MAX_PATH) > 0);
        const std::filesystem::path stand = dir.path() / L"NmApi.dll";
        CHECK(::CopyFileW((std::wstring(sys) + L"\\version.dll").c_str(), stand.c_str(), TRUE) != FALSE);
        const std::wstring self = rews::test::QuoteArg(rews::test::SelfPath());
        const std::wstring folder = rews::test::QuoteArg(dir.path().wstring());
        CHECK(rews::test::RunChild(self + L" --nmapi-probe " + folder + L" 0", 30000) == 1);
        CHECK(rews::test::RunChild(self + L" --nmapi-probe " + folder + L" 1", 30000) == 0);
    }

    // Child mode, run from a copy of this exe beside planted DLLs: 0 when the WinPcap
    // probe resolved every entry point, 1 when it did not.
    int PlantProbe(bool harden)
    {
        if (harden)
        {
            HardenDllSearch();
        }
        return IsBackendAvailable(CAP_WINPCAP) ? 0 : 1;
    }

    // T-H3. No command-line path of the tool loads wpcap.dll (only Start Capture
    // probes it), so a planted-DLL run of the binary would pass without testing
    // anything. The probe itself runs here instead: wpcap.dll and Packet.dll, both
    // copies of version.dll without the pcap exports, sit beside a copy of this exe
    // and in its current folder. Unhardened, the bare-name load takes the plant and
    // the probe fails. Hardened, it takes System32's wpcap.dll (Npcap in WinPcap mode
    // here) and its Packet.dll, and resolves every entry point.
    void WinPcapPlant()
    {
#if defined(__SANITIZE_ADDRESS__)
        NOTE("WinPcap plant skipped under ASan, the copied exe cannot find the ASan runtime");
#else
        wchar_t sys[MAX_PATH] = {};
        CHECK(::GetSystemDirectoryW(sys, MAX_PATH) > 0);
        const std::wstring sysDir = sys;
        if (::GetFileAttributesW((sysDir + L"\\wpcap.dll").c_str()) == INVALID_FILE_ATTRIBUTES)
        {
            NOTE("no System32 wpcap.dll on this machine, the plant case needs one to compare against");
            return;
        }
        const rews::test::TempDir dir;
        CHECK(dir.ok());
        const std::filesystem::path exe = dir.path() / L"SniffPassProbe.exe";
        CHECK(::CopyFileW(rews::test::SelfPath().c_str(), exe.c_str(), TRUE) != FALSE);
        for (const wchar_t* name : {L"wpcap.dll", L"Packet.dll"})
        {
            CHECK(::CopyFileW((sysDir + L"\\version.dll").c_str(), (dir.path() / name).c_str(), TRUE) != FALSE);
        }
        const std::wstring cmd = rews::test::QuoteArg(exe.wstring()) + L" --plant-probe ";
        const std::wstring cwd = dir.path().wstring();
        CHECK(rews::test::RunChild(cmd + L"0", 30000, cwd.c_str()) == 1);
        CHECK(rews::test::RunChild(cmd + L"1", 30000, cwd.c_str()) == 0);
#endif
    }
}

int wmain(int argc, wchar_t** argv)
{
    if (argc == 4 && std::wstring(argv[1]) == L"--nmapi-probe")
    {
        return NmApiProbe(argv[2], argv[3][0] == L'1');
    }
    if (argc == 3 && std::wstring(argv[1]) == L"--plant-probe")
    {
        return PlantProbe(argv[2][0] == L'1');
    }
    Base64();
    ParserVectors();
    ParserHostile();
    Exports();
    ConfigRoundTrip();
    CaptureProbe();
    NetMon3Search();
    WinPcapPlant();
    return rews::test::Report("SniffPassTests");
}
