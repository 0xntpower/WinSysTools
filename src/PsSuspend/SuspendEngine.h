// PsSuspend local and remote engine: enable the privilege, resolve the ntdll
// suspend and resume calls, act on one process or every name match, and the
// PSSPNDSVC client protocol. Mirrors sub_1400045F0, sub_1400048D0, sub_140003180,
// and sub_1400052B0. See analysis/PsSuspend.md.
#pragma once

#include "CommandLine.h"
#include "../common/ByteReader.h"
#include "../common/UniqueHandle.h"

#include <tlhelp32.h>

#include <cstddef>
#include <optional>
#include <span>

namespace pssuspend
{
    // PROCESS_SUSPEND_RESUME, the only access the Nt suspend and resume calls need.
    constexpr DWORD kProcessSuspendResume = 0x0800;

    // Blank the current console line so a \r-prefixed message overwrites the
    // progress line cleanly. Mirrors sub_140003100. One write per call (C-L8).
    inline void ClearLine()
    {
        CONSOLE_SCREEN_BUFFER_INFO info = {};
        if (!::GetConsoleScreenBufferInfo(::GetStdHandle(STD_OUTPUT_HANDLE), &info))
        {
            return;
        }
        std::printf("\r%*s\r", info.dwSize.X > 1 ? info.dwSize.X - 1 : 0, "");
    }

    // Enable one privilege on the current process token. Mirrors sub_140003180.
    inline bool EnablePrivilege(const char* name)
    {
        rews::UniqueHandle token;
        if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, token.put()))
        {
            return false;
        }
        LUID luid = {};
        if (!::LookupPrivilegeValueA(nullptr, name, &luid))
        {
            return false;
        }
        TOKEN_PRIVILEGES tp = {};
        tp.PrivilegeCount = 1;
        tp.Privileges[0].Luid = luid;
        tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        return ::AdjustTokenPrivileges(token.get(), FALSE, &tp, sizeof(tp), nullptr, nullptr) != 0 &&
               ::GetLastError() == ERROR_SUCCESS;
    }

    using NtProcessFn = LONG(NTAPI*)(HANDLE);

    struct NtProc
    {
        NtProcessFn suspend = nullptr;
        NtProcessFn resume = nullptr;
    };

    [[nodiscard]] inline NtProc ResolveNtProc()
    {
        NtProc fns;
        const HMODULE ntdll = ::GetModuleHandleA("ntdll.dll");
        if (ntdll != nullptr)
        {
            fns.suspend =
                reinterpret_cast<NtProcessFn>(reinterpret_cast<void*>(::GetProcAddress(ntdll, "NtSuspendProcess")));
            fns.resume =
                reinterpret_cast<NtProcessFn>(reinterpret_cast<void*>(::GetProcAddress(ntdll, "NtResumeProcess")));
        }
        return fns;
    }

    // Open one process and apply the suspend or resume. Mirrors the modern branch
    // of sub_1400048D0. Returns 0 on success, otherwise a Windows error (from
    // OpenProcess) or the Nt status the call returned.
    [[nodiscard]] inline DWORD ActOnPid(const NtProc& fns, bool suspend, DWORD pid)
    {
        const rews::UniqueHandle h(::OpenProcess(kProcessSuspendResume, FALSE, pid));
        if (!h)
        {
            return ::GetLastError();
        }
        const NtProcessFn fn = suspend ? fns.suspend : fns.resume;
        const LONG status = (fn != nullptr) ? fn(h.get()) : -1;
        return static_cast<DWORD>(status);
    }

    // A process name matches when it equals the target up to a '.' or the end, so
    // "notepad" matches "notepad.exe". Mirrors the strnicmp plus '.'/'\0' test in
    // sub_1400045F0.
    [[nodiscard]] inline bool NameMatches(const char* image, const char* target)
    {
        const size_t n = std::strlen(target);
        if (::_strnicmp(image, target, n) != 0)
        {
            return false;
        }
        const char after = image[n];
        return after == '.' || after == '\0';
    }

    // Run the suspend or resume locally. Mirrors sub_1400045F0. Returns 0 on
    // success with the number of affected processes in count, otherwise the last
    // Windows error (ERROR_INVALID_PARAMETER when a name matched nothing).
    [[nodiscard]] inline DWORD LocalAct(const Options& o, int& count)
    {
        static_cast<void>(EnablePrivilege("SeDebugPrivilege")); // the original ignores the result too
        count = 0;
        const NtProc fns = ResolveNtProc();
        const bool suspend = !o.resume;

        if (!o.byName)
        {
            const DWORD err = ActOnPid(fns, suspend, static_cast<DWORD>(o.pid));
            if (err == 0)
            {
                count = 1;
                return 0;
            }
            return err;
        }

        const rews::UniqueFile snapshot(::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
        if (!snapshot)
        {
            return ::GetLastError();
        }
        DWORD last = kErrorInvalidParameter;
        PROCESSENTRY32W entry = {};
        entry.dwSize = sizeof(entry);
        if (::Process32FirstW(snapshot.get(), &entry))
        {
            do
            {
                char image[MAX_PATH] = {};
                ::WideCharToMultiByte(CP_ACP, 0, entry.szExeFile, -1, image, static_cast<int>(std::size(image)),
                                      nullptr, nullptr);
                if (NameMatches(image, o.name.c_str()))
                {
                    const DWORD err = ActOnPid(fns, suspend, entry.th32ProcessID);
                    if (err == 0)
                    {
                        ++count;
                    }
                    else
                    {
                        last = err;
                    }
                }
            } while (::Process32NextW(snapshot.get(), &entry));
        }
        return count > 0 ? 0 : last;
    }

    // The 276-byte request and response the client exchanges with the remote
    // PSSPNDSVC helper over its named pipe. Recovered from sub_1400052B0: the
    // suspend flag and a "by name" flag, then either the name or the PID, and on
    // the way back a status code and the affected-process count.
#pragma pack(push, 1)
    struct SuspendPacket
    {
        unsigned char suspend; // 0x000
        unsigned char byName;  // 0x001
        char name[262];        // 0x002
        DWORD pid;             // 0x108
        DWORD status;          // 0x10C
        DWORD count;           // 0x110
    };
#pragma pack(pop)
    static_assert(sizeof(SuspendPacket) == 0x114, "PSSPNDSVC packet must be 276 bytes");
    static_assert(offsetof(SuspendPacket, status) == 0x10C && offsetof(SuspendPacket, count) == 0x110);

    // What the helper sends back in the status and count fields.
    struct SuspendReply
    {
        DWORD status = 0;
        DWORD count = 0;
    };

    // Read the helper's answer. Only a whole packet counts, so a short reply can
    // never leave the request's zero status in place and pass for success (S-M24).
    [[nodiscard]] inline std::optional<SuspendReply> ParseSuspendReply(std::span<const BYTE> reply)
    {
        if (reply.size() != sizeof(SuspendPacket))
        {
            return std::nullopt;
        }
        const rews::ByteReader reader(reply.data(), reply.size());
        const auto status = reader.At<DWORD>(offsetof(SuspendPacket, status));
        const auto count = reader.At<DWORD>(offsetof(SuspendPacket, count));
        if (!status || !count)
        {
            return std::nullopt;
        }
        return SuspendReply{*status, *count};
    }

    inline void PrintRemoteError(const Options& o, const char* verbIng)
    {
        ClearLine();
        if (o.byName)
        {
            std::printf("\rError %s process(es) named %s on %s:\n", verbIng, o.name.c_str(), o.computer.c_str());
        }
        else
        {
            std::printf("\rError %s process %d on %s:\n", verbIng, o.pid, o.computer.c_str());
        }
    }

    // Reproduce the PsSuspend client half of the remote protocol. Mirrors
    // sub_1400052B0: connect to the service's \pipe\psspndsvc, send the request,
    // read the response, and print the same progress and error messages. Returns
    // true with the count set on success.
    //
    // ponytail: the original first deploys the bundled PSSPNDSVC.EXE to the remote
    // ADMIN$ and starts it through the SCM (sub_1400036F0) before talking to the
    // pipe, and tears it down afterward (sub_140003D40). That helper executable and
    // its service lifecycle are out of scope, so this reproduces the faithful
    // client protocol and the exact message and error paths that run when the
    // service is reached, or not reached, on the target.
    //
    // With -u, a failed IPC$ connect ends the run with the connect error. The
    // original ignores that failure (sub_140003F20) and carries on as the caller,
    // which acts on the target under the wrong account (S-L15, a deliberate
    // deviation).
    [[nodiscard]] inline bool RemoteAct(const Options& o, int& count)
    {
        const bool suspend = !o.resume;
        bool connected = false;
        if (o.haveUser)
        {
            if (!pstools::RemoteConnect(o.computer.c_str(), o.user.c_str(), o.password.c_str()))
            {
                const DWORD err = ::GetLastError();
                ClearLine();
                std::fprintf(stderr, "\rCouldn't access %s:\n", o.computer.c_str());
                pstools::PrintSystemError(err);
                std::printf("\n");
                return false;
            }
            connected = true;
        }

        // Every exit below closes the pipe first and then the IPC$ session.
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
        } const disconnect{o.computer.c_str(), connected};

        ClearLine();
        std::printf("\rConnecting with PsSuspend service on %s...", o.computer.c_str());

        char pipe[MAX_PATH] = {};
        std::snprintf(pipe, std::size(pipe), "\\\\%s\\pipe\\psspndsvc", o.computer.c_str());
        const rews::UniqueFile h(::CreateFileA(pipe, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                               pstools::kHelperPipeFlags, nullptr));
        if (!h)
        {
            const DWORD err = ::GetLastError();
            ClearLine();
            std::printf("\rError establishing communication with PsSuspend service on %s:\n", o.computer.c_str());
            pstools::PrintSystemError(err);
            std::printf("\n");
            return false;
        }

        ClearLine();
        std::printf("\r%s process %d on %s...", suspend ? "Suspending" : "Resuming", o.pid, o.computer.c_str());

        SuspendPacket packet = {};
        packet.suspend = suspend ? 1 : 0;
        packet.byName = o.byName ? 1 : 0;
        if (o.byName)
        {
            // The packet is zeroed, so this leaves the same bytes the original's
            // strncpy of 261 characters did.
            static_cast<void>(::strncpy_s(packet.name, o.name.c_str(), _TRUNCATE));
        }
        else
        {
            packet.pid = static_cast<DWORD>(o.pid);
        }

        bool ok = false;
        DWORD moved = 0;
        const bool wrote = ::WriteFile(h.get(), &packet, sizeof(packet), &moved, nullptr) != FALSE;
        const DWORD writeErr = wrote ? 0 : ::GetLastError();
        SuspendPacket answer = {};
        const bool read = wrote && ::ReadFile(h.get(), &answer, sizeof(answer), &moved, nullptr) != FALSE;
        const DWORD readErr = read ? 0 : ::GetLastError();
        // A short reply is a failure too (S-M24), reported as ERROR_INVALID_DATA.
        const std::optional<SuspendReply> reply =
            read ? ParseSuspendReply(std::span<const BYTE>(reinterpret_cast<const BYTE*>(&answer), moved))
                 : std::nullopt;
        if (!wrote)
        {
            ClearLine();
            std::printf("\rError communicating with PsSuspend service on %s:\n", o.computer.c_str());
            pstools::PrintSystemError(writeErr);
            std::printf("\n");
        }
        else if (!reply)
        {
            const DWORD err = read ? static_cast<DWORD>(ERROR_INVALID_DATA) : readErr;
            ClearLine();
            std::printf("\rError communicating with PsSuspend service on %s. The process may\n"
                        "not have been %s:\n",
                        o.computer.c_str(), suspend ? "suspended" : "resumed");
            pstools::PrintSystemError(err);
            std::printf("\n");
        }
        else if (reply->status != 0)
        {
            PrintRemoteError(o, suspend ? "suspending" : "resuming");
            if (reply->status == kErrorInvalidParameter)
            {
                if (o.byName)
                {
                    std::printf("Process %s does not exist on %s.\n", o.name.c_str(), o.computer.c_str());
                }
                else
                {
                    std::printf("Process %d does not exist on %s.\n", o.pid, o.computer.c_str());
                }
            }
            else
            {
                pstools::PrintSystemError(reply->status);
            }
            std::printf("\n");
        }
        else
        {
            count = static_cast<int>(reply->count);
            ok = true;
        }
        return ok;
    }
} // namespace pssuspend
