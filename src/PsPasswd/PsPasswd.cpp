// PsPasswd -- changes the password of a local or domain account on the local or
// remote computers. Source-accurate C++20 console reconstruction of the
// Sysinternals pspasswd64.exe v1.25.
//
// Behaviour recovered with IDA (idalib) from pspasswd64.exe:
//   main                 sub_140004440
//   banner + EULA driver sub_140003420  (PrintBanner + EULA gate, run first)
//   OS version gate      sub_140003360  (VerifyVersionInfo, Windows XP or higher)
//   command-line parse   sub_140003EB0
//   usage                sub_140004200
//   per-computer worker  sub_140003D90  (connect, progress, change, report)
//   change the password  sub_140003AB0  (NetUserGetInfo/NetUserSetInfo level 1,
//                                       level 1003 here since 2026-11-22)
//   remote connect       sub_140003680  (WNetAddConnection2 to \\computer\IPC$)
//   clear console line    sub_140002F30
//
// The shared PsTools front end (banner, EULA gate, target iteration, alternate
// credentials, error reporting, local identity, hidden password prompt) lives in
// ../common/PsTools.h and is reused read-only.
//
// The original's core is a read-modify-write: it reads the account with
// NetUserGetInfo at level 1 (USER_INFO_1), overwrites only usri1_password, and
// writes the whole record back with NetUserSetInfo at level 1. That rewrites every
// other field it read, so a flag changed in between is lost, and it needs rights to
// write the whole record. The rebuild sets the password alone through level 1003
// (S-L47, a deliberate deviation recorded in analysis/PsPasswd.md). A domain account (one that
// carries a backslash) is resolved against a domain controller found with
// NetGetAnyDCName rather than a named computer. An omitted new password applies an
// empty password, matching the original's default of a pointer to an empty string.
//
// PsPasswd parses its own command line rather than the shared single-account
// parser, because its grammar carries two positional arguments, the account and an
// optional new password, plus a rule that a domain account cannot be combined with
// a computer or alternate credentials.

#include "../common/AnsiArgs.h"
#include "../common/PsTools.h"
#include "../common/Wipe.h"

#include <windows.h>
#include <lm.h>

#include <cctype>
#include <cstdio>
#include <cstring>
#include <string>

namespace
{
    // Banner fields. Name, version and description are the original's version-resource
    // values, so banner line one matches it. The last two slots carry the recreation
    // credit in place of the copyright and company lines.
    constexpr pstools::Banner kBanner{
        "PsPasswd",
        "1.25",
        "Local and remote password changer",
        "Independent source-accurate recreation of PsPasswd by Sysinternals, through reverse engineering and rewritten in modern C++20.",
        "Author: 0xntpower",
    };

    // The EULA app name is the version-resource InternalName. The registry key is
    // case-insensitive, so this matches HKCU\Software\Sysinternals\PsPasswd.
    constexpr char kApp[] = "PsPasswd";

    // The USER_INFO level that sets the password alone (USER_INFO_1003).
    constexpr DWORD kPasswordInfoLevel = 1003;

    void PrintUsage()
    {
        std::printf("PsPasswd changes passwords on a local or remote system.\n");
        std::printf("\n");
        std::printf("Usage for local accounts:\n"
                    "  pspasswd [\\\\[computer[,computer,[,...]]|@file] [-u Username [-p Password]]] <Account> [NewPassword]\n");
        std::printf("Usage for domain accounts:\n");
        std::printf("  pspasswd <Domain\\Account> [NewPassword]\n");
        std::printf("\n");
        std::printf("     computer    Computer or computers on which the local account exists. If\n");
        std::printf("                 you omit the computer name, the local computer is assumed.\n");
        std::printf("                 If you specify a wildcard (\\\\*), PsPasswd runs the\n");
        std::printf("                 command on all computers in the current domain or workgroup.\n");
        std::printf("     @file       PsPasswd will change the password on the computers listed\n");
        std::printf("                 in the file.\n");
        std::printf("     -u          Specifies optional user name for login to remote computer.\n");
        std::printf("     -p          Specifies optional password for user name. If you omit this\n"
                    "                 you will be prompted to enter a hidden password.\n");
        std::printf("     -nobanner   Do not display the startup banner and copyright message.\n");
        std::printf("     Domain      Specifies name of the domain of the target account.\n");
        std::printf("     Account     Specifies name of the account for password change.\n");
        std::printf("     NewPassword New password. If omitted a NULL password is applied.\n");
        std::printf("\n");
    }

    // Erase the current console line (mirrors sub_140002F30). Progress text is
    // written to stderr, so on a redirected stream this is a harmless carriage
    // return that leaves stdout untouched. One write per call (C-L8).
    void ClearLine()
    {
        CONSOLE_SCREEN_BUFFER_INFO info = {};
        const int width = ::GetConsoleScreenBufferInfo(::GetStdHandle(STD_OUTPUT_HANDLE), &info) ? info.dwSize.X : 0;
        std::fprintf(stderr, "\r%*s\r", width > 1 ? width - 1 : 0, "");
    }

    // The NetUser APIs are Unicode only, so the ANSI front-end strings are widened
    // at the boundary. CP_ACP matches the shared framework's other conversions.
    [[nodiscard]] std::wstring Widen(const char* s)
    {
        if (s == nullptr || s[0] == '\0')
        {
            return std::wstring();
        }
        const int n = ::MultiByteToWideChar(CP_ACP, 0, s, -1, nullptr, 0);
        if (n <= 0)
        {
            return std::wstring();
        }
        std::wstring w(static_cast<size_t>(n - 1), L'\0');
        ::MultiByteToWideChar(CP_ACP, 0, s, -1, w.data(), n);
        return w;
    }

    // The OS gate the original runs before any work: Windows XP (5.1) or higher.
    // Mirrors sub_140003360.
    [[nodiscard]] bool OsVersionAtLeastXp()
    {
        OSVERSIONINFOEXW info = {};
        info.dwOSVersionInfoSize = sizeof(info);
        info.dwMajorVersion = 5;
        info.dwMinorVersion = 1;
        info.wServicePackMajor = 0;
        info.wServicePackMinor = 0;
        DWORDLONG mask = 0;
        VER_SET_CONDITION(mask, VER_MAJORVERSION, VER_GREATER_EQUAL);
        VER_SET_CONDITION(mask, VER_MINORVERSION, VER_GREATER_EQUAL);
        VER_SET_CONDITION(mask, VER_SERVICEPACKMAJOR, VER_GREATER_EQUAL);
        VER_SET_CONDITION(mask, VER_SERVICEPACKMINOR, VER_GREATER_EQUAL);
        return ::VerifyVersionInfoW(&info,
                                    VER_MAJORVERSION | VER_MINORVERSION
                                        | VER_SERVICEPACKMAJOR | VER_SERVICEPACKMINOR,
                                    mask) != FALSE;
    }

    // Parsed command line. A single optional computer list, the account, an
    // optional new password, and the shared alternate-credential fields.
    struct Options
    {
        std::string computerList;   // \\computer (stripped), comma list, "@file", or "*"
        std::string account;        // the account, possibly "Domain\Account"
        std::string newPassword;    // the new password, empty when omitted
        std::string user;           // -u value
        std::string password;       // -p value (or prompted)
        bool computerSpecified = false;
        bool accountSpecified = false;
        bool haveUser = false;
        bool havePassword = false;
    };

    // Change the password of one account on one computer. Mirrors sub_140003AB0.
    // Returns a Windows or LANMAN status code, 0 on success.
    [[nodiscard]] DWORD ChangePassword(const char* computer, const char* account, const char* newPassword)
    {
        std::wstring wAccount = Widen(account);
        std::wstring wNewPassword = Widen(newPassword);
        const rews::WipeOnExit<std::wstring> wipeNew{wNewPassword};
        std::wstring server;
        const wchar_t* user = wAccount.c_str();

        wchar_t* backslash = std::wcschr(wAccount.data(), L'\\');
        if (backslash != nullptr)
        {
            *backslash = L'\0';
            const wchar_t* domain = wAccount.c_str();
            user = backslash + 1;
            LPBYTE dc = nullptr;
            const NET_API_STATUS st = ::NetGetAnyDCName(nullptr, domain, &dc);
            if (st != NERR_Success)
            {
                return st;
            }
            server = reinterpret_cast<const wchar_t*>(dc);
            ::NetApiBufferFree(dc);
        }
        else
        {
            server = L"\\\\";
            server += Widen(computer);
        }

        USER_INFO_1003 info = {};
        info.usri1003_password = wNewPassword.data();
        return ::NetUserSetInfo(server.c_str(), user, kPasswordInfoLevel, reinterpret_cast<LPBYTE>(&info), nullptr);
    }

    // Change the password on one computer and report the result. Mirrors
    // sub_140003D90. Returns true on success.
    //
    // With -u, a failed IPC$ connect ends this computer with the connect error.
    // The original (sub_140003D90) keeps the result in a register, ignores it and
    // changes the password as the caller (S-L15, a deliberate deviation). The
    // session is closed on every path, where the original skipped the disconnect
    // when the change failed (S-L2).
    [[nodiscard]] bool PerComputer(const char* computer, const Options& o)
    {
        bool connected = false;
        if (o.haveUser)
        {
            if (!pstools::RemoteConnect(computer, o.user.c_str(), o.password.c_str()))
            {
                const DWORD err = ::GetLastError();
                ClearLine();
                std::fprintf(stderr, "\rError changing password:\n");
                pstools::PrintSystemError(err);
                return false;
            }
            connected = true;
        }
        struct Disconnect
        {
            const char* computer;
            bool active;
            ~Disconnect()
            {
                if (active)
                {
                    pstools::RemoteDisconnect(computer);
                }
            }
        } const disconnect{computer, connected};

        ClearLine();
        if (std::strchr(o.account.c_str(), '\\') != nullptr)
        {
            std::fprintf(stderr, "\rChanging password for %s...", o.account.c_str());
        }
        else
        {
            std::fprintf(stderr, "\rChanging password for %s\\%s...", computer, o.account.c_str());
        }
        std::fflush(stderr);

        const DWORD status = ChangePassword(computer, o.account.c_str(), o.newPassword.c_str());
        if (status != NERR_Success)
        {
            ClearLine();
            std::fprintf(stderr, "\rError changing password:\n");
            pstools::PrintSystemError(status);
            return false;
        }

        ClearLine();
        std::printf("\rPassword successfully changed.\n\n");
        std::fflush(stdout);
        return true;
    }

    // Parse the PsPasswd command line. Mirrors sub_140003EB0. Returns false when the
    // caller should print usage and fail. -nobanner and -accepteula have already
    // been stripped by the banner and EULA driver.
    [[nodiscard]] bool ParseCommandLine(int argc, char** argv, Options& o)
    {
        for (int i = 1; i < argc; ++i)
        {
            char* a = argv[i];
            if (a[0] == '-' || a[0] == '/')
            {
                if (a[1] == '\0')
                {
                    continue;  // a bare '-' is ignored, as in the original
                }
                const char c = static_cast<char>(std::tolower(static_cast<unsigned char>(a[1])));
                if (c == 'u')
                {
                    if (i + 1 >= argc || o.haveUser)
                    {
                        return false;
                    }
                    o.user = argv[++i];
                    o.haveUser = true;
                }
                else if (c == 'p')
                {
                    if (i + 1 >= argc || o.havePassword)
                    {
                        return false;
                    }
                    o.password = argv[++i];
                    o.havePassword = true;
                }
                else
                {
                    return false;
                }
            }
            else if (a[0] == '@')
            {
                o.computerList = a;  // keep the '@' so ForEachComputer sees it
                o.computerSpecified = true;
            }
            else if (a[0] == '\\' && a[1] == '\\')
            {
                if (o.computerSpecified)
                {
                    return false;
                }
                o.computerList = a + 2;
                o.computerSpecified = true;
            }
            else
            {
                if (o.accountSpecified)
                {
                    return false;
                }
                o.account = a;
                o.accountSpecified = true;
                // The argument immediately after the account, if any, is the new
                // password, taken verbatim whatever its leading character.
                if (i + 1 < argc)
                {
                    o.newPassword = argv[++i];
                }
            }
        }

        const bool domainAccount =
            o.accountSpecified && o.account.find('\\') != std::string::npos;

        if (!o.accountSpecified
            || (o.haveUser && !o.computerSpecified)
            || (o.havePassword && !o.haveUser)
            || (domainAccount && (o.computerSpecified || o.haveUser)))
        {
            return false;
        }

        if (o.computerList.empty())
        {
            o.computerList = pstools::LocalComputerName();
        }
        return true;
    }
}

// A list target (@file, \\*, a comma list) as opposed to one computer. The
// original returns 1 for a failed list and the worker's -1 for one computer
// (F0b, IDA on sub_140002FB0 and main).
[[nodiscard]] static bool IsTargetList(const std::string& list)
{
    return (!list.empty() && list[0] == '@') || list == "*" || list.find(',') != std::string::npos;
}

// The tool body keeps the original's ANSI argv. wmain narrows it without best
// fit and refuses an argument the code page cannot hold (B-M5).
static int AnsiMain(int argc, char** argv)
{
    const bool noBanner = pstools::StripFlag(argc, argv, "-nobanner", "/nobanner");
    pstools::PrintBanner(kBanner, noBanner);

    const bool acceptFlag = pstools::StripFlag(argc, argv, "-accepteula", "/accepteula");
    if (!pstools::AcceptEula(kApp, acceptFlag))
    {
        std::fprintf(stderr, "Eula declined.\n\n");
        return 1;
    }

    if (!OsVersionAtLeastXp())
    {
        std::fprintf(stderr, "PsPasswd requires Windows XP or higher.\n\n");
        return -1;
    }

    Options o;
    const rews::WipeOnExit<std::string> wipePassword{o.password};
    const rews::WipeOnExit<std::string> wipeNewPassword{o.newPassword};
    if (!ParseCommandLine(argc, argv, o))
    {
        PrintUsage();
        return -1;
    }

    // -u without -p prompts for a hidden password, as the original does.
    if (o.haveUser && !o.havePassword)
    {
        o.password = pstools::PromptHiddenPassword();
        o.havePassword = true;
    }

    const bool ok = pstools::ForEachComputer(o.computerList, true,
        [&](const char* computer) { return PerComputer(computer, o); });
    if (ok)
    {
        return 0;
    }
    return IsTargetList(o.computerList) ? 1 : -1;
}

int wmain(int argc, wchar_t** argv)
{
    return rews::RunAnsiMain(argc, argv, AnsiMain);
}
