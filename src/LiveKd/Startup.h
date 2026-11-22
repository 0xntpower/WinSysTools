// LiveKd startup gates: the EULA flag check and accept (sub_1400018B0), the
// elevation check (sub_140008170), the named-privilege enabler (sub_140002240),
// and the native-live-dump support probe (sub_14000BDA0). See analysis/LiveKd.md.
#pragma once

#include "LiveKdCommon.h"

#include "../common/Eula.h"

namespace livekd
{
    using RtlGetVersionFn = LONG(NTAPI*)(PRTL_OSVERSIONINFOW);

    // EULA gate (sub_1400018B0) through the shared descriptor (A-M3). Matches the
    // standalone Sysinternals pattern: the suite-wide flag under HKLM or
    // HKCU\Software\Sysinternals, or the per-tool flag under
    // HKCU\Software\Sysinternals\LiveKd, read from the 64-bit view, any nonzero
    // value, and the per-tool flag written on every accepted run. The notice text
    // is LiveKd's own, so the prompt stays here.
    [[nodiscard]] inline rews::eula::Descriptor EulaDescriptor()
    {
        rews::eula::Descriptor d;
        d.appKey = L"Software\\Sysinternals\\LiveKd";
        d.title = L"LiveKd";
        d.checks = rews::eula::Checks::SuiteAndApp;
        d.view = KEY_WOW64_64KEY;
        d.requireDword = false;
        d.record = rews::eula::Record::Always;
        return d;
    }

    // ponytail: the original pops a RichEdit GUI dialog on an interactive desktop
    // (sub_1400018B0). The console message is the faithful headless path for a
    // CLI tool, so the dialog is skipped by design.
    [[nodiscard]] inline bool EnsureEula(bool acceptFlag)
    {
        const rews::eula::Descriptor d = EulaDescriptor();
        if (acceptFlag || rews::eula::IsAccepted(d))
        {
            static_cast<void>(rews::eula::RecordAccepted(d)); // the run goes ahead even if the write fails, as before
            return true;
        }
        std::fputs("\nLiveKd License Agreement\n", stderr);
        std::fputs("This is the first run of this program. "
                   "You must accept the EULA to continue.\n",
                   stderr);
        std::fputs("Use -accepteula to accept the EULA.\n\n", stderr);
        return false;
    }

    // Elevation check (sub_140008170). CheckTokenMembership against the effective
    // token reports the Administrators group as absent for a non-elevated admin,
    // which is the real "running elevated" test the original's token-group walk
    // performs.
    [[nodiscard]] inline bool IsRunningElevated()
    {
        SID_IDENTIFIER_AUTHORITY ntAuthority = SECURITY_NT_AUTHORITY;
        PSID adminSid = nullptr;
        if (!AllocateAndInitializeSid(&ntAuthority, 2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_ADMINS, 0, 0, 0, 0,
                                      0, 0, &adminSid))
        {
            return false;
        }
        BOOL isMember = FALSE;
        if (!CheckTokenMembership(nullptr, adminSid, &isMember))
        {
            isMember = FALSE;
        }
        FreeSid(adminSid);
        return isMember != FALSE;
    }

    // Enable a named privilege on the process token (sub_140002240).
    [[nodiscard]] inline bool EnablePrivilege(const wchar_t* name)
    {
        HANDLE rawToken = nullptr;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &rawToken))
        {
            return false;
        }
        const rews::UniqueHandle token(rawToken);
        LUID luid{};
        if (!LookupPrivilegeValueW(nullptr, name, &luid))
        {
            return false;
        }
        TOKEN_PRIVILEGES tp{};
        tp.PrivilegeCount = 1;
        tp.Privileges[0].Luid = luid;
        tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        if (!AdjustTokenPrivileges(token.get(), FALSE, &tp, sizeof(tp), nullptr, nullptr))
        {
            return false;
        }
        return GetLastError() == ERROR_SUCCESS;
    }

    // Native live-dump support needs Windows 8.1 or above. RtlGetVersion is used in
    // place of the VersionHelpers macros because those honour the app manifest's
    // compatibility lie and would misreport the real build (sub_14000BDA0).
    [[nodiscard]] inline bool IsNativeLiveDumpSupported()
    {
        const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
        if (ntdll == nullptr)
        {
            return false;
        }
        const auto rtlGetVersion =
            reinterpret_cast<RtlGetVersionFn>(reinterpret_cast<void*>(GetProcAddress(ntdll, "RtlGetVersion")));
        if (rtlGetVersion == nullptr)
        {
            return false;
        }
        RTL_OSVERSIONINFOW info{};
        info.dwOSVersionInfoSize = sizeof(info);
        if (rtlGetVersion(&info) < 0)
        {
            return false;
        }
        if (info.dwMajorVersion > 6)
        {
            return true;
        }
        return info.dwMajorVersion == 6 && info.dwMinorVersion >= 3;
    }
} // namespace livekd
