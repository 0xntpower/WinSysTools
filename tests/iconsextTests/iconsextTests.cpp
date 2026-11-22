// iconsextTests -- the group-directory reader, the scanner and the icon writer of
// iconsext against hostile and known-answer input (S-M1, T-H1, S-L16, N-L7, Q-M13,
// T-M9).
//
// No resource file is checked in. Fixtures are made at run time with
// UpdateResourceW on a copy of this exe, which has no icons of its own: a
// group whose count runs past the resource, a count of 0, a 2-byte cursor
// member, a missing member, a string name holding "..\", and a group of 65,535
// entries. The save path runs in a child copy of this exe (--save), so a fault
// shows as an exit code instead of taking the test down. The ICO bytes a save
// writes are compared with a file built here from the ICO format itself.
//
// Other modes, used by integration.ps1 and the perf probe:
//   --save <file> <dir> [-icons] [-cursors] [-asico]   the /save path, exit
//                                       code saved + 1000 * failed
//   --scan <file>                       scan with both previews, exit code count
//   --gui-scan <exe> <path>             start the tool with -scanpath, press OK in
//                                       its Search dialog, wait for the scan,
//                                       print "items=N" from the status bar
//   --perf <count> [grow]               scan a generated file of count groups and
//                                       fill two image lists, print the metrics
#include <windows.h>
#include <commctrl.h>
#include <algorithm>
#include <chrono>
#include <cstring>
#include <cstdio>
#include <filesystem>
#include <random>
#include <string>
#include <vector>
#include "check.h"
#include "GuardedBuffer.h"
#include "TempDir.h"
#include "iconsext/GroupDir.h"
#include "iconsext/ResourceScan.h"
#include "iconsext/IconSave.h"
#include "iconsext/Config.h"

namespace
{
    using Bytes = std::vector<unsigned char>;
    namespace fs = std::filesystem;
    using rews::test::QuoteArg;
    using rews::test::RunChild;
    using rews::test::SelfPath;

    constexpr DWORD kChildTimeoutMs = 60000;
    constexpr int kIconSide = 16;
    constexpr WORD kMaxEntries = 0xFFFF;

    void Put16(Bytes& b, WORD v)
    {
        b.push_back(LOBYTE(v));
        b.push_back(HIBYTE(v));
    }

    void Put32(Bytes& b, DWORD v)
    {
        Put16(b, LOWORD(v));
        Put16(b, HIWORD(v));
    }

    // A 16 x 16, 32-bit icon image as the ICO format defines it: a
    // BITMAPINFOHEADER with doubled height, the XOR pixels, the AND mask.
    Bytes IconImage(BYTE shade)
    {
        Bytes b;
        Put32(b, sizeof(BITMAPINFOHEADER));
        Put32(b, kIconSide);
        Put32(b, kIconSide * 2);
        Put16(b, 1);
        Put16(b, 32);
        for (int i = 0; i < 6; ++i)
        {
            Put32(b, 0);
        }
        for (int i = 0; i < kIconSide * kIconSide; ++i)
        {
            b.push_back(shade);
            b.push_back(0x40);
            b.push_back(0x80);
            b.push_back(0xFF);
        }
        b.insert(b.end(), kIconSide * 4, 0);
        return b;
    }

    Bytes GroupHeader(WORD type, WORD count)
    {
        Bytes b;
        Put16(b, 0);
        Put16(b, type);
        Put16(b, count);
        return b;
    }

    void IconEntryBytes(Bytes& b, BYTE w, BYTE h, WORD bits, DWORD size, WORD id)
    {
        b.push_back(w);
        b.push_back(h);
        b.push_back(0);
        b.push_back(0);
        Put16(b, 1);
        Put16(b, bits);
        Put32(b, size);
        Put16(b, id);
    }

    void CursorEntryBytes(Bytes& b, WORD w, WORD h2, WORD bits, DWORD size, WORD id)
    {
        Put16(b, w);
        Put16(b, h2);
        Put16(b, 1);
        Put16(b, bits);
        Put32(b, size);
        Put16(b, id);
    }

    struct Res
    {
        const wchar_t* type;
        const wchar_t* name;
        Bytes data;
    };

    // A copy of this exe holding exactly the given resources.
    [[nodiscard]] bool MakeFixture(const fs::path& path, const std::vector<Res>& res)
    {
        if (!::CopyFileW(SelfPath().c_str(), path.c_str(), FALSE))
        {
            return false;
        }
        HANDLE u = ::BeginUpdateResourceW(path.c_str(), TRUE);
        if (u == nullptr)
        {
            return false;
        }
        bool ok = true;
        for (const Res& r : res)
        {
            ok = ok && ::UpdateResourceW(u, r.type, r.name, MAKELANGID(LANG_NEUTRAL, SUBLANG_NEUTRAL),
                                         const_cast<unsigned char*>(r.data.data()), static_cast<DWORD>(r.data.size()));
        }
        return ::EndUpdateResourceW(u, ok ? FALSE : TRUE) && ok;
    }

    // A resource-only x86 DLL built from the PE format: headers, one .rsrc
    // section, a three-level resource tree (type, name, language) with integer
    // types and names. UpdateResourceW gives up (error 13) past about a hundred
    // resources on a linked stub, so the perf fixture is written directly.
    struct IntRes
    {
        WORD type;
        WORD name;
        const Bytes* data;
    };

    [[nodiscard]] bool WriteResourceDll(const fs::path& path, std::vector<IntRes> res)
    {
        constexpr DWORD kFileAlign = 0x200;
        constexpr DWORD kSectionAlign = 0x1000;
        constexpr DWORD kRsrcRva = kSectionAlign;
        std::sort(res.begin(), res.end(), [](const IntRes& a, const IntRes& b) {
            return a.type != b.type ? a.type < b.type : a.name < b.name;
        });
        std::vector<WORD> types;
        for (const IntRes& r : res)
        {
            if (types.empty() || types.back() != r.type)
            {
                types.push_back(r.type);
            }
        }
        const size_t dirBytes = sizeof(IMAGE_RESOURCE_DIRECTORY);
        const size_t entryBytes = sizeof(IMAGE_RESOURCE_DIRECTORY_ENTRY);
        const size_t rootSize = dirBytes + entryBytes * types.size();
        const size_t typeDirs = dirBytes * types.size() + entryBytes * res.size();
        const size_t langDirs = (dirBytes + entryBytes) * res.size();
        const size_t dataEntries = sizeof(IMAGE_RESOURCE_DATA_ENTRY) * res.size();
        size_t dataStart = rootSize + typeDirs + langDirs + dataEntries;
        size_t total = dataStart;
        for (const IntRes& r : res)
        {
            total = (total + 3) & ~size_t{3};
            total += r.data->size();
        }
        Bytes rsrc(total, 0);
        auto put = [&rsrc](size_t off, const void* p, size_t n) { std::memcpy(rsrc.data() + off, p, n); };
        auto dirAt = [&put](size_t off, size_t ids) {
            IMAGE_RESOURCE_DIRECTORY d{};
            d.NumberOfIdEntries = static_cast<WORD>(ids);
            put(off, &d, sizeof(d));
        };
        auto entryAt = [&put](size_t off, DWORD name, DWORD target) {
            IMAGE_RESOURCE_DIRECTORY_ENTRY e{};
            e.Name = name;
            e.OffsetToData = target;
            put(off, &e, sizeof(e));
        };
        constexpr DWORD kSubdir = 0x80000000u;
        dirAt(0, types.size());
        size_t typeDir = rootSize;
        size_t langDir = rootSize + typeDirs;
        size_t dataEntry = langDir + langDirs;
        size_t data = dataStart;
        size_t i = 0;
        for (size_t t = 0; t < types.size(); ++t)
        {
            size_t n = 0;
            while (i + n < res.size() && res[i + n].type == types[t])
            {
                ++n;
            }
            entryAt(dirBytes + entryBytes * t, types[t], kSubdir | static_cast<DWORD>(typeDir));
            dirAt(typeDir, n);
            for (size_t k = 0; k < n; ++k, ++i)
            {
                entryAt(typeDir + dirBytes + entryBytes * k, res[i].name, kSubdir | static_cast<DWORD>(langDir));
                dirAt(langDir, 1);
                entryAt(langDir + dirBytes, 0, static_cast<DWORD>(dataEntry));
                data = (data + 3) & ~size_t{3};
                IMAGE_RESOURCE_DATA_ENTRY de{};
                de.OffsetToData = kRsrcRva + static_cast<DWORD>(data);
                de.Size = static_cast<DWORD>(res[i].data->size());
                put(dataEntry, &de, sizeof(de));
                put(data, res[i].data->data(), res[i].data->size());
                data += res[i].data->size();
                langDir += dirBytes + entryBytes;
                dataEntry += sizeof(IMAGE_RESOURCE_DATA_ENTRY);
            }
            typeDir += dirBytes + entryBytes * n;
        }

        const DWORD rawSize = (static_cast<DWORD>(rsrc.size()) + kFileAlign - 1) & ~(kFileAlign - 1);
        Bytes file(kFileAlign + rawSize, 0);
        IMAGE_DOS_HEADER dos{};
        dos.e_magic = IMAGE_DOS_SIGNATURE;
        dos.e_lfanew = sizeof(IMAGE_DOS_HEADER);
        std::memcpy(file.data(), &dos, sizeof(dos));
        IMAGE_NT_HEADERS32 nt{};
        nt.Signature = IMAGE_NT_SIGNATURE;
        nt.FileHeader.Machine = IMAGE_FILE_MACHINE_I386;
        nt.FileHeader.NumberOfSections = 1;
        nt.FileHeader.SizeOfOptionalHeader = sizeof(IMAGE_OPTIONAL_HEADER32);
        nt.FileHeader.Characteristics = IMAGE_FILE_EXECUTABLE_IMAGE | IMAGE_FILE_32BIT_MACHINE | IMAGE_FILE_DLL;
        IMAGE_OPTIONAL_HEADER32& o = nt.OptionalHeader;
        o.Magic = IMAGE_NT_OPTIONAL_HDR32_MAGIC;
        o.SizeOfInitializedData = rawSize;
        o.BaseOfCode = kRsrcRva;
        o.BaseOfData = kRsrcRva;
        o.ImageBase = 0x10000000;
        o.SectionAlignment = kSectionAlign;
        o.FileAlignment = kFileAlign;
        o.MajorOperatingSystemVersion = 6;
        o.MajorSubsystemVersion = 6;
        o.SizeOfImage = kRsrcRva + ((static_cast<DWORD>(rsrc.size()) + kSectionAlign - 1) & ~(kSectionAlign - 1));
        o.SizeOfHeaders = kFileAlign;
        o.Subsystem = IMAGE_SUBSYSTEM_WINDOWS_GUI;
        o.SizeOfStackReserve = 0x100000;
        o.SizeOfStackCommit = 0x1000;
        o.SizeOfHeapReserve = 0x100000;
        o.SizeOfHeapCommit = 0x1000;
        o.NumberOfRvaAndSizes = IMAGE_NUMBEROF_DIRECTORY_ENTRIES;
        o.DataDirectory[IMAGE_DIRECTORY_ENTRY_RESOURCE] = {kRsrcRva, static_cast<DWORD>(rsrc.size())};
        std::memcpy(file.data() + dos.e_lfanew, &nt, sizeof(nt));
        IMAGE_SECTION_HEADER sec{};
        std::memcpy(sec.Name, ".rsrc", 5);
        sec.Misc.VirtualSize = static_cast<DWORD>(rsrc.size());
        sec.VirtualAddress = kRsrcRva;
        sec.SizeOfRawData = rawSize;
        sec.PointerToRawData = kFileAlign;
        sec.Characteristics = IMAGE_SCN_CNT_INITIALIZED_DATA | IMAGE_SCN_MEM_READ;
        std::memcpy(file.data() + dos.e_lfanew + sizeof(nt), &sec, sizeof(sec));
        std::memcpy(file.data() + kFileAlign, rsrc.data(), rsrc.size());
        return rews::test::WriteAll(path, file);
    }

    bool Has(int argc, wchar_t** argv, const wchar_t* sw)
    {
        for (int i = 1; i < argc; ++i)
        {
            if (_wcsicmp(argv[i], sw) == 0)
            {
                return true;
            }
        }
        return false;
    }

    // --save: the /save path of iconsext.cpp (runSave), in a child.
    int ChildSave(int argc, wchar_t** argv)
    {
        IconScanner scanner;
        scanner.options.icons = Has(argc, argv, L"-icons");
        scanner.options.cursors = Has(argc, argv, L"-cursors");
        scanner.scanFile(argv[2]);
        const SaveStats st = SaveEntries(argv[3], scanner.results, Has(argc, argv, L"-asico"));
        return st.saved + 1000 * st.failed;
    }

    // --scan: the GUI scan with both previews per group.
    int ChildScan(const wchar_t* file)
    {
        IconScanner scanner;
        scanner.visit = [](HMODULE hModule, IconEntry& e) {
            for (int side : {32, 16})
            {
                if (HICON h = ExtractGroupIcon(hModule, e.resourceId(), e.isCursor, side, side))
                {
                    ::DestroyIcon(h);
                }
            }
            return true;
        };
        scanner.scanFile(file);
        return static_cast<int>(scanner.results.size());
    }

    DWORD RunSave(const fs::path& file, const fs::path& dir, const wchar_t* flags)
    {
        return RunChild(QuoteArg(SelfPath()) + L" --save " + QuoteArg(file.wstring()) + L" " + QuoteArg(dir.wstring()) +
                            L" " + flags,
                        kChildTimeoutMs);
    }

    size_t CountFiles(const fs::path& dir)
    {
        std::error_code ec;
        size_t n = 0;
        for (const auto& f : fs::directory_iterator(dir, ec))
        {
            n += f.is_regular_file() ? 1 : 0;
        }
        return n;
    }

    // ---- GroupDir on guarded memory -----------------------------------------------
    void TestGroupDir()
    {
        const Bytes img = IconImage(0x10);
        Bytes two = GroupHeader(1, 2);
        IconEntryBytes(two, 32, 32, 32, 0x1000, 7);
        IconEntryBytes(two, 16, 16, 8, 0x200, 8);
        {
            rews::test::GuardedBuffer g(two);
            const GroupDir d(rews::ByteReader(g.data(), two.size()));
            CHECK(d.valid());
            CHECK(d.count() == 2);
            CHECK(d.TotalSize() == 0x1200);
            CHECK(d.MemberId(1) == 8);
            CHECK(d.Matches(32, 32, 32));
            CHECK(d.Matches(16, 0, 0));
            CHECK(!d.Matches(48, 0, 0));
            CHECK(!d.Matches(0, 0, 4));
            CHECK(d.BoundedCopy() == std::vector<BYTE>(two.begin(), two.end()));
        }

        // Declared 0xFFFF, one entry present and 13 stray bytes after it.
        Bytes past = GroupHeader(1, kMaxEntries);
        IconEntryBytes(past, 16, 16, 32, static_cast<DWORD>(img.size()), 1);
        past.insert(past.end(), 13, 0xCC);
        {
            rews::test::GuardedBuffer g(past);
            const GroupDir d(rews::ByteReader(g.data(), past.size()));
            CHECK(d.valid());
            CHECK(d.count() == 1);
            CHECK(d.TotalSize() == img.size());
            CHECK(!d.Matches(32, 0, 0));
            const std::vector<BYTE> copy = d.BoundedCopy();
            CHECK(copy.size() == kGroupHeaderBytes + kGroupEntryBytes);
            CHECK(copy.size() >= 6 && copy[4] == 1 && copy[5] == 0);
        }

        // Shorter than the header, and empty.
        for (size_t len : {size_t{0}, size_t{1}, size_t{5}})
        {
            Bytes shortGroup(two.begin(), two.begin() + static_cast<std::ptrdiff_t>(len));
            rews::test::GuardedBuffer g(shortGroup);
            const GroupDir d(rews::ByteReader(g.data(), shortGroup.size()));
            CHECK(!d.valid());
            CHECK(d.count() == 0);
            CHECK(d.TotalSize() == 0);
            CHECK(d.BoundedCopy().empty());
        }
        CHECK(GroupDir(std::optional<rews::ByteReader>{}).count() == 0);

        // Random groups. Every read stays inside the buffer, or the guard page faults.
        std::mt19937 rng(20261122);
        for (int round = 0; round < 4000; ++round)
        {
            Bytes b(rng() % 160);
            for (auto& x : b)
            {
                x = static_cast<unsigned char>(rng());
            }
            rews::test::GuardedBuffer g(b);
            const GroupDir d(rews::ByteReader(g.data(), b.size()));
            CHECK(d.count() <= (b.size() < 6 ? 0 : (b.size() - 6) / 14));
            static_cast<void>(d.TotalSize());
            static_cast<void>(d.Matches(0, 0, 0));
            static_cast<void>(d.BoundedCopy());
        }
    }

    // ---- output names -----------------------------------------------------------
    void TestNames(const fs::path& dir)
    {
        IconEntry e;
        e.filename = L"C:\\x\\Lib.Two.dll";
        e.resName = L"..\\..\\EVIL:\"<>|?*/";
        const std::wstring p = BuildSavePath(dir.wstring(), e, false);
        CHECK(p == (dir / L"Lib_.._.._EVIL________.ico").wstring());

        IconEntry n;
        n.filename = L"C:\\x\\shell32.dll";
        n.resId = 5;
        CHECK(BuildSavePath(dir.wstring(), n, false) == (dir / L"shell32_5.ico").wstring());
        CHECK(BuildSavePath(dir.wstring(), n, true) == (dir / L"shell32_5.cur").wstring());

        // Collisions follow sub_405646: <base>_<n>_<id><ext>. The hinted form
        // returns the same names as probing from 0 each time.
        CHECK(rews::test::WriteAll(dir / L"shell32_5.ico", std::string_view("x")));
        CHECK(rews::test::WriteAll(dir / L"shell32_1_5.ico", std::string_view("x")));
        int next = 0;
        const std::wstring a = BuildSavePath(dir.wstring(), n, false, next);
        CHECK(a == (dir / L"shell32_2_5.ico").wstring());
        CHECK(a == BuildSavePath(dir.wstring(), n, false));
        CHECK(next == 3);
        CHECK(rews::test::WriteAll(fs::path(a), std::string_view("x")));
        const std::wstring b = BuildSavePath(dir.wstring(), n, false, next);
        CHECK(b == (dir / L"shell32_3_5.ico").wstring());
        CHECK(b == BuildSavePath(dir.wstring(), n, false));
        int full = 1000;
        CHECK(BuildSavePath(dir.wstring(), n, false, full).empty());
    }

    // ---- hostile fixtures through the real save path ---------------------------------
    void TestFixtures(const fs::path& root)
    {
        const Bytes img = IconImage(0x20);
        const DWORD imgSize = static_cast<DWORD>(img.size());

        // The ICO a one-image group must produce, built from the format, not the code.
        Bytes expected = GroupHeader(1, 1);
        IconEntryBytes(expected, kIconSide, kIconSide, 32, imgSize, 0);
        expected.resize(expected.size() - 2);
        Put32(expected, 6 + 16);
        expected.insert(expected.end(), img.begin(), img.end());

        // 1. Count past the resource: 0xFFFF declared, one entry present.
        {
            Bytes grp = GroupHeader(1, kMaxEntries);
            IconEntryBytes(grp, kIconSide, kIconSide, 32, imgSize, 1);
            const fs::path f = root / L"count.dll";
            CHECK(MakeFixture(f, {{RT_ICON, MAKEINTRESOURCEW(1), img}, {RT_GROUP_ICON, MAKEINTRESOURCEW(2), grp}}));
            IconScanner s;
            s.scanFile(f.wstring());
            CHECK(s.results.size() == 1);
            CHECK(!s.results.empty() && s.results[0].images == 1 && s.results[0].totalSize == imgSize);
            const fs::path out = root / L"out-count";
            fs::create_directories(out);
            CHECK(RunSave(f, out, L"-icons") == 1);
            CHECK(rews::test::ReadAll(out / L"count_2.ico") == expected);
            CHECK(RunChild(QuoteArg(SelfPath()) + L" --scan " + QuoteArg(f.wstring()), kChildTimeoutMs) == 1);
        }

        // 2. A group with no entries is listed but not saved, and leaves no file.
        {
            const fs::path f = root / L"zero.dll";
            CHECK(MakeFixture(f, {{RT_ICON, MAKEINTRESOURCEW(1), img}, {RT_GROUP_ICON, MAKEINTRESOURCEW(3), GroupHeader(1, 0)}}));
            const fs::path out = root / L"out-zero";
            fs::create_directories(out);
            CHECK(RunSave(f, out, L"-icons") == 1000);
            CHECK(CountFiles(out) == 0);
        }

        // 3. A cursor member of 2 bytes (the hotspot alone is 4): refused, as .cur and as .ico.
        {
            Bytes grp = GroupHeader(2, 1);
            CursorEntryBytes(grp, 32, 64, 1, 0x30, 3);
            const fs::path f = root / L"cur2.dll";
            CHECK(MakeFixture(f, {{RT_CURSOR, MAKEINTRESOURCEW(3), Bytes{0, 0}}, {RT_GROUP_CURSOR, MAKEINTRESOURCEW(4), grp}}));
            for (const wchar_t* flags : {L"-cursors", L"-cursors -asico"})
            {
                const fs::path out = root / (std::wstring(L"out-cur2") + (wcslen(flags) > 9 ? L"-ico" : L""));
                fs::create_directories(out);
                CHECK(RunSave(f, out, flags) == 1000);
                CHECK(CountFiles(out) == 0);
            }
            CHECK(RunChild(QuoteArg(SelfPath()) + L" --scan " + QuoteArg(f.wstring()), kChildTimeoutMs) == 1);
        }

        // 4. A member id that is not in the file: the original reported the cut icon as saved.
        {
            Bytes grp = GroupHeader(1, 2);
            IconEntryBytes(grp, kIconSide, kIconSide, 32, imgSize, 1);
            IconEntryBytes(grp, kIconSide, kIconSide, 32, imgSize, 99);
            const fs::path f = root / L"missing.dll";
            CHECK(MakeFixture(f, {{RT_ICON, MAKEINTRESOURCEW(1), img}, {RT_GROUP_ICON, MAKEINTRESOURCEW(5), grp}}));
            const fs::path out = root / L"out-missing";
            fs::create_directories(out);
            CHECK(RunSave(f, out, L"-icons") == 1000);
            CHECK(CountFiles(out) == 0);
        }

        // 5. A string name with path characters stays inside the chosen folder.
        {
            Bytes grp = GroupHeader(1, 1);
            IconEntryBytes(grp, kIconSide, kIconSide, 32, imgSize, 1);
            const fs::path f = root / L"name.dll";
            CHECK(MakeFixture(f, {{RT_ICON, MAKEINTRESOURCEW(1), img}, {RT_GROUP_ICON, L"..\\..\\EVIL", grp}}));
            const fs::path out = root / L"a" / L"b" / L"out-name";
            fs::create_directories(out);
            CHECK(RunSave(f, out, L"-icons") == 1);
            CHECK(CountFiles(out) == 1);
            CHECK(fs::exists(out / L"name_.._.._EVIL.ico"));
            CHECK(CountFiles(root / L"a") == 0);
            CHECK(rews::test::ReadAll(out / L"name_.._.._EVIL.ico") == expected);
        }

        // 6. 65,535 real entries, all naming one member: scanned and saved whole.
        {
            Bytes grp = GroupHeader(1, kMaxEntries);
            for (int i = 0; i < kMaxEntries; ++i)
            {
                IconEntryBytes(grp, kIconSide, kIconSide, 32, imgSize, 1);
            }
            const fs::path f = root / L"big.dll";
            CHECK(MakeFixture(f, {{RT_ICON, MAKEINTRESOURCEW(1), img}, {RT_GROUP_ICON, MAKEINTRESOURCEW(6), grp}}));
            IconScanner s;
            s.scanFile(f.wstring());
            CHECK(s.results.size() == 1);
            CHECK(!s.results.empty() && s.results[0].images == kMaxEntries &&
                  s.results[0].totalSize == static_cast<unsigned>(kMaxEntries) * imgSize);
            const fs::path out = root / L"out-big";
            fs::create_directories(out);
            CHECK(RunSave(f, out, L"-icons") == 1);
            std::error_code ec;
            const auto size = fs::file_size(out / L"big_6.ico", ec);
            CHECK(!ec && size == 6 + 16ull * kMaxEntries + 1ull * kMaxEntries * imgSize);
            fs::remove(out / L"big_6.ico", ec);
        }

        // 7. The generated resource DLL the perf probe uses: 300 groups, all listed
        //    with both previews, and one saved file per group.
        {
            Bytes grp = GroupHeader(1, 1);
            IconEntryBytes(grp, kIconSide, kIconSide, 32, imgSize, 1);
            std::vector<IntRes> res{{3, 1, &img}};
            for (WORD id = 2; id < 302; ++id)
            {
                res.push_back({14, id, &grp});
            }
            const fs::path f = root / L"gen.dll";
            CHECK(WriteResourceDll(f, res));
            CHECK(RunChild(QuoteArg(SelfPath()) + L" --scan " + QuoteArg(f.wstring()), kChildTimeoutMs) == 300);
            const fs::path out = root / L"out-gen";
            fs::create_directories(out);
            CHECK(RunSave(f, out, L"-icons") == 300);
            CHECK(rews::test::ReadAll(out / L"gen_301.ico") == expected);
        }
    }

    // ---- config round trip (T-M9) ---------------------------------------------------
    void TestConfig(const fs::path& dir)
    {
        const fs::path fixture = rews::test::FixturePath(L"cfg\\iconsext_original.cfg");
        const Bytes original = rews::test::ReadAll(fixture);
        CHECK(!original.empty());
        AppConfig c;
        c.Load(fixture.wstring());
        CHECK(c.saveFolder == L"C:\\rews-fixture\\icons");
        CHECK(c.wildcard == L"C:\\rews-fixture\\*.dll");
        CHECK(c.lvMode == 3);
        CHECK(c.saveCursorsAsIco);
        CHECK(c.columnWidths[0] == 160 && c.columnWidths[5] == 320);
        CHECK(c.search.filterColor && c.search.filterSize && !c.search.cursors && c.search.icons && c.search.subdirs);
        CHECK(c.search.colorBits == 32 && c.search.width == 48 && c.search.height == 48);
        CHECK(c.winPos.size() == sizeof(WINDOWPLACEMENT));
        const fs::path saved = dir / L"roundtrip.cfg";
        c.Save(saved.wstring());
        CHECK(rews::test::ReadAll(saved) == original);
    }

    // ---- GUI scan driver ------------------------------------------------------------
    struct FindWin
    {
        DWORD pid;
        HWND dialog;
        HWND frame;
    };

    BOOL CALLBACK FindTop(HWND h, LPARAM lp)
    {
        auto* f = reinterpret_cast<FindWin*>(lp);
        DWORD pid = 0;
        ::GetWindowThreadProcessId(h, &pid);
        if (pid != f->pid || !::IsWindowVisible(h))
        {
            return TRUE;
        }
        wchar_t cls[64] = {};
        ::GetClassNameW(h, cls, 64);
        if (wcscmp(cls, L"#32770") == 0)
        {
            f->dialog = h;
        }
        else if (wcscmp(cls, L"IconsExtract") == 0)
        {
            f->frame = h;
        }
        return TRUE;
    }

    int GuiScan(const std::wstring& exe, const std::wstring& path)
    {
        std::wstring cmd = QuoteArg(exe) + L" -scanpath " + QuoteArg(path);
        const std::wstring dir = fs::path(exe).parent_path().wstring();
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        if (!::CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, dir.c_str(), &si, &pi))
        {
            std::printf("start failed\n");
            return 2;
        }
        const rews::test::UniqueHandle process(pi.hProcess);
        const rews::test::UniqueHandle thread(pi.hThread);
        FindWin f{pi.dwProcessId, nullptr, nullptr};
        for (int t = 0; t < 300 && (!f.dialog || !f.frame); ++t)
        {
            ::Sleep(100);
            ::EnumWindows(FindTop, reinterpret_cast<LPARAM>(&f));
        }
        int items = -1;
        if (f.dialog && f.frame)
        {
            ::PostMessageW(f.dialog, WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED),
                           reinterpret_cast<LPARAM>(::GetDlgItem(f.dialog, IDOK)));
            const HWND status = ::FindWindowExW(f.frame, nullptr, STATUSCLASSNAMEW, nullptr);
            std::wstring last;
            int stable = 0;
            for (int t = 0; t < 1200 && stable < 15; ++t)
            {
                ::Sleep(100);
                wchar_t text[128] = {};
                ::SendMessageTimeoutW(status, WM_GETTEXT, 128, reinterpret_cast<LPARAM>(text), SMTO_ABORTIFHUNG, 2000, nullptr);
                const HMENU menu = ::GetMenu(f.frame);
                const bool idle = ::IsWindowEnabled(::FindWindowExW(f.frame, nullptr, WC_LISTVIEWW, nullptr)) &&
                                  menu != nullptr && ::GetMenuItemCount(menu) > 1;
                stable = (idle && last == text && text[0] != 0) ? stable + 1 : 0;
                last = text;
            }
            items = _wtoi(last.c_str());
        }
        if (f.frame)
        {
            ::PostMessageW(f.frame, WM_CLOSE, 0, 0);
        }
        if (::WaitForSingleObject(process.get(), 10000) != WAIT_OBJECT_0)
        {
            ::TerminateProcess(process.get(), 1);
        }
        std::printf("items=%d\n", items);
        return items >= 0 ? 0 : 1;
    }

    // ---- perf (T-H6) ------------------------------------------------------------------
    int Perf(int count, int grow)
    {
        rews::test::TempDir tmp;
        const Bytes img = IconImage(0x30);
        std::vector<IntRes> res;
        res.push_back({3, 1, &img});
        Bytes grp = GroupHeader(1, 1);
        IconEntryBytes(grp, kIconSide, kIconSide, 32, static_cast<DWORD>(img.size()), 1);
        for (int i = 0; i < count; ++i)
        {
            res.push_back({14, static_cast<WORD>(i + 2), &grp});
        }
        const fs::path f = tmp.path() / L"many.dll";
        if (!tmp.ok() || !WriteResourceDll(f, res))
        {
            std::printf("fixture failed\n");
            return 2;
        }
        HIMAGELIST large = ImageList_Create(32, 32, ILC_COLOR32 | ILC_MASK, 0, grow);
        HIMAGELIST small16 = ImageList_Create(16, 16, ILC_COLOR32 | ILC_MASK, 0, grow);
        const auto t0 = std::chrono::steady_clock::now();
        IconScanner s;
        int added = 0;
        s.visit = [&](HMODULE hModule, IconEntry& e) {
            HICON l = ExtractGroupIcon(hModule, e.resourceId(), e.isCursor, 32, 32);
            HICON m = ExtractGroupIcon(hModule, e.resourceId(), e.isCursor, 16, 16);
            if (l && m)
            {
                ImageList_ReplaceIcon(large, -1, l);
                ImageList_ReplaceIcon(small16, -1, m);
                ++added;
            }
            if (l)
            {
                ::DestroyIcon(l);
            }
            if (m)
            {
                ::DestroyIcon(m);
            }
            return false;
        };
        s.scanFile(f.wstring());
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        std::printf("icons=%d\nseconds=%.3f\ngrowsteps=%d\n", added, seconds, (added + grow - 1) / grow);
        ImageList_Destroy(large);
        ImageList_Destroy(small16);
        return added == count ? 0 : 1;
    }
}

int wmain(int argc, wchar_t** argv)
{
    if (argc >= 4 && wcscmp(argv[1], L"--save") == 0)
    {
        return ChildSave(argc, argv);
    }
    if (argc >= 3 && wcscmp(argv[1], L"--scan") == 0)
    {
        return ChildScan(argv[2]);
    }
    if (argc >= 4 && wcscmp(argv[1], L"--gui-scan") == 0)
    {
        return GuiScan(argv[2], argv[3]);
    }
    if (argc >= 3 && wcscmp(argv[1], L"--perf") == 0)
    {
        return Perf(_wtoi(argv[2]), argc >= 4 ? _wtoi(argv[3]) : kPreviewListGrow);
    }

    TestGroupDir();

    rews::test::TempDir tmp;
    CHECK(tmp.ok());
    if (tmp.ok())
    {
        fs::create_directories(tmp.path() / L"names");
        TestNames(tmp.path() / L"names");
        TestFixtures(tmp.path());
        TestConfig(tmp.path());
    }
    return rews::test::Report("iconsextTests");
}
