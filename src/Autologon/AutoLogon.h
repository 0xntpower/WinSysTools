// AutoLogon.h -- Winlogon autologon enable/disable logic, the LSA DefaultPassword
// secret handling, and the current-state read for the Autologon recreation.
//
// Recovered from Autologon64.exe:
//   enable  -- sub_140002910
//   disable -- the WM_COMMAND id 2 path of sub_140003020
//   read    -- the WM_INITDIALOG path of sub_140003020
//   eula    -- sub_140001460 / sub_140001500 / sub_140001DB0
//
// Registry values live under HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\
// Winlogon. The password is kept as the LSA private secret "DefaultPassword"
// through LsaStorePrivateData. When the LSA policy cannot be opened or written,
// the original falls back to a plaintext registry value in both modes. The
// recreation keeps that fallback, with its warning, in the dialog only. From the
// command line, where nobody sees a warning, it refuses (S-M17).
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <ntsecapi.h>

#include <string>
#include <vector>

#include "../common/UniqueHandle.h"
#include "../common/Wipe.h"

#pragma comment(lib, "advapi32.lib")

namespace autologon
{
    inline constexpr wchar_t kWinlogonKey[] = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Winlogon";
    inline constexpr wchar_t kControlKey[]  = L"System\\CurrentControlSet\\Control";
    inline constexpr wchar_t kDefaultUserName[]   = L"DefaultUserName";
    inline constexpr wchar_t kDefaultDomainName[] = L"DefaultDomainName";
    inline constexpr wchar_t kDefaultPassword[]   = L"DefaultPassword";
    inline constexpr wchar_t kAutoAdminLogon[]    = L"AutoAdminLogon";
    inline constexpr wchar_t kEasSubKey[]         = L"EAS";

    inline constexpr USHORT kMaxLsaBytes = 0xFFFD;
    inline constexpr DWORD  kFieldChars  = 256;
    inline constexpr NTSTATUS kStatusObjectNameNotFound = static_cast<NTSTATUS>(0xC0000034L);

    enum class EnableResult
    {
        SuccessEncrypted = 0,   // LSA secret stored, no plaintext in the registry
        SuccessPlaintext,       // a plaintext DefaultPassword is in the registry
        InvalidCredentials,
        OpenKeyFailed,
        WriteUserFailed,
        WriteDomainFailed,
        WritePasswordFailed,
        SetAutoAdminFailed,
        PlaintextRefused        // command line: the LSA store failed and no fallback was made
    };

    // The process exit code of the command-line mode, as sub_140002910 returns
    // it: 0 on success (encrypted or not), 1 for bad credentials or the Winlogon
    // key, 2 to 5 for the user, domain, password and AutoAdminLogon writes. A
    // refused fallback reports the password code, 4.
    [[nodiscard]] constexpr int ExitCode(EnableResult r) noexcept
    {
        switch (r)
        {
        case EnableResult::SuccessEncrypted:
        case EnableResult::SuccessPlaintext:
            return 0;
        case EnableResult::InvalidCredentials:
        case EnableResult::OpenKeyFailed:
            return 1;
        case EnableResult::WriteUserFailed:
            return 2;
        case EnableResult::WriteDomainFailed:
            return 3;
        case EnableResult::WritePasswordFailed:
        case EnableResult::PlaintextRefused:
            return 4;
        case EnableResult::SetAutoAdminFailed:
            return 5;
        }
        return 1;
    }

    enum class DisableResult
    {
        Success = 0,
        OpenKeyFailed,
        SetAutoAdminFailed,
        DeletePasswordFailed    // the plaintext value or the LSA secret is still there
    };

    struct CurrentState
    {
        std::wstring user;
        std::wstring domain;
        std::wstring password;
        bool keyOpened = false;

        CurrentState() = default;
        ~CurrentState()
        {
            rews::SecureWipe(password);
        }
        CurrentState(const CurrentState&) = delete;
        CurrentState& operator=(const CurrentState&) = delete;
        CurrentState(CurrentState&&) = default;
        CurrentState& operator=(CurrentState&&) = delete;
    };

    [[nodiscard]] inline bool NtOk(NTSTATUS status) noexcept
    {
        return status >= 0;
    }

    // KEY_WOW64_64KEY when the current process runs under WOW64, otherwise 0. A
    // native x64 process is never WOW64, so this resolves to 0 at run time, which
    // matches the original's dword_140065DA8 on the x64 build.
    [[nodiscard]] inline REGSAM Wow64Flag()
    {
        BOOL wow64 = FALSE;
        if (!::IsWow64Process(::GetCurrentProcess(), &wow64))
        {
            wow64 = FALSE;
        }
        return wow64 ? KEY_WOW64_64KEY : 0;
    }

    [[nodiscard]] inline bool SetSz(HKEY key, const wchar_t* name, const wchar_t* value)
    {
        const size_t chars = ::wcslen(value) + 1;
        return ::RegSetValueExW(key, name, 0, REG_SZ,
                   reinterpret_cast<const BYTE*>(value),
                   static_cast<DWORD>(chars * sizeof(wchar_t))) == ERROR_SUCCESS;
    }

    // True when the value is gone, whether this call deleted it or it was absent.
    [[nodiscard]] inline bool DeleteValueGone(HKEY key, const wchar_t* name)
    {
        const LSTATUS st = ::RegDeleteValueW(key, name);
        return st == ERROR_SUCCESS || st == ERROR_FILE_NOT_FOUND;
    }

    // Returns false when the value is absent, leaving `out` untouched so the caller's
    // default survives, which is how the dialog keeps the current account name.
    inline bool ReadSz(HKEY key, const wchar_t* name, std::wstring& out)
    {
        DWORD type = 0;
        DWORD bytes = 0;
        if (::RegQueryValueExW(key, name, nullptr, &type, nullptr, &bytes) != ERROR_SUCCESS)
        {
            return false;
        }
        std::wstring buf(bytes / sizeof(wchar_t) + 1, L'\0');
        rews::WipeOnExit<std::wstring> wipe(buf); // the value may be a plaintext password
        DWORD cb = static_cast<DWORD>(buf.size() * sizeof(wchar_t));
        if (::RegQueryValueExW(key, name, nullptr, &type,
                               reinterpret_cast<LPBYTE>(buf.data()), &cb) != ERROR_SUCCESS)
        {
            return false;
        }
        const size_t chars = ::wcslen(buf.c_str());
        rews::SecureWipe(out);
        out.reserve(chars);
        out.assign(buf.c_str(), chars);
        return true;
    }

    inline void InitLsaString(LSA_UNICODE_STRING& s, const wchar_t* value)
    {
        size_t bytes = ::wcslen(value) * sizeof(wchar_t);
        if (bytes > kMaxLsaBytes)
        {
            bytes = kMaxLsaBytes;
        }
        s.Buffer = const_cast<wchar_t*>(value);
        s.Length = static_cast<USHORT>(bytes);
        s.MaximumLength = static_cast<USHORT>(bytes + sizeof(wchar_t));
    }

    // Store the password as the LSA private secret "DefaultPassword", or delete
    // the secret when password is null. Returns true when the secret was stored,
    // or is gone after a delete. SECURITY: writes a real secret into the LSA
    // policy only when called with a real password.
    [[nodiscard]] inline bool StoreLsaSecret(const wchar_t* password)
    {
        LSA_OBJECT_ATTRIBUTES attrs{};
        attrs.Length = sizeof(attrs);
        LSA_HANDLE policy = nullptr;
        if (!NtOk(::LsaOpenPolicy(nullptr, &attrs, POLICY_CREATE_SECRET, &policy)))
        {
            return false;
        }

        LSA_UNICODE_STRING name{};
        LSA_UNICODE_STRING data{};
        InitLsaString(name, kDefaultPassword);
        NTSTATUS st = 0;
        if (password != nullptr)
        {
            InitLsaString(data, password);
            st = ::LsaStorePrivateData(policy, &name, &data);
        }
        else
        {
            st = ::LsaStorePrivateData(policy, &name, nullptr);
            if (st == kStatusObjectNameNotFound)
            {
                st = 0;
            }
        }
        static_cast<void>(::LsaClose(policy)); // nothing to recover if the close fails
        return NtOk(st);
    }

    // Remove the Exchange ActiveSync "EAS" policy key, which can block autologon.
    // The original opens Control with full access and deletes the EAS subkey,
    // ignoring the result, since the key is usually absent.
    inline void RemoveEasPolicy()
    {
        rews::UniqueHKey control;
        if (::RegOpenKeyExW(HKEY_LOCAL_MACHINE, kControlKey, 0, KEY_ALL_ACCESS, control.put()) == ERROR_SUCCESS)
        {
            static_cast<void>(::RegDeleteKeyW(control.get(), kEasSubKey));
        }
    }

    // Read the account to pre-fill, matching the original: the current token user is
    // the default, then any existing Winlogon DefaultUserName / DefaultDomainName /
    // DefaultPassword override it. Read-only.
    inline void CurrentAccount(std::wstring& user, std::wstring& domain)
    {
        rews::UniqueHandle token;
        if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, token.put()))
        {
            return;
        }
        DWORD len = 0;
        static_cast<void>(::GetTokenInformation(token.get(), TokenUser, nullptr, 0, &len)); // sizing call
        if (len != 0)
        {
            std::vector<BYTE> buf(len);
            if (::GetTokenInformation(token.get(), TokenUser, buf.data(), len, &len))
            {
                const auto* tu = reinterpret_cast<const TOKEN_USER*>(buf.data());
                wchar_t name[kFieldChars] = {};
                wchar_t dom[kFieldChars] = {};
                DWORD cchName = kFieldChars;
                DWORD cchDom = kFieldChars;
                SID_NAME_USE use{};
                if (::LookupAccountSidW(nullptr, tu->User.Sid, name, &cchName, dom, &cchDom, &use))
                {
                    user = name;
                    domain = dom;
                }
            }
        }
    }

    [[nodiscard]] inline CurrentState ReadCurrentState()
    {
        CurrentState s;
        CurrentAccount(s.user, s.domain);
        rews::UniqueHKey winlogon;
        if (::RegOpenKeyExW(HKEY_LOCAL_MACHINE, kWinlogonKey, 0, Wow64Flag() | KEY_READ, winlogon.put()) == ERROR_SUCCESS)
        {
            s.keyOpened = true;
            ReadSz(winlogon.get(), kDefaultUserName, s.user);
            ReadSz(winlogon.get(), kDefaultDomainName, s.domain);
            ReadSz(winlogon.get(), kDefaultPassword, s.password);
        }
        return s;
    }

    // Enable autologon. SECURITY: this writes the Winlogon values, stores the LSA
    // secret and sets AutoAdminLogon=1 on the local machine. Call only with real
    // credentials when autologon is actually wanted. allowPlaintext lets a failed
    // LSA store fall back to a plaintext DefaultPassword, as the original does.
    // The dialog passes true and warns, the command line passes false (S-M17).
    [[nodiscard]] inline EnableResult Enable(const wchar_t* user, const wchar_t* domain, const wchar_t* password,
                                             bool allowPlaintext)
    {
        rews::UniqueHandle token;
        if (!::LogonUserW(user, domain, password, LOGON32_LOGON_INTERACTIVE, LOGON32_PROVIDER_DEFAULT, token.put()))
        {
            return EnableResult::InvalidCredentials;
        }
        token.reset();

        rews::UniqueHKey winlogon;
        if (::RegOpenKeyExW(HKEY_LOCAL_MACHINE, kWinlogonKey, 0, Wow64Flag() | KEY_WRITE, winlogon.put()) != ERROR_SUCCESS)
        {
            return EnableResult::OpenKeyFailed;
        }

        if (!SetSz(winlogon.get(), kDefaultUserName, user))
        {
            return EnableResult::WriteUserFailed;
        }
        if (!SetSz(winlogon.get(), kDefaultDomainName, domain))
        {
            return EnableResult::WriteDomainFailed;
        }

        bool plaintext = false;
        if (StoreLsaSecret(password))
        {
            // The secret lives in the LSA policy, so drop any stale plaintext value.
            // When that copy cannot be removed the password is not only encrypted,
            // so the result says so (S-L24).
            plaintext = !DeleteValueGone(winlogon.get(), kDefaultPassword);
        }
        else if (!allowPlaintext)
        {
            return EnableResult::PlaintextRefused;
        }
        else if (!SetSz(winlogon.get(), kDefaultPassword, password))
        {
            return EnableResult::WritePasswordFailed;
        }
        else
        {
            plaintext = true;
        }

        RemoveEasPolicy();

        if (!SetSz(winlogon.get(), kAutoAdminLogon, L"1"))
        {
            return EnableResult::SetAutoAdminFailed;
        }

        return plaintext ? EnableResult::SuccessPlaintext : EnableResult::SuccessEncrypted;
    }

    // Disable autologon. Deletes the three Winlogon values and sets
    // AutoAdminLogon=0, as the original. Then deletes the LSA secret, which the
    // original leaves behind (S-M19). A password that is still stored in either
    // place is reported (S-L24). The user and domain names are not secret, so a
    // failure to delete them is not reported, as in the original.
    [[nodiscard]] inline DisableResult Disable()
    {
        rews::UniqueHKey winlogon;
        if (::RegOpenKeyExW(HKEY_LOCAL_MACHINE, kWinlogonKey, 0, Wow64Flag() | KEY_WRITE, winlogon.put()) != ERROR_SUCCESS)
        {
            return DisableResult::OpenKeyFailed;
        }
        static_cast<void>(DeleteValueGone(winlogon.get(), kDefaultUserName));
        const bool plainGone = DeleteValueGone(winlogon.get(), kDefaultPassword);
        static_cast<void>(DeleteValueGone(winlogon.get(), kDefaultDomainName));
        if (!SetSz(winlogon.get(), kAutoAdminLogon, L"0"))
        {
            return DisableResult::SetAutoAdminFailed;
        }
        const bool secretGone = StoreLsaSecret(nullptr);
        return plainGone && secretGone ? DisableResult::Success : DisableResult::DeletePasswordFailed;
    }
}
