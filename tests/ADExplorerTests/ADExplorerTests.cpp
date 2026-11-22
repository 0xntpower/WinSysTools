// ADExplorerTests -- the ADExplorer value formatters, ADsPath building and settings.
//
// AdClient.cpp is compiled unchanged. Nothing here binds to a directory. The
// answers come from outside the code: the well-known SID S-1-5-32-544 and its
// published byte layout, ADSI's own Pathname object, and the registry layout the
// original writes under HKCU\Software\MSDART\Active Directory Explorer, checked
// in a throwaway key that is deleted afterwards.
#include <windows.h>

#include <bit>
#include <cstring>
#include <string>
#include <vector>

#include "check.h"
#include "GuardedBuffer.h"
#include "ADExplorer/AdClient.h"
#include "ADExplorer/Settings.h"

namespace
{
    // S-1-5-32-544, BUILTIN\Administrators: revision 1, two sub-authorities,
    // authority 5, sub-authorities 32 and 544 little-endian.
    const unsigned char kAdmins[16] = {1, 2, 0, 0, 0, 0, 0, 5, 32, 0, 0, 0, 0x20, 2, 0, 0};

    std::wstring SidOf(const unsigned char* bytes, size_t n)
    {
        rews::test::GuardedBuffer g(std::span<const unsigned char>(bytes, n));
        CHECK(g.ok());
        return ad::detail::FormatSid(g.data(), static_cast<DWORD>(n));
    }

    void TestFormatters()
    {
        CHECK(SidOf(kAdmins, sizeof(kAdmins)) == L"S-1-5-32-544");

        // A SID whose count claims more sub-authorities than the value holds is not
        // read past its end (S-L14). Each case sits flush against a no-access page.
        CHECK(SidOf(kAdmins, 12).empty());
        CHECK(SidOf(kAdmins, 8).empty());
        CHECK(SidOf(kAdmins, 7).empty());
        CHECK(SidOf(kAdmins, 1).empty());
        unsigned char many[16] = {};
        std::memcpy(many, kAdmins, sizeof(many));
        many[1] = 15; // needs 8 + 60 bytes
        CHECK(SidOf(many, sizeof(many)).empty());
        CHECK(ad::detail::FormatSid(nullptr, 16).empty());

        // GUID in the registry byte order, and hex with spaces.
        const GUID g = {0x01234567, 0x89AB, 0xCDEF, {0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF}};
        const BYTE* gb = reinterpret_cast<const BYTE*>(&g);
        CHECK(ad::detail::FormatGuid(gb, sizeof(GUID)) == L"{01234567-89AB-CDEF-0123-456789ABCDEF}");
        CHECK(ad::detail::FormatGuid(gb, sizeof(GUID) - 1).empty());
        const BYTE hex[3] = {0x00, 0xA5, 0xFF};
        CHECK(ad::detail::FormatHex(hex, 3) == L"00 a5 ff");
        CHECK(ad::detail::FormatHex(hex, 0).empty());

        // An objectSid octet string formats as a SID, a short one falls back to hex.
        ADSVALUE v{};
        v.dwType = ADSTYPE_OCTET_STRING;
        v.OctetString.dwLength = sizeof(kAdmins);
        v.OctetString.lpValue = const_cast<BYTE*>(kAdmins);
        CHECK(ad::detail::FormatValue(L"objectSid", v) == L"S-1-5-32-544");
        v.OctetString.dwLength = 12;
        CHECK(ad::detail::FormatValue(L"objectSid", v) == L"01 02 00 00 00 00 00 05 20 00 00 00");

        CHECK(ad::LeadingRdn(L"CN=Smith\\, Jeff,CN=Users,DC=contoso,DC=com") == L"CN=Smith\\, Jeff");
        CHECK(ad::LeadingRdn(L"DC=com") == L"DC=com");
    }

    void TestPaths()
    {
        // ADSI's own Pathname object escapes the ADSI separator inside a DN (S-L7),
        // so an object named with a slash binds to itself and not to a sibling path.
        CHECK(ad::BuildAdsPath(L"", L"CN=Users,DC=contoso,DC=com") == L"LDAP://CN=Users,DC=contoso,DC=com");
        CHECK(ad::BuildAdsPath(L"dc01.contoso.com", L"CN=Users,DC=contoso,DC=com") ==
              L"LDAP://dc01.contoso.com/CN=Users,DC=contoso,DC=com");
        CHECK(ad::BuildAdsPath(L"", L"CN=a/b,DC=contoso,DC=com") == L"LDAP://CN=a\\/b,DC=contoso,DC=com");
        CHECK(ad::BuildAdsPath(L"", L"CN=Smith\\,Jeff,DC=contoso,DC=com") == L"LDAP://CN=Smith\\,Jeff,DC=contoso,DC=com");

        // The bind flags ask for signing and sealing (S-M14).
        CHECK(ad::kBindSecure == (ADS_SECURE_AUTHENTICATION | ADS_USE_SIGNING | ADS_USE_SEALING));
        CHECK(ad::kBindContainer == (ad::kBindSecure | ADS_FAST_BIND));

        // The session password moves and reassigns without losing its value.
        ad::SecretString a;
        a.Assign(L"Pa55w0rd-synthetic-and-long-enough-for-the-heap");
        ad::SecretString b(std::move(a));
        CHECK(b.Get() == L"Pa55w0rd-synthetic-and-long-enough-for-the-heap");
        b.Assign(L"x");
        CHECK(b.Get() == L"x");
    }

    void TestSettings()
    {
        const std::wstring sub = L"Software\\rews-ADExplorerTests-" + std::to_wstring(::GetCurrentProcessId());

        // Nothing there: nothing loads.
        const adexplorer::Settings none = adexplorer::LoadSettings(HKEY_CURRENT_USER, sub.c_str());
        CHECK(!none.havePlacement && !none.haveSplit);

        // A save writes the original's two values with the original's types.
        adexplorer::Settings s;
        s.havePlacement = true;
        s.placement.length = sizeof(s.placement);
        s.placement.showCmd = SW_SHOWNORMAL;
        s.placement.rcNormalPosition = {424, 227, 2136, 1142};
        s.haveSplit = true;
        s.split = 311;
        CHECK(adexplorer::SaveSettings(HKEY_CURRENT_USER, sub.c_str(), s));

        HKEY key = nullptr;
        CHECK(::RegOpenKeyExW(HKEY_CURRENT_USER, sub.c_str(), 0, KEY_QUERY_VALUE | KEY_SET_VALUE, &key) == ERROR_SUCCESS);
        DWORD type = 0;
        BYTE buf[64] = {};
        DWORD cb = sizeof(buf);
        CHECK(::RegQueryValueExW(key, L"ExplorerPos", nullptr, &type, buf, &cb) == ERROR_SUCCESS);
        CHECK(type == REG_BINARY && cb == 44 && std::memcmp(buf, &s.placement, 44) == 0);
        DWORD split = 0;
        cb = sizeof(split);
        CHECK(::RegQueryValueExW(key, L"ExplorerSplit", nullptr, &type, reinterpret_cast<BYTE*>(&split), &cb) ==
              ERROR_SUCCESS);
        CHECK(type == REG_DWORD && split == 311);

        const adexplorer::Settings back = adexplorer::LoadSettings(HKEY_CURRENT_USER, sub.c_str());
        CHECK(back.havePlacement && std::memcmp(&back.placement, &s.placement, sizeof(s.placement)) == 0);
        CHECK(back.haveSplit && back.split == 311);

        // Hostile values: a placement one byte short, a placement whose length field
        // is wrong, a split stored as four binary bytes (the original reads it
        // without a type check, so it counts) and a split of eight bytes.
        CHECK(::RegSetValueExW(key, L"ExplorerPos", 0, REG_BINARY, buf, 43) == ERROR_SUCCESS);
        CHECK(!adexplorer::LoadSettings(HKEY_CURRENT_USER, sub.c_str()).havePlacement);
        WINDOWPLACEMENT bad = s.placement;
        bad.length = 0;
        CHECK(::RegSetValueExW(key, L"ExplorerPos", 0, REG_BINARY, reinterpret_cast<const BYTE*>(&bad), sizeof(bad)) ==
              ERROR_SUCCESS);
        CHECK(!adexplorer::LoadSettings(HKEY_CURRENT_USER, sub.c_str()).havePlacement);
        const BYTE four[4] = {0x40, 0x01, 0, 0};
        CHECK(::RegSetValueExW(key, L"ExplorerSplit", 0, REG_BINARY, four, 4) == ERROR_SUCCESS);
        const adexplorer::Settings bin = adexplorer::LoadSettings(HKEY_CURRENT_USER, sub.c_str());
        CHECK(bin.haveSplit && bin.split == 0x140);
        const BYTE eight[8] = {1, 0, 0, 0, 0, 0, 0, 0};
        CHECK(::RegSetValueExW(key, L"ExplorerSplit", 0, REG_BINARY, eight, 8) == ERROR_SUCCESS);
        CHECK(!adexplorer::LoadSettings(HKEY_CURRENT_USER, sub.c_str()).haveSplit);

        ::RegCloseKey(key);
        CHECK(::RegDeleteTreeW(HKEY_CURRENT_USER, sub.c_str()) == ERROR_SUCCESS);
    }

    // The first-launch defaults (G2-N1). The constants are the doubles stored in
    // ADExplorer64.exe at 0x1400799A8 (0.33) and 0x1400799B0 (-0.166). The
    // 2560 by 1369 case is the hidden desktop the original was measured on:
    // 1712x915 at 424,227.
    void TestDefaults()
    {
        CHECK(std::bit_cast<unsigned long long>(adexplorer::kDefaultSplit) == 0x3FD51EB851EB851FULL);
        CHECK(std::bit_cast<unsigned long long>(-adexplorer::kDefaultInset) == 0xBFC53F7CED916873ULL);

        const WINDOWPLACEMENT a = adexplorer::DefaultPlacement(2560, 1369);
        CHECK(a.length == sizeof(a) && a.flags == 0 && a.showCmd == SW_SHOWNORMAL);
        CHECK(a.ptMinPosition.x == -1 && a.ptMinPosition.y == -1 && a.ptMaxPosition.x == -1 && a.ptMaxPosition.y == -1);
        CHECK(a.rcNormalPosition.left == 424 && a.rcNormalPosition.top == 227);
        CHECK(a.rcNormalPosition.right == 2136 && a.rcNormalPosition.bottom == 1142);
        CHECK(adexplorer::DefaultSplit(a.rcNormalPosition) == 565);

        const WINDOWPLACEMENT b = adexplorer::DefaultPlacement(1920, 1017);
        CHECK(b.rcNormalPosition.left == 318 && b.rcNormalPosition.top == 168);
        CHECK(b.rcNormalPosition.right == 1602 && b.rcNormalPosition.bottom == 849);
        CHECK(adexplorer::DefaultSplit(b.rcNormalPosition) == 424);

        // GetSystemMetrics reports 0 when it fails: an empty rect, no fault.
        const WINDOWPLACEMENT z = adexplorer::DefaultPlacement(0, 0);
        CHECK(z.rcNormalPosition.left == 0 && z.rcNormalPosition.right == 0 && adexplorer::DefaultSplit(z.rcNormalPosition) == 0);
    }
}

int main()
{
    const HRESULT hr = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    CHECK(SUCCEEDED(hr));
    TestFormatters();
    TestPaths();
    TestSettings();
    TestDefaults();
    if (SUCCEEDED(hr))
    {
        ::CoUninitialize();
    }
    return rews::test::Report("ADExplorerTests");
}
