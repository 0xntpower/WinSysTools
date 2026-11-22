// PsTools.h -- the shared Sysinternals PsTools command-line framework.
//
// Recovered from PsGetsid64.exe (the first PsTools binary reconstructed) and
// factored so the rest of the PsTools suite reuses it. Every PsTools utility
// shares the same front end:
//
//   [\\computer[,computer[,...]] | @file] [-u user [-p password]] [tool args]
//   plus the -accepteula and -nobanner switches and the startup banner.
//
// This header owns only the generic mechanics. A tool supplies its own banner
// fields, its usage text, the SID or service specifics, and the per-computer
// worker callback. The parsing, banner, EULA gate, target iteration, alternate
// credentials, and error reporting all live here. The ANSI functions serve the
// tools with an ANSI main, and the wchar_t overloads (StripFlag,
// LocalComputerNameW, PromptHiddenPasswordW, RemoteConnect, RemoteDisconnect)
// serve PsService, which enters through wmain.
//
// Source map (PsGetsid64.exe):
//   ParseCommandLine     sub_140005770
//   ForEachComputer      sub_140003190
//   Banner printer       sub_140002C90 / sub_1400029E0
//   EULA check / accept  sub_140001CC0 / sub_140001C20 / sub_140002300
//   -accepteula strip    sub_140001B90 / sub_1400020E0
//   RemoteConnect        sub_1400040F0 (WNetAddConnection2A to \\computer\IPC$)
//   RemoteDisconnect     sub_1400041C0 (WNetCancelConnection2A)
//   PrintSystemError     sub_140003800 (FormatMessage, netmsg.dll for net codes)
//   LocalComputerName    sub_140001500 (GetComputerNameA)
//   PromptHiddenPassword sub_140001670 (_getch loop)
#pragma once

#include "UniqueHandle.h"
#include "Wipe.h"

#include <windows.h>
#include <lm.h>
#include <winnetwk.h>

#include <algorithm>
#include <conio.h>
#include <cstdio>
#include <cstring>
#include <functional>
#include <iterator>
#include <memory>
#include <share.h>
#include <string>
#include <vector>

namespace pstools
{
    // --- Banner ------------------------------------------------------------

    // Banner fields. Name, version and description are the original's
    // version-resource values, so banner line one matches it. The last two slots
    // carry the recreation credit in place of the copyright and company lines.
    struct Banner
    {
        const char* name = "";         // version-resource InternalName
        const char* version = "";      // FileVersion, without a leading 'v'
        const char* description = "";  // FileDescription
        const char* copyright = "";    // banner line two (the original's LegalCopyright)
        const char* company = "";      // banner line three (the original's CompanyName)
    };

    // The banner goes to stdout when stdout is a pipe, otherwise to stderr, so a
    // redirected-to-file run keeps stdout clean for the tool's own output. This
    // matches the original's stream selection (sub_140001E00 tests FILE_TYPE_PIPE).
    [[nodiscard]] inline bool StdoutIsPipe()
    {
        const HANDLE h = ::GetStdHandle(STD_OUTPUT_HANDLE);
        return ::GetFileType(h) == FILE_TYPE_PIPE;
    }

    inline void PrintBanner(const Banner& b, bool noBanner)
    {
        if (noBanner)
        {
            return;
        }
        std::FILE* const out = StdoutIsPipe() ? stdout : stderr;
        std::fprintf(out, "\n%s v%s - %s\n%s\n%s\n\n",
                     b.name, b.version, b.description, b.copyright, b.company);
        std::fflush(out);
    }

    // Remove the first argv entry that case-insensitively equals one of two
    // spellings (for example "-nobanner" / "/nobanner"), shifting the rest down.
    // Returns true when a match was removed. The original scans and shifts argv
    // in place for both -nobanner and -accepteula.
    inline bool StripFlag(int& argc, char** argv, const char* dashForm, const char* slashForm)
    {
        for (int i = 1; i < argc; ++i)
        {
            if (::_stricmp(argv[i], dashForm) == 0 || ::_stricmp(argv[i], slashForm) == 0)
            {
                for (int j = i; j < argc - 1; ++j)
                {
                    argv[j] = argv[j + 1];
                }
                --argc;
                return true;
            }
        }
        return false;
    }

    inline bool StripFlag(int& argc, wchar_t** argv, const wchar_t* dashForm, const wchar_t* slashForm)
    {
        for (int i = 1; i < argc; ++i)
        {
            if (::_wcsicmp(argv[i], dashForm) == 0 || ::_wcsicmp(argv[i], slashForm) == 0)
            {
                for (int j = i; j < argc - 1; ++j)
                {
                    argv[j] = argv[j + 1];
                }
                --argc;
                return true;
            }
        }
        return false;
    }

    // --- Console keys --------------------------------------------------------

    // The prompts read keys through these, so a test can feed keys or end of
    // input. _getch returns EOF and _getwch WEOF when the process has no console
    // input (a detached process, some service and task hosts).
    using KeyReader = int(__cdecl*)();
    using WideKeyReader = wint_t(__cdecl*)();

    [[nodiscard]] inline bool IsEndOfInput(int ch)
    {
        return ch == EOF || ch == 0xFFFF;
    }

    // --- EULA --------------------------------------------------------------

    inline constexpr char kSysinternalsKey[] = "Software\\Sysinternals";
    inline constexpr char kEulaValue[] = "EulaAccepted";

    namespace detail
    {
        // Read a nonzero DWORD "EulaAccepted" under root\sub (64-bit view).
        [[nodiscard]] inline bool EulaFlagSet(HKEY root, const std::string& sub)
        {
            HKEY key = nullptr;
            if (::RegOpenKeyExA(root, sub.c_str(), 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &key)
                != ERROR_SUCCESS)
            {
                return false;
            }
            DWORD data = 0;
            DWORD cb = sizeof(data);
            const LSTATUS st = ::RegQueryValueExA(key, kEulaValue, nullptr, nullptr,
                                                  reinterpret_cast<LPBYTE>(&data), &cb);
            ::RegCloseKey(key);
            return st == ERROR_SUCCESS && data != 0;
        }
    }

    // The EULA counts as accepted when the suite-wide flag is set under HKLM or
    // HKCU\Software\Sysinternals, or the per-tool flag under
    // HKCU\Software\Sysinternals\<app>. Mirrors sub_140001CC0.
    [[nodiscard]] inline bool IsEulaAccepted(const char* app)
    {
        if (detail::EulaFlagSet(HKEY_LOCAL_MACHINE, kSysinternalsKey)
            || detail::EulaFlagSet(HKEY_CURRENT_USER, kSysinternalsKey))
        {
            return true;
        }
        const std::string sub = std::string(kSysinternalsKey) + "\\" + app;
        return detail::EulaFlagSet(HKEY_CURRENT_USER, sub);
    }

    // Persist acceptance under HKCU\Software\Sysinternals\<app>\EulaAccepted = 1.
    inline void WriteEulaAccepted(const char* app)
    {
        const std::string sub = std::string(kSysinternalsKey) + "\\" + app;
        HKEY key = nullptr;
        if (::RegCreateKeyExA(HKEY_CURRENT_USER, sub.c_str(), 0, nullptr, 0,
                              KEY_SET_VALUE, nullptr, &key, nullptr) == ERROR_SUCCESS)
        {
            const DWORD one = 1;
            ::RegSetValueExA(key, kEulaValue, 0, REG_DWORD,
                             reinterpret_cast<const BYTE*>(&one), sizeof(one));
            ::RegCloseKey(key);
        }
    }

    // Gate the run on the EULA. Returns true to proceed. When -accepteula was
    // passed or the flag is already stored, it records acceptance and returns.
    // Otherwise it prompts once on the console (the headless Y/N path the
    // original falls back to on Nano and redirected hosts). End of console input
    // counts as a decline instead of repeating the prompt forever (S-L42).
    //
    // ponytail: the original also shows a RichEdit GUI dialog on interactive
    // desktops (sub_140002300). The console Y/N prompt is the faithful headless
    // path a console tool needs, so the GUI dialog is skipped by design.
    [[nodiscard]] inline bool AcceptEula(const char* app, bool acceptFlag, KeyReader readKey = ::_getch)
    {
        if (acceptFlag || IsEulaAccepted(app))
        {
            WriteEulaAccepted(app);
            return true;
        }
        for (;;)
        {
            std::printf("Accept Eula (Y/N)?");
            std::fflush(stdout);
            const int ch = readKey();
            if (IsEndOfInput(ch))
            {
                std::printf("\n");
                return false;
            }
            std::printf("%c\n", ch);
            if ((ch & ~0x20) == 'Y')
            {
                WriteEulaAccepted(app);
                return true;
            }
            if ((ch & ~0x20) == 'N')
            {
                return false;
            }
        }
    }

    // --- Error reporting ---------------------------------------------------

    // The LANMAN range the original sends to netmsg.dll: it tests
    // (code - 2100) <= 0x383 unsigned, so 2100 to 2999 (NERR_BASE to MAX_NERR).
    inline constexpr DWORD kNetErrLow = 2100;
    inline constexpr DWORD kNetErrHigh = 2100 + 0x383;

    // Print a Windows error code as text to stderr. Network errors resolve
    // against netmsg.dll. Mirrors sub_140003800, whose FormatMessage flags are
    // 0x1300 (0x1B00 with netmsg): ALLOCATE_BUFFER, FROM_SYSTEM, IGNORE_INSERTS and
    // FROM_HMODULE. IGNORE_INSERTS matters, a message with %1 and no arguments is
    // undefined behaviour without it (S-L18). netmsg.dll is loaded from System32
    // only, as a data file.
    inline void PrintSystemError(DWORD code)
    {
        rews::UniqueModule netmsg;
        DWORD flags = FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS;
        if (code >= kNetErrLow && code <= kNetErrHigh)
        {
            netmsg.reset(::LoadLibraryExA("netmsg.dll", nullptr,
                                          LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_SEARCH_SYSTEM32));
            if (netmsg)
            {
                flags |= FORMAT_MESSAGE_FROM_HMODULE;
            }
        }
        LPSTR buffer = nullptr;
        const DWORD n = ::FormatMessageA(flags, netmsg.get(), code, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
                                         reinterpret_cast<LPSTR>(&buffer), 0, nullptr);
        const rews::UniqueLocal owned{buffer};
        if (n != 0 && buffer != nullptr)
        {
            DWORD written = 0;
            ::WriteFile(::GetStdHandle(STD_ERROR_HANDLE), buffer, n, &written, nullptr);
        }
    }

    // --- Local identity ----------------------------------------------------

    [[nodiscard]] inline std::string LocalComputerName()
    {
        char name[MAX_COMPUTERNAME_LENGTH + 1] = {};
        DWORD cch = static_cast<DWORD>(std::size(name));
        if (!::GetComputerNameA(name, &cch))
        {
            return {};
        }
        return std::string(name, cch);
    }

    [[nodiscard]] inline std::wstring LocalComputerNameW()
    {
        wchar_t name[MAX_COMPUTERNAME_LENGTH + 1] = {};
        DWORD cch = static_cast<DWORD>(std::size(name));
        if (!::GetComputerNameW(name, &cch))
        {
            return {};
        }
        return std::wstring(name, cch);
    }

    // --- Hidden password prompt ----------------------------------------------

    // Longest password kept. Windows takes at most 256 characters
    // (CREDUI_MAX_PASSWORD_LENGTH). Keys typed past it are read and dropped.
    inline constexpr size_t kMaxPasswordChars = 256;

    // Read a password without echo until Enter. The buffer is reserved up front
    // so it never reallocates and leaves no freed partial copy behind (S-M22).
    // End of console input returns an empty password instead of growing the
    // string until memory runs out (S-L42).
    [[nodiscard]] inline std::string PromptHiddenPassword(KeyReader readKey = ::_getch)
    {
        std::printf("Password: ");
        std::fflush(stdout);
        std::string pw;
        pw.reserve(kMaxPasswordChars);
        for (int ch = readKey(); ch != '\r'; ch = readKey())
        {
            if (IsEndOfInput(ch))
            {
                rews::SecureWipe(pw);
                break;
            }
            if (pw.size() < kMaxPasswordChars)
            {
                pw.push_back(static_cast<char>(ch));
            }
        }
        std::printf("\n");
        return pw;
    }

    [[nodiscard]] inline std::wstring PromptHiddenPasswordW(WideKeyReader readKey = ::_getwch)
    {
        std::wprintf(L"Password: ");
        std::fflush(stdout);
        std::wstring pw;
        pw.reserve(kMaxPasswordChars);
        for (wint_t ch = readKey(); ch != L'\r'; ch = readKey())
        {
            if (ch == WEOF)
            {
                rews::SecureWipe(pw);
                break;
            }
            if (pw.size() < kMaxPasswordChars)
            {
                pw.push_back(static_cast<wchar_t>(ch));
            }
        }
        std::wprintf(L"\n");
        return pw;
    }

    // --- Helper service pipes ------------------------------------------------

    // CreateFile flags for the \\computer\pipe\<helper> clients in PsKill, PsSuspend,
    // PsShutdown and PsGetSid. The recreations never install those helpers, so any
    // process that creates the pipe first is the server. Identification level lets
    // that server learn who connected but never act as the caller, so a squatter
    // cannot steal an admin's token. A helper that tried to impersonate its caller
    // would now fail its access checks, which is the safe direction.
    inline constexpr DWORD kHelperPipeFlags = SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION;

    // --- Alternate credentials over the IPC$ share -------------------------

    namespace detail
    {
        // The computers this process opened a credentialed IPC$ session to. A
        // disconnect cancels only a session opened for that same name, so one
        // target can never close another's session or a session the user had
        // before the tool ran (1B-L5). Targets run one at a time, so no lock.
        inline std::vector<std::string> g_connected;
        inline std::vector<std::wstring> g_connectedW;
    }

    // Open an authenticated session to \\computer\IPC$ with the supplied
    // credentials. Mirrors sub_1400040F0.
    [[nodiscard]] inline bool RemoteConnect(const char* computer, const char* user, const char* password)
    {
        if (user == nullptr || user[0] == '\0')
        {
            return false;
        }
        std::string remote = std::string("\\\\") + computer + "\\IPC$";
        NETRESOURCEA nr = {};
        nr.dwType = RESOURCETYPE_ANY;
        nr.lpRemoteName = remote.data();
        const DWORD rc = ::WNetAddConnection2A(&nr, password, user, 0);
        if (rc == NO_ERROR)
        {
            detail::g_connected.emplace_back(computer);
            return true;
        }
        ::SetLastError(rc);
        return false;
    }

    [[nodiscard]] inline bool RemoteConnect(const wchar_t* computer, const wchar_t* user, const wchar_t* password)
    {
        if (user == nullptr || user[0] == L'\0')
        {
            return false;
        }
        std::wstring remote = std::wstring(L"\\\\") + computer + L"\\IPC$";
        NETRESOURCEW nr = {};
        nr.dwType = RESOURCETYPE_ANY;
        nr.lpRemoteName = remote.data();
        const DWORD rc = ::WNetAddConnection2W(&nr, password, user, 0);
        if (rc == NO_ERROR)
        {
            detail::g_connectedW.emplace_back(computer);
            return true;
        }
        ::SetLastError(rc);
        return false;
    }

    // Close the session RemoteConnect opened to computer. Does nothing when this
    // process opened none to that name. Mirrors sub_1400041C0.
    inline void RemoteDisconnect(const char* computer)
    {
        const auto it = std::find(detail::g_connected.begin(), detail::g_connected.end(), computer);
        if (it == detail::g_connected.end())
        {
            return;
        }
        detail::g_connected.erase(it);
        const std::string remote = std::string("\\\\") + computer + "\\IPC$";
        static_cast<void>(::WNetCancelConnection2A(remote.c_str(), 0, TRUE)); // the original ignores it too
    }

    inline void RemoteDisconnect(const wchar_t* computer)
    {
        const auto it = std::find(detail::g_connectedW.begin(), detail::g_connectedW.end(), computer);
        if (it == detail::g_connectedW.end())
        {
            return;
        }
        detail::g_connectedW.erase(it);
        const std::wstring remote = std::wstring(L"\\\\") + computer + L"\\IPC$";
        static_cast<void>(::WNetCancelConnection2W(remote.c_str(), 0, TRUE));
    }

    // --- Command line ------------------------------------------------------

    struct Targets
    {
        std::string computerList;       // \\computer, comma list, "@file", or "*"
        std::string account;            // trailing account name or SID string
        std::string user;               // -u value
        std::string password;           // -p value (or prompted), wiped on destruction
        bool computerSpecified = false;
        bool accountSpecified = false;
        bool haveUser = false;
        bool havePassword = false;

        Targets() = default;
        Targets(const Targets&) = default;
        Targets& operator=(const Targets&) = default;
        Targets(Targets&&) = default;
        Targets& operator=(Targets&&) = default;

        ~Targets()
        {
            rews::SecureWipe(password);
        }
    };

    // Parse the shared front-end arguments (after -nobanner and -accepteula have
    // been stripped). Returns false when the caller should print usage. Mirrors
    // sub_140005770: a leading '-' or '/' marks a switch, '@' names a response
    // file, '\\' prefixes a computer, anything else is the account/SID. -u needs
    // a computer target and -p needs -u.
    [[nodiscard]] inline bool ParseCommandLine(int argc, char** argv, Targets& t)
    {
        for (int i = 1; i < argc; ++i)
        {
            const char* a = argv[i];
            if (a[0] == '-' || a[0] == '/')
            {
                if (a[1] == '\0')
                {
                    continue;  // a bare '-' is ignored, as in the original
                }
                const char c = static_cast<char>(::tolower(static_cast<unsigned char>(a[1])));
                if (c == 'u')
                {
                    if (i + 1 >= argc || t.haveUser)
                    {
                        return false;
                    }
                    t.user = argv[++i];
                    t.haveUser = true;
                }
                else if (c == 'p')
                {
                    if (i + 1 >= argc || t.havePassword)
                    {
                        return false;
                    }
                    t.password = argv[++i];
                    t.havePassword = true;
                }
                else
                {
                    return false;
                }
            }
            else if (a[0] == '@')
            {
                t.computerList = a;  // keep the '@' so ForEachComputer sees it
                t.computerSpecified = true;
            }
            else if (a[0] == '\\' && a[1] == '\\')
            {
                if (t.computerSpecified)
                {
                    return false;
                }
                t.computerList = a + 2;
                t.computerSpecified = true;
            }
            else
            {
                if (t.accountSpecified)
                {
                    return false;
                }
                t.account = a;
                t.accountSpecified = true;
            }
        }

        if ((t.haveUser && !t.computerSpecified) || (t.havePassword && !t.haveUser))
        {
            return false;
        }
        if (t.computerList.empty())
        {
            t.computerList = LocalComputerName();
        }
        return true;
    }

    // --- Target iteration --------------------------------------------------

    using ComputerFn = std::function<bool(const char* computer)>;

    namespace detail
    {
        struct StdFileCloser
        {
            void operator()(std::FILE* f) const noexcept
            {
                std::fclose(f); // NOLINT(cppcoreguidelines-owning-memory): this deleter is the owner
            }
        };

        struct NetBufferFree
        {
            void operator()(void* p) const noexcept
            {
                ::NetApiBufferFree(p); // NOLINT(cppcoreguidelines-owning-memory): this deleter is the owner
            }
        };

        // Tracks the multi-target result: true only when at least one target ran
        // and every target that ran succeeded.
        class TargetFold
        {
          public:
            void Run(const char* computer, bool showHeaders, const ComputerFn& fn)
            {
                if (showHeaders)
                {
                    std::printf("\\\\%s:\n", computer);
                }
                ran_ = true;
                if (!fn(computer))
                {
                    ok_ = false;
                }
            }

            [[nodiscard]] bool Result() const noexcept
            {
                return ran_ && ok_;
            }

          private:
            bool ran_ = false;
            bool ok_ = true;
        };
    }

    // Run fn once per target named by the list. Mirrors sub_140003190:
    //   "@file"   -- one computer per non-empty line
    //   "*"       -- every server the domain enumerator returns
    //   "a,b,c"   -- a comma-separated list
    //   "host"    -- a single computer, called directly with no header
    // For the file, domain, and comma forms a "\\computer:" header is printed
    // before each when showHeaders is set.
    //
    // The return value is the exit-code input of every caller. IDA on PsGetsid64
    // (sub_140003190), PsInfo64 (sub_140003000) and pspasswd64 (sub_140002FB0)
    // shows the same function in all three: the callback returns 0 on success
    // and -1 on failure, the list forms start from 1 and drop to 0 when any
    // target succeeds, and main returns that value. So the original exits 0 when
    // any target succeeded and 1 when none did, when the @file cannot be opened,
    // when domain enumeration fails, or when there was no target at all.
    //
    // This returns true only when at least one target ran and all of them
    // succeeded:
    //   - unopenable @file, failed enumeration, no target: false. The original
    //     also reports failure there, so the tool no longer exits 0 having done
    //     nothing (S-L45). The callers map false to their own code (-1 or 1)
    //     where the original returns 1.
    //   - some targets failed: false, where the original exits 0 because one
    //     succeeded. Kept on purpose, a partial failure must not look like
    //     success to a script (1B-L4, lead decision, a deliberate deviation).
    //   - single target: fn's result, exactly as the original.
    // An @file line is read whole whatever its length. PsGetsid64 cut lines at
    // 259 characters and the wide originals at 519 into a 264-character buffer,
    // and no computer name is that long. The file is opened shared, as the
    // original's fopen does.
    //
    // ponytail: targets run one after another, as in the original (C-L11). An
    // unreachable host costs its full network timeout before the next starts.
    inline bool ForEachComputer(const std::string& list, bool showHeaders, const ComputerFn& fn)
    {
        if (!list.empty() && list[0] == '@')
        {
            const char* path = list.c_str() + 1;
            const std::unique_ptr<std::FILE, detail::StdFileCloser> f{::_fsopen(path, "r", _SH_DENYNO)};
            if (!f)
            {
                std::fprintf(stderr, "\rError opening %s:\n", path);
                PrintSystemError(::GetLastError());
                return false;
            }
            detail::TargetFold fold;
            std::string line;
            char chunk[260] = {};
            for (;;)
            {
                const bool more = std::fgets(chunk, static_cast<int>(std::size(chunk)), f.get()) != nullptr;
                if (more)
                {
                    const size_t n = std::strlen(chunk);
                    line.append(chunk, n);
                    if (n == std::size(chunk) - 1 && chunk[n - 1] != '\n')
                    {
                        continue;  // the line goes on past this chunk
                    }
                }
                const size_t newline = line.find('\n');
                if (newline != std::string::npos)
                {
                    line.resize(newline);
                }
                if (!line.empty())
                {
                    fold.Run(line.c_str(), showHeaders, fn);
                }
                line.clear();
                if (!more)
                {
                    break;
                }
            }
            return fold.Result();
        }

        if (list == "*")
        {
            std::fprintf(stderr, "Enumerating domain...\n");
            LPBYTE buffer = nullptr;
            DWORD read = 0;
            DWORD total = 0;
            DWORD resume = 0;
            const NET_API_STATUS st = ::NetServerEnum(nullptr, 101, &buffer, MAX_PREFERRED_LENGTH,
                                                      &read, &total, SV_TYPE_ALL, nullptr, &resume);
            const std::unique_ptr<void, detail::NetBufferFree> owned{buffer};
            if (st != NERR_Success && st != ERROR_MORE_DATA)
            {
                std::fprintf(stderr, "A system error has occurred: %lu\n", static_cast<unsigned long>(st));
                return false;
            }
            detail::TargetFold fold;
            const auto* info = reinterpret_cast<const SERVER_INFO_101*>(buffer);
            for (DWORD i = 0; info != nullptr && i < read; ++i)
            {
                char name[260] = {};
                ::WideCharToMultiByte(CP_ACP, 0, info[i].sv101_name, -1, name,
                                      static_cast<int>(std::size(name)), nullptr, nullptr);
                fold.Run(name, showHeaders, fn);
            }
            return fold.Result();
        }

        if (list.find(',') == std::string::npos)
        {
            return fn(list.c_str());
        }

        detail::TargetFold fold;
        size_t start = 0;
        for (;;)
        {
            const size_t comma = list.find(',', start);
            const std::string one = list.substr(start, comma == std::string::npos ? std::string::npos
                                                                                  : comma - start);
            if (!one.empty())
            {
                fold.Run(one.c_str(), showHeaders, fn);
            }
            if (comma == std::string::npos)
            {
                break;
            }
            start = comma + 1;
        }
        return fold.Result();
    }
}
