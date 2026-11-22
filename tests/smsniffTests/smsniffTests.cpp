// smsniffTests -- the SmartSniff packet parser, the .ssp reader and writer, the lower
// pane and the exports.
//
// ParseIp runs on GuardedBuffer at every length of a valid packet, so any read past
// the end faults. LoadSspFile gets hostile files. The lower pane is checked against
// the line layout the previous implementation produced with swprintf and against the
// limits read from the original (sub_1400198C8, sub_1400173C8, defaults from
// sub_1400022E8). The exports get the shared hostile sentinels (T-H5). The config is
// a synthetic .cfg laid out in the original's key order, loaded and saved in place.
// Every packet and value is invented. No capture runs.
#include <windows.h>
#include <random>
#include <string>
#include <vector>
#include "check.h"
#include "ExportChecks.h"
#include "GuardedBuffer.h"
#include "TempDir.h"
#include "smsniff/Packet.h"
#include "smsniff/Export.h"
#include "smsniff/Config.h"
#include "smsniff/PcapLoader.h"
#include "common/DllSearch.h"

namespace
{
    uint32_t Ip(uint8_t a, uint8_t b, uint8_t c, uint8_t d)
    {
        const uint8_t q[4] = {a, b, c, d};
        uint32_t v = 0;
        memcpy(&v, q, sizeof(v));
        return v;
    }

    std::vector<uint8_t> MakeIp(uint8_t proto, uint32_t src, uint32_t dst, uint16_t sport, uint16_t dport,
                                const std::vector<uint8_t>& payload)
    {
        std::vector<uint8_t> ip(20, 0);
        ip[0] = 0x45;
        ip[9] = proto;
        memcpy(&ip[12], &src, 4);
        memcpy(&ip[16], &dst, 4);
        const size_t th = proto == PROTO_TCP ? 20 : 8;
        std::vector<uint8_t> t(th, 0);
        if (proto != PROTO_ICMP)
        {
            t[0] = static_cast<uint8_t>(sport >> 8);
            t[1] = static_cast<uint8_t>(sport);
            t[2] = static_cast<uint8_t>(dport >> 8);
            t[3] = static_cast<uint8_t>(dport);
        }
        if (proto == PROTO_TCP)
        {
            t[4] = 0x12;
            t[5] = 0x34;
            t[6] = 0x56;
            t[7] = 0x78;
            t[12] = 0x50;
        }
        ip.insert(ip.end(), t.begin(), t.end());
        ip.insert(ip.end(), payload.begin(), payload.end());
        const auto total = static_cast<uint16_t>(ip.size());
        ip[2] = static_cast<uint8_t>(total >> 8);
        ip[3] = static_cast<uint8_t>(total);
        return ip;
    }

    void Parser()
    {
        const uint32_t me = Ip(192, 168, 1, 10);
        const uint32_t web = Ip(93, 184, 216, 34);
        const auto tcp = MakeIp(PROTO_TCP, me, web, 49152, 80, std::vector<uint8_t>(10, 0x41));
        ParsedPacket p;
        CHECK(ParseIp(tcp.data(), tcp.size(), p));
        CHECK(p.protocol == PROTO_TCP && p.srcPort == 49152 && p.dstPort == 80 && p.seq == 0x12345678);
        CHECK(p.headerLen == 40 && p.ipTotalLen == 50 && p.srcIp == me && p.dstIp == web);
        const auto udp = MakeIp(PROTO_UDP, me, web, 51000, 53, std::vector<uint8_t>(3, 0));
        CHECK(ParseIp(udp.data(), udp.size(), p) && p.srcPort == 51000 && p.dstPort == 53 && p.headerLen == 28);
        CHECK(!ParseIp(nullptr, 40, p));

        // Every length of a TCP packet, flush against a no-access page.
        size_t accepted = 0;
        for (size_t n = 0; n <= tcp.size(); ++n)
        {
            const rews::test::GuardedBuffer g(std::span<const unsigned char>(tcp.data(), n));
            ParsedPacket q;
            accepted += ParseIp(g.data(), g.size(), q) ? 1 : 0;
        }
        CHECK(accepted == tcp.size() - 40 + 1); // from 40 bytes on, the whole TCP header is there

        // Hostile header fields: IHL 15 with too little data, IHL below 5, a data
        // offset past the end, total length below the headers, IPv6.
        auto h = tcp;
        h[0] = 0x4F;
        CHECK(!ParseIp(h.data(), 40, p));
        h[0] = 0x44;
        CHECK(!ParseIp(h.data(), h.size(), p));
        h = tcp;
        h[32] = 0xF0; // data offset 15 words
        CHECK(ParseIp(h.data(), h.size(), p) && p.headerLen == 80);
        h = tcp;
        h[2] = 0;
        h[3] = 4;
        CHECK(ParseIp(h.data(), h.size(), p) && p.ipTotalLen == p.headerLen);
        h[0] = 0x60;
        CHECK(!ParseIp(h.data(), h.size(), p));

        // Random mutations on guarded copies: nothing may read outside.
        std::mt19937 rng(5);
        for (int n = 0; n < 20000; ++n)
        {
            std::vector<uint8_t> m = tcp;
            m.resize(rng() % (tcp.size() + 1));
            for (int k = 0; k < 4 && !m.empty(); ++k)
            {
                m[rng() % m.size()] = static_cast<uint8_t>(rng());
            }
            const rews::test::GuardedBuffer g(std::span<const unsigned char>(m.data(), m.size()));
            ParsedPacket q;
            static_cast<void>(ParseIp(g.data(), g.size(), q));
        }
        CHECK(true);
    }

    std::vector<SsPacket> Sample()
    {
        const uint32_t me = Ip(192, 168, 1, 10);
        const uint32_t web = Ip(93, 184, 216, 34);
        std::vector<SsPacket> pkts;
        auto add = [&](std::vector<uint8_t> ip, unsigned long long t)
        {
            SsPacket sp;
            sp.ip = std::move(ip);
            sp.time.dwLowDateTime = static_cast<DWORD>(t);
            sp.time.dwHighDateTime = static_cast<DWORD>(t >> 32);
            sp.srcMac[0] = 0x02;
            sp.dstMac[0] = 0x02;
            sp.dstMac[5] = 0x02;
            pkts.push_back(std::move(sp));
        };
        add(MakeIp(PROTO_TCP, me, web, 49152, 80, {}), 130000000000000000ULL);
        add(MakeIp(PROTO_TCP, web, me, 80, 49152, std::vector<uint8_t>(100, 0x42)), 130000000050000000ULL);
        add(MakeIp(PROTO_UDP, me, Ip(8, 8, 8, 8), 51000, 53, std::vector<uint8_t>(30, 0)), 130000000060000000ULL);
        return pkts;
    }

    void SspFiles()
    {
        CHECK(RunSelfTest(std::wstring()) == 0);

        const rews::test::TempDir dir;
        CHECK(dir.ok());
        const auto pkts = Sample();
        const uint32_t me = Ip(192, 168, 1, 10);
        const std::vector<uint8_t> bytes = BuildSspBytes(pkts, me);

        // The streaming writer produces the same bytes, and a failed write is reported.
        const std::filesystem::path out = dir.path() / L"w.ssp";
        HANDLE h = ::CreateFileW(out.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        CHECK(h != INVALID_HANDLE_VALUE);
        if (h != INVALID_HANDLE_VALUE)
        {
            CHECK(WriteSspFile(h, pkts, me));
            ::CloseHandle(h);
        }
        CHECK(rews::test::ReadAll(out) == bytes);
        h = ::CreateFileW(out.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h != INVALID_HANDLE_VALUE)
        {
            CHECK(!WriteSspFile(h, pkts, me));
            ::CloseHandle(h);
        }
        // A capture above the 64 KiB buffer streams in several writes.
        std::vector<SsPacket> many;
        for (int i = 0; i < 100; ++i)
        {
            many.push_back(pkts[1]);
        }
        h = ::CreateFileW(out.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h != INVALID_HANDLE_VALUE)
        {
            CHECK(WriteSspFile(h, many, me));
            ::CloseHandle(h);
        }
        CHECK(rews::test::ReadAll(out) == BuildSspBytes(many, me));

        std::vector<SsPacket> back;
        uint32_t ip = 0;
        CHECK(LoadSspFile((dir.path() / L"w.ssp").wstring(), back, ip) && back.size() == 100 && ip == me);

        auto load = [&](const std::vector<uint8_t>& b, std::vector<SsPacket>& got, uint32_t& cap) {
            const std::filesystem::path p = dir.Write(L"h.ssp", std::span<const unsigned char>(b));
            return LoadSspFile(p.wstring(), got, cap);
        };
        std::vector<SsPacket> got;
        uint32_t cap = 0;
        CHECK(load(bytes, got, cap) && got.size() == 3 && cap == me);
        CHECK(got.size() == 3 && memcmp(got[1].dstMac, pkts[1].dstMac, 6) == 0 && got[1].ip == pkts[1].ip);

        // Hostile files.
        std::vector<uint8_t> v1 = bytes;
        memcpy(v1.data(), "SMSNF100", 8);
        CHECK(load(v1, got, cap) && got.size() == 3);
        CHECK(!load(std::vector<uint8_t>(bytes.begin(), bytes.begin() + 7), got, cap));
        std::vector<uint8_t> bad = bytes;
        memcpy(bad.data(), "SMSNF300", 8);
        CHECK(!load(bad, got, cap));
        bad = bytes;
        bad[8] = 0;
        bad[9] = 0; // main header size 0
        CHECK(!load(bad, got, cap));
        bad = bytes;
        bad[8] = 0x00;
        bad[9] = 0x01; // 256
        CHECK(!load(bad, got, cap));
        // Main header of 2 bytes: no capture IP, records still read from the right place.
        std::vector<uint8_t> shortHdr(bytes.begin(), bytes.begin() + 8);
        shortHdr.push_back(2);
        shortHdr.push_back(0);
        shortHdr.push_back(0xAA);
        shortHdr.push_back(0xBB);
        shortHdr.insert(shortHdr.end(), bytes.begin() + 14, bytes.end());
        CHECK(load(shortHdr, got, cap) && cap == 0 && got.size() == 3);
        // Every truncation ends cleanly with the records read before it.
        size_t maxRecords = 0;
        for (size_t n = 14; n <= bytes.size(); ++n)
        {
            CHECK(load(std::vector<uint8_t>(bytes.begin(), bytes.begin() + static_cast<long long>(n)), got, cap));
            maxRecords = std::max(maxRecords, got.size());
        }
        CHECK(maxRecords == 3);
        // A record header below 24 bytes, a data length above 0xFFE, a zero size.
        const size_t rec1 = 14;
        bad = bytes;
        bad[rec1] = 10;
        CHECK(load(bad, got, cap) && got.empty());
        bad = bytes;
        bad[rec1 + 2] = 0xFF;
        bad[rec1 + 3] = 0x0F;
        CHECK(load(bad, got, cap) && got.empty());
        bad = bytes;
        bad[rec1] = 0;
        CHECK(load(bad, got, cap) && got.empty());
        // Random mutations of the whole file.
        std::mt19937 rng(9);
        for (int n = 0; n < 2000; ++n)
        {
            std::vector<uint8_t> m = bytes;
            for (int k = 0; k < 6; ++k)
            {
                m[8 + rng() % (m.size() - 8)] = static_cast<uint8_t>(rng());
            }
            if (load(m, got, cap))
            {
                static_cast<void>(BuildConnections(got, cap));
            }
        }
        CHECK(true);
    }

    // The hex line the previous implementation built with swprintf, the reference here.
    std::wstring OldHex(const std::vector<uint8_t>& data)
    {
        std::wstring text;
        wchar_t line[128];
        for (size_t off = 0; off < data.size(); off += 16)
        {
            std::wstring hex, asc;
            for (size_t i = 0; i < 16; ++i)
            {
                if (off + i < data.size())
                {
                    const uint8_t b = data[off + i];
                    swprintf_s(line, L"%02X ", b);
                    hex += line;
                    asc += (b >= 0x20 && b < 0x7F) ? static_cast<wchar_t>(b) : L'.';
                }
                else
                {
                    hex += L"   ";
                }
            }
            swprintf_s(line, L"%08X  ", static_cast<unsigned>(off));
            text += line + hex + L" " + asc + L"\r\n";
        }
        return text;
    }

    void LowerPane()
    {
        Connection c;
        std::mt19937 rng(3);
        for (int len : {1, 15, 16, 17, 255, 4096})
        {
            c.payload.resize(static_cast<size_t>(len));
            for (auto& b : c.payload)
            {
                b = static_cast<uint8_t>(rng());
            }
            c.dataSize = len;
            CHECK(LowerPaneText(c, LowerPaneOptions{3, 100, 1000, 64}) == OldHex(c.payload));
        }

        // Automatic mode: hex when a control byte is in the first 64, ascii otherwise.
        c.payload.assign(200, 'a');
        c.payload[63] = 0x01;
        c.dataSize = 200;
        CHECK(LowerPaneText(c, LowerPaneOptions{1, 100, 1000, 64}) == OldHex(c.payload));
        c.payload[63] = 'a';
        c.payload[64] = 0x01; // outside the bytes the original checks
        const std::wstring ascii = LowerPaneText(c, LowerPaneOptions{1, 100, 1000, 64});
        CHECK(ascii.size() == 200 && ascii[64] == L'.');
        // Above HexDumpMaxSize KB automatic mode never shows hex.
        c.payload.assign(101 * 1024, 0x01);
        c.dataSize = static_cast<long long>(c.payload.size());
        CHECK(LowerPaneText(c, LowerPaneOptions{1, 100, 1000, 64}) == std::wstring(c.payload.size(), L'.'));
        // Above MaxDataSizeDisplay KB the item is not shown at all, except in URL mode.
        c.dataSize = 1000 * 1024 + 1;
        CHECK(LowerPaneText(c, LowerPaneOptions{3, 100, 1000, 64}) ==
              L"The data size of this item is larger than 1000 KB.\r\nYou can use the Export option to save this item to file.");
        c.payload.assign({'G', 'E', 'T', ' ', 'h', 't', 't', 'p', ':', '/', '/', 'x', '.', 't', 'e', 's', 't', '/', ' '});
        CHECK(LowerPaneText(c, LowerPaneOptions{4, 100, 1000, 64}) == L"http://x.test/\r\n");
        c.dataSize = 1000 * 1024;
        c.payload.clear();
        CHECK(LowerPaneText(c, LowerPaneOptions{3, 100, 1000, 64}) == L"(no data in this conversation)");
    }

    void Exports()
    {
        std::vector<std::wstring> cells(static_cast<size_t>(kColumnCount));
        ExportRequest req;
        req.colDefs = kColumns;
        for (int i = 0; i < kColumnCount; ++i)
        {
            req.columns.push_back(i);
        }
        req.addHeaderLine = true;
        req.rowCount = static_cast<int>(std::size(rews::exports::kHostile));
        req.cell = [](int row, int) { return rews::exports::kHostile[static_cast<size_t>(row)]; };
        for (const ExportFormat f : {ExportFormat::HtmlHorizontal, ExportFormat::HtmlVertical, ExportFormat::Xml})
        {
            const std::string out = BuildReportA(req, f);
            CHECK(!out.empty());
            CHECK(!rews::exports::HasRawMarkup(out));
        }
        std::wstring why;
        const std::string xml = BuildReportA(req, ExportFormat::Xml);
        CHECK(rews::exports::XmlParsesStrictly(xml, &why));
        CHECK(xml.find('\x01') == std::string::npos);
        CHECK(BuildReportA(req, ExportFormat::HtmlHorizontal).find('\x01') != std::string::npos);
        const std::string csv = BuildReportA(req, ExportFormat::Comma);
        CHECK(csv.find("\"\"\"quoted\"\"\"") != std::string::npos);
        CHECK(!rews::exports::CsvFormulaCells(csv).empty()); // S-L9: no prefix, by design

        // Rows from real connections, every format written byte for byte.
        const auto conns = BuildConnections(Sample(), Ip(192, 168, 1, 10));
        req.rowCount = static_cast<int>(conns.size());
        req.cell = [&conns](int row, int col) { return conns[static_cast<size_t>(row)].column(col, DisplayOptions{}); };
        const rews::test::TempDir dir;
        for (const ExportFormat f : {ExportFormat::Text, ExportFormat::Tab, ExportFormat::Tabular, ExportFormat::HtmlHorizontal,
                                     ExportFormat::HtmlVertical, ExportFormat::Xml, ExportFormat::Comma})
        {
            const std::filesystem::path p = dir.path() / L"r.txt";
            CHECK(WriteReport(p.wstring(), req, f));
            const std::vector<unsigned char> got = rews::test::ReadAll(p);
            CHECK(std::string(got.begin(), got.end()) == BuildReportA(req, f));
        }
        CHECK(BuildReportA(req, ExportFormat::Tab).find("TCP\t192.168.1.10\t93.184.216.34\t49,152\t80\t") != std::string::npos);
        CHECK(!WriteReport((dir.path() / L"missing" / L"r.txt").wstring(), req, ExportFormat::Tab));
    }

    void ConfigInPlace()
    {
        // The original's [General] keys in the order sub_1400022E8 writes them, values
        // as it writes them, then Sort, Columns and WinPos. Invented values only.
        std::string cfg = "[General]\r\nShowGridLines=1\r\nShowInfoTip=1\r\nSaveFilterIndex=0\r\nSaveSteamsFilterIndex=0\r\n"
                          "ResolveIPAddr=1\r\nAddExportHeaderLine=0\r\nDecompressHTTP=0\r\nUseDnsQueriesForHostNames=1\r\n"
                          "MarkOddEvenRows=0\r\nTrayIcon=0\r\nCaptureOnProgramStart=0\r\nLoadPacketsFilterIndex=1\r\n"
                          "GetProcessInfo=0\r\nStatOnly=0\r\nSummaryMode=0\r\nLiveMode=1\r\nLiveModeDisplayContent=1\r\n"
                          "SplitLoc=16383\r\nPromiscuousMode=0\r\nAddToWindowsFirewall=1\r\nCaptureMethod=1\r\n"
                          "PCapAdapterName=\r\nNetMonAdapterName=\r\nNetMon3AdapterName=\r\n"
                          "AdapterName={0BADF00D-0000-4000-8000-0000000000B2}\r\nDisplayHighChars=0\r\nDisplayMode=1\r\n"
                          "HexDumpCharsPerLine=16\r\nHexDumpCharsSpc=8\r\nHexDumpDisplayChars=1\r\nHexDumpDisplayCounter=1\r\n"
                          "HexDumpMaxSize=100\r\nMaxDataSizeDisplay=1000\r\nDisplayTCP=1\r\nDisplayUDP=0\r\nDisplayICMP=1\r\n"
                          "DisplayCaptureTime=0\r\nShowOutgoingIncoming=0\r\nForeColorLocal=16711680\r\nForeColorRemote=16711872\r\n"
                          "ForeColorTime=16760832\r\nAutoModeCharsToCheck=64\r\nNonDisplayChar=.\r\nAutoLiveModeScroll=0\r\n"
                          "ShowOnlyActiveConnections=0\r\nHideLowerPane=0\r\nHttpExtractOptions.Folder=\r\nAlwaysOnTop=0\r\n"
                          "CaptureFilter=\r\nDisplayFilter=\r\nSort=-2\r\nColumns=";
        for (int i = 0; i < kColumnCount; ++i)
        {
            char b[16] = {};
            sprintf_s(b, "%s%02X 00 %02X 00", i ? " " : "", 80 + i, i);
            cfg += b;
        }
        cfg += "\r\n";
        const rews::test::TempDir dir;
        const std::filesystem::path p = dir.Write(L"smsniff.cfg", cfg);
        Config c;
        c.path = p.wstring();
        c.load();
        CHECK(c.showGridLines && !c.displayUdp && c.displayTcp && c.saveFilterIndex == 0 && c.captureMethod == 1);
        CHECK(c.hexDumpMaxSize == 100 && c.maxDataSizeDisplay == 1000 && c.autoModeCharsToCheck == 64);
        CHECK(c.adapterName == L"{0BADF00D-0000-4000-8000-0000000000B2}" && c.splitLoc == 16383);
        CHECK(c.cols.sortColumn == 2 && !c.cols.sortAscending);
        CHECK(c.cols.visible.size() == static_cast<size_t>(kColumnCount) && c.cols.widths[3] == 83);
        CHECK(!c.havePlacement);
        c.save();
        const std::vector<unsigned char> after = rews::test::ReadAll(p);
        CHECK(std::string(after.begin(), after.end()) == cfg);
    }

    // Child mode for I-9: with the hardened search and System32\Npcap added, as wWinMain
    // sets them up, the loader finds Npcap's wpcap.dll and its Packet.dll without
    // changing the current folder. harden false skips both, for the plant case.
    int NpcapProbe(bool harden)
    {
        if (harden)
        {
            HardenDllSearch();
            AddSystemDllDirectory(L"Npcap");
        }
        wchar_t before[MAX_PATH] = {};
        ::GetCurrentDirectoryW(MAX_PATH, before);
        PcapApi api;
        const bool ok = api.Load();
        wchar_t after[MAX_PATH] = {};
        ::GetCurrentDirectoryW(MAX_PATH, after);
        return ok && wcscmp(before, after) == 0 ? 0 : 1;
    }

    void Npcap()
    {
        wchar_t sys[MAX_PATH] = {};
        CHECK(::GetSystemDirectoryW(sys, MAX_PATH) > 0);
        if (::GetFileAttributesW((std::wstring(sys) + L"\\Npcap\\wpcap.dll").c_str()) == INVALID_FILE_ATTRIBUTES)
        {
            NOTE("Npcap is not installed, the I-9 load case needs it");
            return;
        }
        CHECK(rews::test::RunChild(rews::test::QuoteArg(rews::test::SelfPath()) + L" --npcap-probe 1", 30000) == 0);

        // T-H3. The loader runs only when the GUI starts, so a planted-DLL run of the
        // binary would need an elevated window. The loader itself runs here instead,
        // from a copy of this exe with wpcap.dll and Packet.dll planted beside it and in
        // its current folder (copies of version.dll without the pcap exports).
        // Unhardened, Npcap's wpcap.dll binds the planted Packet.dll and the load fails.
        // Hardened, both come from the admin-owned folders and the load succeeds.
#if defined(__SANITIZE_ADDRESS__)
        NOTE("Npcap plant skipped under ASan, the copied exe cannot find the ASan runtime");
#else
        const rews::test::TempDir dir;
        CHECK(dir.ok());
        const std::filesystem::path exe = dir.path() / L"smsniffProbe.exe";
        CHECK(::CopyFileW(rews::test::SelfPath().c_str(), exe.c_str(), TRUE) != FALSE);
        for (const wchar_t* name : {L"wpcap.dll", L"Packet.dll"})
        {
            CHECK(::CopyFileW((std::wstring(sys) + L"\\version.dll").c_str(), (dir.path() / name).c_str(), TRUE) != FALSE);
        }
        const std::wstring cmd = rews::test::QuoteArg(exe.wstring()) + L" --npcap-probe ";
        const std::wstring cwd = dir.path().wstring();
        CHECK(rews::test::RunChild(cmd + L"0", 30000, cwd.c_str()) == 1);
        CHECK(rews::test::RunChild(cmd + L"1", 30000, cwd.c_str()) == 0);
#endif
    }
}

int wmain(int argc, wchar_t** argv)
{
    if (argc == 3 && std::wstring(argv[1]) == L"--npcap-probe")
    {
        return NpcapProbe(argv[2][0] == L'1');
    }
    // Writes the synthetic sample capture, for before-and-after runs of the shipped exe.
    if (argc == 3 && std::wstring(argv[1]) == L"--write-ssp")
    {
        const std::vector<uint8_t> b = BuildSspBytes(Sample(), Ip(192, 168, 1, 10));
        return rews::test::WriteAll(argv[2], std::span<const unsigned char>(b.data(), b.size())) ? 0 : 1;
    }
    Parser();
    SspFiles();
    LowerPane();
    Exports();
    ConfigInPlace();
    Npcap();
    return rews::test::Report("smsniffTests");
}
