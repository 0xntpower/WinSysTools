// Eula.h -- the Sysinternals license gate, driven by a per-tool descriptor (A-M3).
//
// The 17 gates in the tree run the same flow and differ only in data: which
// keys they read, the registry view, whether the value must be a REG_DWORD,
// when acceptance is written, the text, and how the user is asked. A tool fills
// a Descriptor with what its original does and calls EnsureAccepted. Record the
// choice in the tool's analysis note, so each difference is deliberate.
//
//   Checks::SuiteAndApp   HKLM\Software\Sysinternals, HKCU\Software\Sysinternals,
//                         then HKCU\<appKey> (Process Explorer, RamMap, PsTools)
//   Checks::AppOnly       HKCU\<appKey> only (DebugView, Strings, Whois)
//   view                  KEY_WOW64_64KEY in the copies that pass it, 0 otherwise
//   requireDword          only a REG_DWORD counts (Strings, Whois), otherwise any
//                         nonzero value of up to four bytes does
//   Record::Always        write HKCU\<appKey>\EulaAccepted = 1 on every accepted run
//   Record::WhenNew       write it only when the switch or the prompt accepted
//                         and no flag was found (DebugView)
//   Prompt::MessageBox    a Yes/No box with title and body
//   Prompt::ConsoleYesNo  "Accept Eula (Y/N)?" on stdout and one key from the
//                         console, as the PsTools fall back to
//   Prompt::ConsoleNotice "<title> License Agreement" and the -accepteula hint on
//                         stderr, then decline (Strings, Whois)
//
// The console prompt treats end of input (no console, a detached process) as a
// decline instead of asking forever (S-L42).
#pragma once

#include <windows.h>

#include <conio.h>
#include <cstdio>
#include <cwchar>

namespace rews::eula
{
    enum class Checks
    {
        SuiteAndApp,
        AppOnly
    };

    enum class Record
    {
        Always,
        WhenNew
    };

    enum class Prompt
    {
        MessageBox,
        ConsoleYesNo,
        ConsoleNotice
    };

    struct Descriptor
    {
        const wchar_t* appKey = L"";  // for example L"Software\\Sysinternals\\RamMap"
        const wchar_t* title = L"";   // MessageBox caption, or the tool name for the notice
        const wchar_t* body = L"";    // MessageBox text
        Checks checks = Checks::SuiteAndApp;
        REGSAM view = KEY_WOW64_64KEY;
        bool requireDword = false;
        Record record = Record::Always;
        Prompt prompt = Prompt::MessageBox;
    };

    inline constexpr wchar_t kSuiteKey[] = L"Software\\Sysinternals";
    inline constexpr wchar_t kValue[] = L"EulaAccepted";

    using WideKeyReader = wint_t(__cdecl*)();

    namespace detail
    {
        [[nodiscard]] inline bool FlagSet(HKEY root, const wchar_t* sub, const Descriptor& d)
        {
            HKEY key = nullptr;
            if (::RegOpenKeyExW(root, sub, 0, KEY_QUERY_VALUE | d.view, &key) != ERROR_SUCCESS)
            {
                return false;
            }
            DWORD data = 0;
            DWORD cb = sizeof(data);
            DWORD type = 0;
            const LSTATUS st = ::RegQueryValueExW(key, kValue, nullptr, &type, reinterpret_cast<LPBYTE>(&data), &cb);
            ::RegCloseKey(key);
            return st == ERROR_SUCCESS && data != 0 && (!d.requireDword || type == REG_DWORD);
        }

        [[nodiscard]] inline bool AskConsole(WideKeyReader readKey)
        {
            for (;;)
            {
                std::wprintf(L"Accept Eula (Y/N)?");
                std::fflush(stdout);
                const wint_t ch = readKey();
                if (ch == WEOF)
                {
                    std::wprintf(L"\n");
                    return false; // no console input to read, treat as declined
                }
                std::wprintf(L"%c\n", static_cast<wchar_t>(ch));
                if ((ch & ~0x20u) == L'Y')
                {
                    return true;
                }
                if ((ch & ~0x20u) == L'N')
                {
                    return false;
                }
            }
        }
    }

    [[nodiscard]] inline bool IsAccepted(const Descriptor& d)
    {
        if (d.checks == Checks::SuiteAndApp &&
            (detail::FlagSet(HKEY_LOCAL_MACHINE, kSuiteKey, d) || detail::FlagSet(HKEY_CURRENT_USER, kSuiteKey, d)))
        {
            return true;
        }
        return detail::FlagSet(HKEY_CURRENT_USER, d.appKey, d);
    }

    // Write HKCU\<appKey>\EulaAccepted = 1. Returns whether the write succeeded.
    [[nodiscard]] inline bool RecordAccepted(const Descriptor& d)
    {
        HKEY key = nullptr;
        if (::RegCreateKeyExW(HKEY_CURRENT_USER, d.appKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) !=
            ERROR_SUCCESS)
        {
            return false;
        }
        const DWORD one = 1;
        const LSTATUS st =
            ::RegSetValueExW(key, kValue, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&one), sizeof(one));
        ::RegCloseKey(key);
        return st == ERROR_SUCCESS;
    }

    // Returns true when the program may continue. acceptSwitch reflects
    // -accepteula or /accepteula on the command line. owner parents the message
    // box. readKey is the console key source, replaceable in tests.
    [[nodiscard]] inline bool EnsureAccepted(const Descriptor& d, HWND owner, bool acceptSwitch,
                                             WideKeyReader readKey = ::_getwch)
    {
        const bool already = IsAccepted(d);
        if (already || acceptSwitch)
        {
            if (d.record == Record::Always || !already)
            {
                static_cast<void>(RecordAccepted(d)); // the run goes ahead even if the write fails, as before
            }
            return true;
        }
        bool yes = false;
        switch (d.prompt)
        {
        case Prompt::MessageBox:
            yes = ::MessageBoxW(owner, d.body, d.title, MB_YESNO | MB_ICONINFORMATION) == IDYES;
            break;
        case Prompt::ConsoleYesNo:
            yes = detail::AskConsole(readKey);
            break;
        case Prompt::ConsoleNotice:
            std::fwprintf(stderr, L"%s License Agreement\n", d.title);
            std::fwprintf(stderr, L"This is the first run of this program. You must accept EULA to continue.\n");
            std::fwprintf(stderr, L"Use -accepteula to accept EULA.\n\n");
            return false;
        }
        if (yes)
        {
            static_cast<void>(RecordAccepted(d));
        }
        return yes;
    }
}
