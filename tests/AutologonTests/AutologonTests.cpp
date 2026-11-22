// AutologonTests -- the Autologon helpers that touch nothing real.
//
// AutoLogon.h is compiled unchanged. The exit codes are the original's, read
// from sub_140002910 in Autologon64.exe (0 on success, 1 for bad credentials or
// the Winlogon key, 2 to 5 for the user, domain, password and AutoAdminLogon
// writes). Registry helpers run on a throwaway HKCU key that is deleted at the
// end. Enable is called only with an account that does not exist, so LogonUser
// fails before any write. Nothing here reads or writes the real Winlogon key or
// an LSA secret.
#include <windows.h>

#include <string>

#include "check.h"
#include "Autologon/AutoLogon.h"

namespace
{
    void TestExitCodes()
    {
        using autologon::EnableResult;
        using autologon::ExitCode;
        CHECK(ExitCode(EnableResult::SuccessEncrypted) == 0);
        CHECK(ExitCode(EnableResult::SuccessPlaintext) == 0);
        CHECK(ExitCode(EnableResult::InvalidCredentials) == 1);
        CHECK(ExitCode(EnableResult::OpenKeyFailed) == 1);
        CHECK(ExitCode(EnableResult::WriteUserFailed) == 2);
        CHECK(ExitCode(EnableResult::WriteDomainFailed) == 3);
        CHECK(ExitCode(EnableResult::WritePasswordFailed) == 4);
        CHECK(ExitCode(EnableResult::SetAutoAdminFailed) == 5);
        CHECK(ExitCode(EnableResult::PlaintextRefused) == 4);
    }

    void TestBadAccount()
    {
        const std::wstring user = L"rews-nouser-" + std::to_wstring(::GetCurrentProcessId());
        CHECK(autologon::Enable(user.c_str(), L".", L"synthetic-Pw1!", false) ==
              autologon::EnableResult::InvalidCredentials);
        CHECK(autologon::Enable(user.c_str(), L".", L"synthetic-Pw1!", true) ==
              autologon::EnableResult::InvalidCredentials);
    }

    void TestRegistryHelpers()
    {
        const std::wstring sub = L"Software\\rews-AutologonTests-" + std::to_wstring(::GetCurrentProcessId());
        rews::UniqueHKey key;
        CHECK(::RegCreateKeyExW(HKEY_CURRENT_USER, sub.c_str(), 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, key.put(),
                                nullptr) == ERROR_SUCCESS);

        // ReadSz leaves the caller's default alone when the value is absent.
        std::wstring out = L"keep";
        CHECK(!autologon::ReadSz(key.get(), L"Missing", out));
        CHECK(out == L"keep");

        CHECK(autologon::SetSz(key.get(), L"Name", L"synthetic-user"));
        CHECK(autologon::ReadSz(key.get(), L"Name", out));
        CHECK(out == L"synthetic-user");

        // A value with an embedded NUL reads up to the NUL, as wcslen did before.
        const wchar_t embedded[] = L"ab\0cd";
        CHECK(::RegSetValueExW(key.get(), L"Embedded", 0, REG_SZ, reinterpret_cast<const BYTE*>(embedded),
                               sizeof(embedded)) == ERROR_SUCCESS);
        CHECK(autologon::ReadSz(key.get(), L"Embedded", out));
        CHECK(out == L"ab");

        // An unterminated value of odd length still reads within its buffer.
        const BYTE odd[5] = {'x', 0, 'y', 0, 'z'};
        CHECK(::RegSetValueExW(key.get(), L"Odd", 0, REG_SZ, odd, sizeof(odd)) == ERROR_SUCCESS);
        CHECK(autologon::ReadSz(key.get(), L"Odd", out));
        CHECK(out.rfind(L"xy", 0) == 0 && out.size() <= 3);

        // A long value reads whole.
        const std::wstring longValue(5000, L'p');
        CHECK(autologon::SetSz(key.get(), L"Long", longValue.c_str()));
        CHECK(autologon::ReadSz(key.get(), L"Long", out));
        CHECK(out == longValue);

        // DeleteValueGone: true when deleted and when already absent (S-L24).
        CHECK(autologon::DeleteValueGone(key.get(), L"Name"));
        CHECK(!autologon::ReadSz(key.get(), L"Name", out));
        CHECK(autologon::DeleteValueGone(key.get(), L"Name"));

        // On a key opened read-only the delete fails, and that is reported.
        rews::UniqueHKey readOnly;
        CHECK(::RegOpenKeyExW(HKEY_CURRENT_USER, sub.c_str(), 0, KEY_QUERY_VALUE, readOnly.put()) == ERROR_SUCCESS);
        CHECK(!autologon::DeleteValueGone(readOnly.get(), L"Long"));

        readOnly.reset();
        key.reset();
        CHECK(::RegDeleteTreeW(HKEY_CURRENT_USER, sub.c_str()) == ERROR_SUCCESS);
    }
}

int main()
{
    TestExitCodes();
    TestBadAccount();
    TestRegistryHelpers();
    return rews::test::Report("AutologonTests");
}
