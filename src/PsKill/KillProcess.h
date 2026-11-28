// PsKill terminate logic: the single-PID kill (sub_140004A10), the local driver
// with its optional tree walk (sub_1400046A0), and the remote named-pipe client
// (sub_140004E00). See analysis/PsKill.md for the sub_ map.
#pragma once

#include "ProcessSnapshot.h"

#include <cstddef>
#include <cstdio>
#include <optional>
#include <span>

namespace pskill
{
    // OpenProcess rights the original requests: PROCESS_TERMINATE | SYNCHRONIZE.
    constexpr DWORD kKillAccess = PROCESS_TERMINATE | SYNCHRONIZE;

    // The original's sentinel for "the process was already signalled, so there
    // was nothing to terminate" (WaitForSingleObject returned other than
    // WAIT_TIMEOUT). Code 758 is reported through the usual error path.
    constexpr DWORD kAlreadyExited = 758;

    // The named-pipe request and response packet is a fixed 0x118 bytes.
    constexpr DWORD kRemotePacketSize = 0x118;

    // How long the client waits for the helper to take the request and to
    // answer it. The original waits forever (C-L9).
    constexpr DWORD kRemoteTimeoutMs = 60000;

    // The 0x118-byte request and response exchanged with the PSKLLSVC service.
    // The request sets isName, then either name or pid, plus the tree flag. The
    // service fills status and count on the way back.
#pragma pack(push, 1)
    struct RemotePacket
    {
        BYTE isName = 0;       // 0x000
        char name[263] = {};   // 0x001
        DWORD pid = 0;         // 0x108
        BYTE tree = 0;         // 0x10C
        BYTE reserved[3] = {}; // 0x10D
        DWORD status = 0;      // 0x110
        DWORD count = 0;       // 0x114
    };
#pragma pack(pop)

    static_assert(sizeof(RemotePacket) == kRemotePacketSize);
    static_assert(offsetof(RemotePacket, pid) == 0x108);
    static_assert(offsetof(RemotePacket, status) == 0x110);
    static_assert(offsetof(RemotePacket, count) == 0x114);

    // Terminate one process by PID. Mirrors sub_140004A10: open with terminate and
    // synchronize rights, confirm the process has not already signalled, then
    // terminate with exit code 1. Returns 0 on success, otherwise the error code.
    //
    // A PID taken from the snapshot comes with the creation time the snapshot saw.
    // The handle is then checked against it before the kill, so a PID the system
    // reused for a new process since the snapshot is reported as gone (code 87)
    // instead of killed (S-L35).
    [[nodiscard]] inline DWORD KillProcessById(DWORD pid, std::optional<long long> createTime = std::nullopt)
    {
        const DWORD access = createTime ? kKillAccess | PROCESS_QUERY_LIMITED_INFORMATION : kKillAccess;
        const rews::UniqueHandle process(::OpenProcess(access, FALSE, pid));
        if (!process)
        {
            return ::GetLastError();
        }
        if (createTime)
        {
            FILETIME created = {};
            FILETIME exited = {};
            FILETIME kernel = {};
            FILETIME user = {};
            if (!::GetProcessTimes(process.get(), &created, &exited, &kernel, &user))
            {
                return ::GetLastError();
            }
            const long long started =
                static_cast<long long>((static_cast<ULONGLONG>(created.dwHighDateTime) << 32) | created.dwLowDateTime);
            if (started != *createTime)
            {
                return ERROR_INVALID_PARAMETER;
            }
        }
        if (::WaitForSingleObject(process.get(), 0) != WAIT_TIMEOUT)
        {
            return kAlreadyExited;
        }
        if (!::TerminateProcess(process.get(), 1))
        {
            return ::GetLastError();
        }
        return 0;
    }

    // Drive the local kill. Mirrors sub_1400046A0: enable SeDebugPrivilege, then
    // terminate the target (and, with tree set, its descendants), counting the
    // processes actually killed. Returns 0 on any success, otherwise the last
    // error, or 87 (ERROR_INVALID_PARAMETER) when nothing matched.
    //
    // ponytail: the original re-snapshots in a loop to catch children spawned
    // mid-kill. This takes a single snapshot and computes the full tree up front,
    // which is correct for the ordinary case and skips the race rescan.
    [[nodiscard]] inline DWORD KillLocal(const char* name, DWORD pid, bool tree, DWORD& count)
    {
        static_cast<void>(EnablePrivilege("SeDebugPrivilege")); // the original ignores the result too
        count = 0;

        if (name == nullptr && !tree)
        {
            const DWORD err = KillProcessById(pid);
            if (err == 0)
            {
                count = 1;
            }
            return err;
        }

        const std::vector<ProcessRecord> procs = SnapshotProcesses();
        if (procs.empty())
        {
            return ERROR_ACCESS_DENIED;
        }

        KillSet targets;
        if (name != nullptr)
        {
            for (const auto& p : procs)
            {
                if (NameMatches(p.name, name))
                {
                    if (tree)
                    {
                        CollectTree(procs, p.pid, p.createTime, targets);
                    }
                    else
                    {
                        targets.emplace(p.pid, p.createTime);
                    }
                }
            }
        }
        else
        {
            const ProcessRecord* root = FindByPid(procs, pid);
            const long long rootTime = root != nullptr ? root->createTime : 0;
            CollectTree(procs, pid, rootTime, targets);
        }

        DWORD lastError = ERROR_INVALID_PARAMETER;
        for (const auto& [target, created] : targets)
        {
            const DWORD err = KillProcessById(target, created);
            if (err == 0)
            {
                ++count;
            }
            else
            {
                lastError = err;
            }
        }
        return count != 0 ? 0 : lastError;
    }

    // What the helper sends back in the status and count fields.
    struct RemoteReply
    {
        DWORD status = 0;
        DWORD count = 0;
    };

    // Read the helper's answer. Only a whole packet counts, so a short reply can
    // never leave the request's zero status in place and pass for success (S-M24).
    [[nodiscard]] inline std::optional<RemoteReply> ParseRemoteReply(std::span<const BYTE> reply)
    {
        if (reply.size() != kRemotePacketSize)
        {
            return std::nullopt;
        }
        const rews::ByteReader reader(reply.data(), reply.size());
        const auto status = reader.At<DWORD>(offsetof(RemotePacket, status));
        const auto count = reader.At<DWORD>(offsetof(RemotePacket, count));
        if (!status || !count)
        {
            return std::nullopt;
        }
        return RemoteReply{*status, *count};
    }

    // One read or write on the overlapped helper pipe, given at most timeoutMs.
    // On a timeout the I/O is cancelled and the last error is WAIT_TIMEOUT.
    [[nodiscard]] inline bool PipeTransfer(HANDLE pipe, bool write, void* data, DWORD size, DWORD timeoutMs,
                                           DWORD& moved)
    {
        moved = 0;
        const rews::UniqueHandle done(::CreateEventW(nullptr, TRUE, FALSE, nullptr));
        if (!done)
        {
            return false;
        }
        OVERLAPPED ov = {};
        ov.hEvent = done.get();
        const BOOL started =
            write ? ::WriteFile(pipe, data, size, nullptr, &ov) : ::ReadFile(pipe, data, size, nullptr, &ov);
        if (!started && ::GetLastError() != ERROR_IO_PENDING)
        {
            return false;
        }
        if (::WaitForSingleObject(done.get(), timeoutMs) != WAIT_OBJECT_0)
        {
            static_cast<void>(::CancelIoEx(pipe, &ov));
            static_cast<void>(::GetOverlappedResult(pipe, &ov, &moved, TRUE));
            moved = 0;
            ::SetLastError(WAIT_TIMEOUT);
            return false;
        }
        return ::GetOverlappedResult(pipe, &ov, &moved, FALSE) != FALSE;
    }

    enum class Exchange
    {
        Ok,
        WriteFailed,
        ReadFailed,
    };

    // Send the request and read the answer. A failed or short read leaves the
    // reason in the last error (ERROR_INVALID_DATA for a short reply).
    [[nodiscard]] inline Exchange ExchangePacket(HANDLE pipe, RemotePacket request, DWORD timeoutMs, RemoteReply& reply)
    {
        DWORD moved = 0;
        if (!PipeTransfer(pipe, true, &request, kRemotePacketSize, timeoutMs, moved))
        {
            return Exchange::WriteFailed;
        }
        RemotePacket answer;
        if (!PipeTransfer(pipe, false, &answer, kRemotePacketSize, timeoutMs, moved))
        {
            return Exchange::ReadFailed;
        }
        const auto parsed = ParseRemoteReply(std::span<const BYTE>(reinterpret_cast<const BYTE*>(&answer), moved));
        if (!parsed)
        {
            ::SetLastError(ERROR_INVALID_DATA);
            return Exchange::ReadFailed;
        }
        reply = *parsed;
        return Exchange::Ok;
    }

    // Terminate on a remote computer through the PSKLLSVC named-pipe service.
    // Mirrors the client half of sub_140004E00. Returns true on success and fills
    // count with the number of processes the service reported killed.
    //
    // With -u, a failed IPC$ connect ends the run with the connect error. The
    // original ignores that failure and carries on as the caller, which acts on
    // the target under the wrong account (S-L15, a deliberate deviation).
    //
    // ponytail: the original deploys a bundled PSKLLSVC.EXE to the target ADMIN$
    // and drives it through the SCM. That helper is out of scope, so this
    // reproduces the faithful client protocol only and leaves the auto-deploy
    // unreproduced. See analysis/PsKill.md. Validated locally only.
    [[nodiscard]] inline bool KillRemote(const char* computer, const char* name, DWORD pid, bool tree,
                                         const pstools::Targets& creds, DWORD& count,
                                         DWORD timeoutMs = kRemoteTimeoutMs)
    {
        bool connected = false;
        if (creds.haveUser)
        {
            if (!pstools::RemoteConnect(computer, creds.user.c_str(), creds.password.c_str()))
            {
                const DWORD err = ::GetLastError();
                ClearLine();
                std::fprintf(stderr, "\rCouldn't access %s:\n", computer);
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
        } const disconnect{computer, connected};

        std::printf("\rConnecting with pskill service on %s...", computer);

        char pipe[MAX_PATH] = {};
        std::snprintf(pipe, std::size(pipe), "\\\\%s\\pipe\\pskllsvc", computer);
        const rews::UniqueFile h(::CreateFileA(pipe, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                               pstools::kHelperPipeFlags | FILE_FLAG_OVERLAPPED, nullptr));
        if (!h)
        {
            ClearLine();
            std::printf("\rError establishing communication with pskill service on %s:\n", computer);
            pstools::PrintSystemError(::GetLastError());
            std::printf("\n");
            return false;
        }

        RemotePacket packet;
        if (name != nullptr)
        {
            packet.isName = 1;
            std::snprintf(packet.name, std::size(packet.name), "%s", name);
        }
        else
        {
            packet.isName = 0;
            packet.pid = pid;
        }
        packet.tree = tree ? 1 : 0;

        std::printf("\rKilling process%s %d on %s...", tree ? " tree" : "", static_cast<int>(pid), computer);

        RemoteReply reply;
        const Exchange step = ExchangePacket(h.get(), packet, timeoutMs, reply);
        if (step != Exchange::Ok)
        {
            ClearLine();
            if (step == Exchange::WriteFailed)
            {
                std::printf("\rError communicating with pskill service on %s:\n", computer);
            }
            else
            {
                std::printf("\rError communicating with pskill service on %s. The process may\n"
                            "not have been killed:\n",
                            computer);
            }
            pstools::PrintSystemError(::GetLastError());
            std::printf("\n");
            return false;
        }

        if (reply.status != 0)
        {
            ClearLine();
            if (name != nullptr)
            {
                std::printf("\rError killing process(es) named %s on %s:\n", name, computer);
            }
            else
            {
                std::printf("\rError killing process %d on %s:\n", static_cast<int>(pid), computer);
            }
            if (reply.status == ERROR_INVALID_PARAMETER)
            {
                if (name != nullptr)
                {
                    std::printf("Process %s does not exist on %s.\n", name, computer);
                }
                else
                {
                    std::printf("Process %d does not exist on %s.\n", static_cast<int>(pid), computer);
                }
            }
            else
            {
                pstools::PrintSystemError(reply.status);
            }
            std::printf("\n");
            return false;
        }

        count = reply.count;
        return true;
    }
} // namespace pskill
