// LoadOrderTests -- the registry string read and the REG_MULTI_SZ split of
// src\LoadOrder against values without terminators (S-L20).
//
// LoadOrder is one file with its helpers in an anonymous namespace, so the file is
// compiled into this one with its wmain renamed. Values are written to a throwaway
// HKCU key, deleted at the end.
#define wmain LoadOrderWmain
#include "LoadOrder/LoadOrder.cpp"
#undef wmain

#include <string>
#include <vector>

#include "GuardedBuffer.h"
#include "check.h"

namespace
{
    void TestSplit()
    {
        // Two strings, then an empty one that ends the list.
        const unsigned char good[] = {'a', 'b', 0, 'c', 0, 0};
        const rews::test::GuardedBuffer g(good);
        const std::vector<std::string> items = SplitMultiSz(g.data(), static_cast<DWORD>(g.size()));
        CHECK(items.size() == 2 && items[0] == "ab" && items[1] == "c");

        // The last string runs into the guard page with no terminator.
        const unsigned char open[] = {'x', 0, 'y', 'z', 'z'};
        const rews::test::GuardedBuffer h(open);
        const std::vector<std::string> cut = SplitMultiSz(h.data(), static_cast<DWORD>(h.size()));
        CHECK(cut.size() == 2 && cut[0] == "x" && cut[1] == "yzz");

        const rews::test::GuardedBuffer empty(std::span<const unsigned char>{});
        CHECK(SplitMultiSz(empty.data(), 0).empty());
    }

    void TestStringValue()
    {
        const std::string path = "Software\\rews-LoadOrderTests-" + std::to_string(GetCurrentProcessId());
        HKEY key = nullptr;
        CHECK(RegCreateKeyExA(HKEY_CURRENT_USER, path.c_str(), 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &key, nullptr) ==
              ERROR_SUCCESS);
        if (key == nullptr)
        {
            return;
        }
        // Exactly 400 bytes and no terminator: the old read left the buffer unterminated.
        const std::string full(400, 'A');
        CHECK(RegSetValueExA(key, "Full", 0, REG_SZ, reinterpret_cast<const BYTE*>(full.data()), 400) == ERROR_SUCCESS);
        const std::string fits(398, 'B');
        CHECK(RegSetValueExA(key, "Fits", 0, REG_SZ, reinterpret_cast<const BYTE*>(fits.c_str()), 399) ==
              ERROR_SUCCESS);
        const char expand[] = "%SystemRoot%\\x.sys";
        CHECK(RegSetValueExA(key, "Expand", 0, REG_EXPAND_SZ, reinterpret_cast<const BYTE*>(expand), sizeof(expand)) ==
              ERROR_SUCCESS);
        const DWORD number = 7;
        CHECK(RegSetValueExA(key, "Number", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&number), sizeof(number)) ==
              ERROR_SUCCESS);

        std::string out = "untouched";
        CHECK(!ReadStringValue(key, "Full", out) && out == "untouched"); // too long once terminated
        CHECK(ReadStringValue(key, "Fits", out) && out == fits);
        CHECK(ReadStringValue(key, "Expand", out) && out == expand); // left unexpanded
        CHECK(!ReadStringValue(key, "Number", out));
        CHECK(!ReadStringValue(key, "Missing", out));
        CHECK(ReadDwordValue(key, "Number") == 7);
        CHECK(ReadDwordValue(key, "Missing") == kNoValue);

        RegCloseKey(key);
        CHECK(RegDeleteTreeA(HKEY_CURRENT_USER, path.c_str()) == ERROR_SUCCESS);
    }

    void TestTagColumn()
    {
        CHECK(TagColumn(kNoValue, false) == "n/a*");
        CHECK(TagColumn(5, false) == "5");
        CHECK(TagColumn(5, true) == "5*");
    }
}

int main()
{
    TestSplit();
    TestStringValue();
    TestTagColumn();
    const rews::eula::Descriptor d = EulaDescriptor();
    CHECK(std::wstring(d.appKey) == L"Software\\Sysinternals\\LoadOrder" && d.checks == rews::eula::Checks::AppOnly);
    return rews::test::Report("LoadOrderTests");
}
