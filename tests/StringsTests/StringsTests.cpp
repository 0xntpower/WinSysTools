// StringsTests -- the Strings scanner against hand-made files (C-M3, C-L7, S-L31).
//
// The scanner prints to stdout, so each scan runs with stdout pointed at a temp
// file and the bytes are read back. Inputs are invented. The expected bytes of the
// scans are what the original strings64.exe printed for the same files on
// 2026-11-22, including its quirks (a run that starts a window prints with no line
// end, "ab\0W\0i\0d\0e\0" reads as the UTF-16 run "bWide"). The junction and 5 GiB
// sparse cases run against the real exe in integration.ps1.
#include <windows.h>

#include <fcntl.h>
#include <io.h>

#include <cstdio>
#include <string>
#include <vector>

#include "TempDir.h"
#include "check.h"

#include "Strings/Scan.h"

namespace
{
    using namespace strings;

    // Run fn with stdout sent to a file, and return what it wrote.
    template <class Fn>
    [[nodiscard]] std::string Capture(const rews::test::TempDir& dir, Fn fn)
    {
        const std::filesystem::path out = dir.path() / L"stdout.txt";
        std::fflush(stdout);
        const int saved = _dup(_fileno(stdout));
        FILE* f = nullptr;
        if (saved < 0 || _wfreopen_s(&f, out.c_str(), L"w", stdout) != 0)
        {
            return "<capture failed>";
        }
        fn();
        std::fflush(stdout);
        const bool restored = _dup2(saved, _fileno(stdout)) == 0;
        _close(saved);
        if (!restored)
        {
            return "<restore failed>";
        }
        const std::vector<unsigned char> bytes = rews::test::ReadAll(out);
        return std::string(bytes.begin(), bytes.end());
    }

    [[nodiscard]] std::string Scan(const rews::test::TempDir& dir, const std::filesystem::path& file, Config& cfg)
    {
        const std::string name = file.string();
        return Capture(dir, [&] { ScanFile(FILE_ATTRIBUTE_NORMAL, name.c_str(), cfg); });
    }

    void Put(std::string& s, const char* text)
    {
        s.append(text);
    }

    void PutWide(std::string& s, const char* text)
    {
        for (const char* p = text; *p != '\0'; ++p)
        {
            s.push_back(*p);
            s.push_back('\0');
        }
    }

    void TestTable()
    {
        // The table gives the CRT's answer for every value, plus '~'.
        int mismatches = 0;
        for (unsigned int c = 0; c < 0x10000; ++c)
        {
            const bool expected = _ismbcprint(c) != 0 || c == 0x7E;
            mismatches += IsPrintableWide(c) == expected ? 0 : 1;
        }
        CHECK(mismatches == 0);
        CHECK(IsPrintableWide(0x41));
        CHECK(IsPrintableWide(0x7E));
        CHECK(!IsPrintableWide(0x1F));
        CHECK(!IsPrintableWide(0x10000));
    }

    void TestKnownAnswer(const rews::test::TempDir& dir)
    {
        // ASCII "hello" at 2, "ab" (too short) at 9, UTF-16 "Wide" at 12, "tail" at the end.
        std::string body;
        body.append("\x01\x02", 2);
        Put(body, "hello");
        body.append("\x00\x00", 2);
        Put(body, "ab");
        body.push_back('\x00');
        PutWide(body, "Wide");
        body.append("\x00\x00\xff", 3);
        Put(body, "tail");
        const std::filesystem::path file = dir.path() / L"known.bin";
        CHECK(rews::test::WriteAll(file, body));

        Config cfg;
        cfg.asciiSearch = true;
        cfg.unicodeSearch = true;
        cfg.printOffset = true;
        CHECK(Scan(dir, file, cfg) == "0002:hello\r\n0010:bWide\r\n0023:tail\r\n");

        Config ascii;
        ascii.asciiSearch = true;
        CHECK(Scan(dir, file, ascii) == "hello\r\ntail\r\n");

        Config wide;
        wide.unicodeSearch = true;
        wide.minLength = 4;
        CHECK(Scan(dir, file, wide) == "bWide\r\n");

        // -b 7 stops inside the first run, -f 9 starts at "ab".
        Config limited;
        limited.asciiSearch = true;
        limited.maxBytes = 7;
        CHECK(Scan(dir, file, limited) == "hello\r\n");
        Config from;
        from.asciiSearch = true;
        from.printOffset = true;
        from.startOffset = 23;
        CHECK(Scan(dir, file, from) == "0000:tail");
    }

    // The read buffer is shared across files now. A short file must scan the same
    // after a long one as it does alone, so no byte of the earlier file leaks in.
    void TestSharedBuffer(const rews::test::TempDir& dir)
    {
        std::string longer(5000, 'Q');
        const std::filesystem::path big = dir.path() / L"big.bin";
        CHECK(rews::test::WriteAll(big, longer));
        // Ends on 'A', so a stale 'Q' after it would form the printable UTF-16 unit 0x5141.
        const std::filesystem::path small = dir.path() / L"small.bin";
        CHECK(rews::test::WriteAll(small, std::string("\x01\x02xyzA", 6)));

        Config alone;
        alone.asciiSearch = true;
        alone.unicodeSearch = true;
        const std::string expected = Scan(dir, small, alone);

        Config shared;
        shared.asciiSearch = true;
        shared.unicodeSearch = true;
        const std::string first = Scan(dir, big, shared);
        CHECK(first.size() == 5000);
        CHECK(Scan(dir, small, shared) == expected);
        CHECK(expected == "xyzA\r\n");
    }

    // Offsets are carried in 64 bits and printed as the original's 32-bit values.
    void TestOffsets(const rews::test::TempDir& dir)
    {
        Config cfg;
        cfg.printOffset = true;
        const std::string text = Capture(dir,
                                         [&]
                                         {
                                             PrintPrefix(cfg, "x", 5, false);
                                             PrintPrefix(cfg, "x", 2147483648LL, false);
                                             PrintPrefix(cfg, "x", 2147483648LL, true);
                                             PrintPrefix(cfg, "x", 4294967296LL + 5, false);
                                             PrintPrefix(cfg, "x", 4294967296LL + 5, true);
                                         });
        CHECK(text == "0005:2147483648:-2147483648:0005:0005:");

        cfg.showName = true;
        cfg.printOffset = false;
        CHECK(Capture(dir, [&] { PrintPrefix(cfg, "a\\b.txt", 99, false); }) == "a\\b.txt: ");
    }

    // A run across the 64 KiB window edge prints whole, with its starting offset.
    void TestWindowEdge(const rews::test::TempDir& dir)
    {
        std::string body(0xFFFF - 3, '\x01');
        Put(body, "straddling-run");
        body.append(100, '\x02');
        const std::filesystem::path file = dir.path() / L"edge.bin";
        CHECK(rews::test::WriteAll(file, body));
        Config cfg;
        cfg.asciiSearch = true;
        cfg.printOffset = true;
        CHECK(Scan(dir, file, cfg) == "65532:straddling-run\r\n");
    }

    void TestWalk(const rews::test::TempDir& dir)
    {
        const std::filesystem::path root = dir.path() / L"tree";
        std::filesystem::create_directories(root / L"sub" / L"deeper");
        CHECK(rews::test::WriteAll(root / L"one.txt", std::string("first-file\0", 11)));
        CHECK(rews::test::WriteAll(root / L"sub" / L"two.txt", std::string("second-file\0", 12)));
        CHECK(rews::test::WriteAll(root / L"sub" / L"deeper" / L"three.txt", std::string("third-file\0", 11)));

        Config cfg;
        cfg.asciiSearch = true;
        cfg.recurse = true;
        const std::string top = root.string();
        const std::string text = Capture(dir, [&] { Walk(top, cfg, true); });
        const std::string expected = top + "\\one.txt: first-file\r\n" + top + "\\sub\\two.txt: second-file\r\n" + top +
                                     "\\sub\\deeper\\three.txt: third-file\r\n";
        CHECK(text == expected);
        CHECK(cfg.filesScanned == 3);

        // A wildcard at the top still descends with the plain *.* pattern.
        Config wild;
        wild.asciiSearch = true;
        wild.recurse = true;
        const std::string pattern = top + "\\*.txt";
        CHECK(Capture(dir, [&] { Walk(pattern, wild, true); }) == expected);
    }
}

int main()
{
    rews::test::TempDir dir;
    CHECK(dir.ok());
    TestTable();
    TestKnownAnswer(dir);
    TestSharedBuffer(dir);
    TestOffsets(dir);
    TestWindowEdge(dir);
    TestWalk(dir);
    return rews::test::Report("StringsTests");
}
