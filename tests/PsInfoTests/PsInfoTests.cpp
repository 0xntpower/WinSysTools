// PsInfoTests -- the PsInfo registry readers, the subkey walk, the tool-flag
// strip and the formatting helpers, compiled from the shipped headers.
//
// The registry cases run in a throwaway HKCU\Software\rews-PsInfoTests-<pid>
// key with invented values, deleted before the test returns.
#include "PsInfo/CommandLine.h"
#include "PsInfo/SystemInfo.h"

#include <string>
#include <vector>

#include "check.h"

namespace
{
    struct TestKey
    {
        std::wstring path = L"Software\\rews-PsInfoTests-" + std::to_wstring(::GetCurrentProcessId());
        HKEY key = nullptr;

        TestKey()
        {
            static_cast<void>(::RegCreateKeyExW(HKEY_CURRENT_USER, path.c_str(), 0, nullptr, 0, KEY_ALL_ACCESS, nullptr,
                                                &key, nullptr));
        }

        ~TestKey()
        {
            if (key != nullptr)
            {
                ::RegCloseKey(key);
            }
            static_cast<void>(::RegDeleteTreeW(HKEY_CURRENT_USER, path.c_str()));
        }

        TestKey(const TestKey&) = delete;
        TestKey& operator=(const TestKey&) = delete;

        void SetBytes(const wchar_t* name, const void* data, DWORD cb, DWORD type = REG_SZ) const
        {
            static_cast<void>(::RegSetValueExW(key, name, 0, type, static_cast<const BYTE*>(data), cb));
        }

        void SetString(const wchar_t* name, const std::wstring& value) const
        {
            SetBytes(name, value.c_str(), static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
        }
    };

    // The reader before the C-L3 change, a size probe then a fetch. The new one
    // must return the same string for every value.
    [[nodiscard]] std::wstring OldReadString(HKEY key, const wchar_t* name)
    {
        DWORD type = 0;
        DWORD cb = 0;
        if (::RegQueryValueExW(key, name, nullptr, &type, nullptr, &cb) != ERROR_SUCCESS || cb == 0)
        {
            return {};
        }
        std::wstring value(cb / sizeof(wchar_t) + 1, L'\0');
        if (::RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<LPBYTE>(value.data()), &cb) != ERROR_SUCCESS)
        {
            return {};
        }
        value.resize(::wcsnlen(value.c_str(), value.size()));
        return value;
    }

    void TestReadString()
    {
        TestKey k;
        CHECK(k.key != nullptr);
        if (k.key == nullptr)
        {
            return;
        }
        // Around the 512-character stack buffer, and far past it.
        for (const size_t n : {size_t{0}, size_t{1}, size_t{10}, size_t{510}, size_t{511}, size_t{512}, size_t{513},
                               size_t{5000}})
        {
            const std::wstring value(n, L'v');
            k.SetString(L"s", value);
            CHECK(psinfo::ReadString(k.key, L"s") == value);
            CHECK(OldReadString(k.key, L"s") == value);
        }
        // Unterminated data, odd length, embedded NUL, missing value.
        const wchar_t raw[] = {L'a', L'b', L'c'};
        k.SetBytes(L"raw", raw, sizeof(raw));
        CHECK(psinfo::ReadString(k.key, L"raw") == L"abc" && OldReadString(k.key, L"raw") == L"abc");
        const BYTE odd[] = {'x', 0, 'y'};
        k.SetBytes(L"odd", odd, sizeof(odd));
        // An odd-length REG_SZ (corrupt data) loses its dangling byte now: with room
        // to spare RegQueryValueExW terminates after the whole characters. The old
        // exact-size read turned the byte into one more character.
        CHECK(psinfo::ReadString(k.key, L"odd") == L"x");
        CHECK(OldReadString(k.key, L"odd") == L"xy");
        const wchar_t nul[] = {L'a', 0, L'b', 0};
        k.SetBytes(L"nul", nul, sizeof(nul));
        CHECK(psinfo::ReadString(k.key, L"nul") == L"a" && OldReadString(k.key, L"nul") == L"a");
        k.SetBytes(L"empty", nullptr, 0);
        CHECK(psinfo::ReadString(k.key, L"empty").empty());
        CHECK(psinfo::ReadString(k.key, L"missing").empty());

        const DWORD mhz = 3600;
        k.SetBytes(L"d", &mhz, sizeof(mhz), REG_DWORD);
        CHECK(psinfo::ReadDword(k.key, L"d") == 3600);
        CHECK(psinfo::ReadDword(k.key, L"missing") == 0);
    }

    void TestEnum()
    {
        TestKey k;
        if (k.key == nullptr)
        {
            return;
        }
        // S-L20: a 255-character name, the registry maximum, fits the 264 buffer.
        const std::wstring longName(255, L'k');
        for (const std::wstring& n : {std::wstring(L"KB1"), longName})
        {
            HKEY sub = nullptr;
            CHECK(::RegCreateKeyExW(k.key, n.c_str(), 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &sub, nullptr) ==
                  ERROR_SUCCESS);
            if (sub != nullptr)
            {
                ::RegCloseKey(sub);
            }
        }
        std::vector<std::wstring> seen;
        wchar_t name[264] = {};
        for (DWORD i = 0; psinfo::EnumSubKey(k.key, i, name); ++i)
        {
            seen.emplace_back(name);
        }
        CHECK(seen.size() == 2);
        CHECK(std::find(seen.begin(), seen.end(), longName) != seen.end());

        // A buffer too small for a name ends the walk instead of overrunning it.
        wchar_t tiny[4] = {};
        DWORD count = 0;
        for (DWORD i = 0; psinfo::EnumSubKey(k.key, i, tiny); ++i)
        {
            ++count;
        }
        CHECK(count <= 1);
    }

    [[nodiscard]] bool MakeKey(HKEY parent, const std::wstring& sub, const wchar_t* description = nullptr)
    {
        HKEY key = nullptr;
        if (::RegCreateKeyExW(parent, sub.c_str(), 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &key, nullptr) !=
            ERROR_SUCCESS)
        {
            return false;
        }
        LSTATUS st = ERROR_SUCCESS;
        if (description != nullptr)
        {
            st = ::RegSetValueExW(key, L"Description", 0, REG_SZ, reinterpret_cast<const BYTE*>(description),
                                  static_cast<DWORD>((::wcslen(description) + 1) * sizeof(wchar_t)));
        }
        ::RegCloseKey(key);
        return st == ERROR_SUCCESS;
    }

    // The hotfix sources open with KEY_WOW64_64KEY in a 32-bit build under
    // WOW64, as the original's IsWow64Process check does, and with plain
    // KEY_READ otherwise. The walks are run on an invented tree with that mask.
    void TestHotfixSources()
    {
#if defined(_WIN64)
        CHECK(psinfo::HotfixAccess() == static_cast<REGSAM>(KEY_READ));
#else
        BOOL wow64 = FALSE;
        CHECK(::IsWow64Process(::GetCurrentProcess(), &wow64));
        const REGSAM expected = wow64 ? static_cast<REGSAM>(KEY_READ | KEY_WOW64_64KEY) : static_cast<REGSAM>(KEY_READ);
        CHECK(psinfo::HotfixAccess() == expected);
#endif
        TestKey k;
        if (k.key == nullptr)
        {
            return;
        }
        const REGSAM access = psinfo::HotfixAccess();
        CHECK(MakeKey(k.key, L"Updates\\KB2", L"Synthetic update two"));
        CHECK(MakeKey(k.key, L"Updates\\Pack\\KB1", L"Synthetic update one"));
        std::vector<psinfo::Hotfix> list;
        psinfo::CollectUpdates(HKEY_CURRENT_USER, k.path + L"\\Updates", list, access);
        CHECK(list.size() == 2);
        CHECK(list.size() == 2 && list[0].name == L"Synthetic update two" && list[1].name == L"Synthetic update one");

        // The Hotfix key under the test root: a name already inside a collected
        // entry is skipped, a new one is added.
        CHECK(MakeKey(k.key, L"Software\\Microsoft\\Windows NT\\CurrentVersion\\Hotfix\\one"));
        CHECK(MakeKey(k.key, L"Software\\Microsoft\\Windows NT\\CurrentVersion\\Hotfix\\Q999"));
        psinfo::CollectHotfixKeys(k.key, list, access);
        CHECK(list.size() == 3 && list.back().name == L"Q999");

        HKEY ie = nullptr;
        CHECK(::RegCreateKeyExW(k.key, L"Software\\Microsoft\\Windows\\CurrentVersion\\Internet Settings", 0, nullptr, 0,
                                KEY_ALL_ACCESS, nullptr, &ie, nullptr) == ERROR_SUCCESS);
        if (ie != nullptr)
        {
            const std::wstring minor = L";SP1;;KB7;";
            static_cast<void>(::RegSetValueExW(ie, L"MinorVersion", 0, REG_SZ,
                                               reinterpret_cast<const BYTE*>(minor.c_str()),
                                               static_cast<DWORD>((minor.size() + 1) * sizeof(wchar_t))));
            ::RegCloseKey(ie);
        }
        psinfo::CollectIeVersions(k.key, list, access);
        CHECK(list.size() == 5 && list[3].name == L"Internet Explorer - SP1" &&
              list[4].name == L"Internet Explorer - KB7");
    }

    void TestHelpers()
    {
        CHECK(psinfo::TrimProcessorName(L"   Intel(R) Core(TM) i7 CPU @ 3.60GHz") == L"Intel(R) Core(TM) i7 CPU @");
        CHECK(psinfo::TrimProcessorName(L"AMD Ryzen 7") == L"AMD Ryzen 7");
        CHECK(psinfo::SizeString(0).empty());
        CHECK(psinfo::SizeString(2048) == L"2.00 KB");
        CHECK(psinfo::SizeString(3ULL * 1024 * 1024) == L"3.00 MB");
        CHECK(psinfo::SizeString(5ULL * 1024 * 1024 * 1024) == L"5.00 GB");

        std::vector<std::string> store{"psinfo", "-h", "-c", "-t", "\\t", "\\\\host", "kernel"};
        std::vector<char*> argv;
        for (auto& s : store)
        {
            argv.push_back(s.data());
        }
        argv.push_back(nullptr);
        int argc = static_cast<int>(store.size());
        psinfo::g_opt = psinfo::Options{};
        CHECK(psinfo::StripToolFlags(argc, argv.data()));
        CHECK(argc == 3 && psinfo::g_opt.hotfixes && psinfo::g_opt.csv && psinfo::g_opt.delimiter == L'\t');

        std::vector<std::string> bad{"psinfo", "-t", ","};
        std::vector<char*> badArgv;
        for (auto& s : bad)
        {
            badArgv.push_back(s.data());
        }
        badArgv.push_back(nullptr);
        int badArgc = static_cast<int>(bad.size());
        psinfo::g_opt = psinfo::Options{};
        CHECK(!psinfo::StripToolFlags(badArgc, badArgv.data())); // -t needs -c first
    }
}

int main()
{
    TestReadString();
    TestEnum();
    TestHotfixSources();
    TestHelpers();
    return rews::test::Report("PsInfoTests");
}
