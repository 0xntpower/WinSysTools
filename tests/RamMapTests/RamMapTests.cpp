// RamMapTests.cpp -- tests for the RamMap recreation (G1).
//
// RamMap itself needs administrative rights. These checks run without them:
// the physical-range parser on synthetic resource lists and hostile ones, the
// non-elevated snapshot, the tables, and the settings with HKCU redirected to a
// throwaway key.
#include "RamMap/MemInfo.h"
#include "RamMap/Settings.h"
#include "check.h"
#include "GuardedBuffer.h"

#include <cstring>
#include <string>
#include <vector>

namespace
{
    // A CM_RESOURCE_LIST as the registry stores it under .Translated: one full
    // descriptor holding the given partial descriptors.
    std::vector<unsigned char> ResourceList(const std::vector<ram::detail::CM_PARTIAL_RESOURCE_DESCRIPTOR>& parts,
                                            DWORD fullCount = 1)
    {
        std::vector<unsigned char> out(4 + 8 + 8 + parts.size() * sizeof(ram::detail::CM_PARTIAL_RESOURCE_DESCRIPTOR));
        std::memcpy(out.data(), &fullCount, 4);
        const DWORD count = static_cast<DWORD>(parts.size());
        const WORD version = 1;
        std::memcpy(out.data() + 12, &version, 2);
        std::memcpy(out.data() + 16, &count, 4);
        if (!parts.empty())
        {
            std::memcpy(out.data() + 20, parts.data(), parts.size() * sizeof(parts[0]));
        }
        return out;
    }

    ram::detail::CM_PARTIAL_RESOURCE_DESCRIPTOR Memory(BYTE type, WORD flags, uint64_t start, DWORD length)
    {
        ram::detail::CM_PARTIAL_RESOURCE_DESCRIPTOR d{};
        d.Type = type;
        d.Flags = flags;
        d.u.Memory.Start.QuadPart = static_cast<LONGLONG>(start);
        d.u.Memory.Length = length;
        return d;
    }

    ram::Snapshot Parse(const std::vector<unsigned char>& bytes)
    {
        ram::Snapshot s;
        rews::test::GuardedBuffer g(bytes);
        CHECK(g.ok());
        ram::detail::ParseRanges(g.data(), g.size(), s);
        return s;
    }

    void TestRanges()
    {
        CHECK(sizeof(ram::detail::CM_PARTIAL_RESOURCE_DESCRIPTOR) == 20);
        // Known answer: a plain range, a large range in 256-byte units, and a
        // non-memory descriptor that is skipped.
        const std::vector<unsigned char> list =
            ResourceList({Memory(ram::detail::kCmResourceTypeMemory, 0, 0x1000, 0x9F000),
                          Memory(ram::detail::kCmResourceTypeMemoryLarge, ram::detail::kMemoryLarge40, 0x100000000ULL,
                                 0x100000),
                          Memory(2 /* interrupt */, 0, 0x55, 0x66)});
        const ram::Snapshot s = Parse(list);
        CHECK(s.ranges.size() == 2);
        if (s.ranges.size() == 2)
        {
            CHECK(s.ranges[0].start == 0x1000 && s.ranges[0].size == 0x9F000);
            CHECK(s.ranges[1].start == 0x100000000ULL && s.ranges[1].size == 0x10000000ULL);
        }
        CHECK(s.rangesTotal == 0x9F000 + 0x10000000ULL);
        CHECK(Parse(ResourceList({Memory(7, ram::detail::kMemoryLarge48, 0, 1)})).rangesTotal == 0x10000);
        CHECK(Parse(ResourceList({Memory(7, ram::detail::kMemoryLarge64, 0, 1)})).rangesTotal == 0x100000000ULL);

        // Hostile: every truncation of the list, and counts far beyond the data.
        for (size_t n = 0; n < list.size(); ++n)
        {
            const ram::Snapshot t = Parse(std::vector<unsigned char>(list.begin(), list.begin() + static_cast<long>(n)));
            CHECK(t.ranges.size() <= 2);
        }
        std::vector<unsigned char> big = list;
        const DWORD huge = 0xFFFFFFFF;
        std::memcpy(big.data(), &huge, 4);       // full descriptor count
        std::memcpy(big.data() + 16, &huge, 4);  // partial descriptor count
        CHECK(Parse(big).ranges.size() == 2);
        CHECK(Parse(ResourceList({}, 5)).ranges.empty());
        CHECK(Parse({}).ranges.empty());
    }

    void TestSnapshot()
    {
        const ram::Snapshot s = ram::Collect();
        MEMORYSTATUSEX ms{};
        ms.dwLength = sizeof(ms);
        CHECK(::GlobalMemoryStatusEx(&ms) != FALSE);
        CHECK(s.ok && s.totalPhysBytes == ms.ullTotalPhys);
        CHECK(s.total.v[ram::kTotal] == (ms.ullTotalPhys / s.pageSize) * s.pageSize);
        uint64_t parts = 0;
        for (int c = ram::kActive; c < ram::kStateCount; ++c)
        {
            parts += s.total.v[c];
        }
        CHECK(parts == s.total.v[ram::kTotal]);
        CHECK(!s.ranges.empty() && s.rangesTotal > 0 && s.rangesTotal <= ms.ullTotalPhys * 2);
    }

    void TestTables()
    {
        CHECK(std::wstring(ram::TypeName(0)) == L"Process Private");
        CHECK(std::wstring(ram::TypeName(15)) == L"Reserved2");
        CHECK(std::wstring(ram::TypeName(16)).empty() && std::wstring(ram::TypeName(-1)).empty());
        CHECK(std::wstring(ram::StateName(ram::kModifiedNoWrite)) == L"Modified no write");
        CHECK(std::wstring(ram::StateName(ram::kStateCount)).empty());
    }

    void TestSettings()
    {
        const std::wstring path = L"Software\\rews-RamMapTests-" + std::to_wstring(::GetCurrentProcessId());
        HKEY key = nullptr;
        CHECK(::RegCreateKeyExW(HKEY_CURRENT_USER, path.c_str(), 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &key,
                                nullptr) == ERROR_SUCCESS);
        CHECK(::RegOverridePredefKey(HKEY_CURRENT_USER, key) == ERROR_SUCCESS);
        CHECK(!ram::LoadPlacement());
        WINDOWPLACEMENT wp{};
        wp.length = sizeof(wp);
        wp.showCmd = SW_SHOWNORMAL;
        wp.rcNormalPosition = {5, 6, 605, 556};
        CHECK(ram::SavePlacement(wp));
        const auto back = ram::LoadPlacement();
        CHECK(back && back->rcNormalPosition.right == 605 && back->showCmd == SW_SHOWNORMAL);
        rews::RegKey k;
        CHECK(k.open(HKEY_CURRENT_USER, ram::kSettingsKey, KEY_SET_VALUE));
        CHECK(k.setBinary(L"WindowPlacement", &wp, 12)); // wrong size, ignored
        k.reset();
        CHECK(!ram::LoadPlacement());
        ::RegOverridePredefKey(HKEY_CURRENT_USER, nullptr);
        ::RegCloseKey(key);
        ::RegDeleteTreeW(HKEY_CURRENT_USER, path.c_str());
        ::RegDeleteKeyW(HKEY_CURRENT_USER, path.c_str());
    }
}

int wmain()
{
    TestRanges();
    TestSnapshot();
    TestTables();
    TestSettings();
    return rews::test::Report("RamMapTests");
}
