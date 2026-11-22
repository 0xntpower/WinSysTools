// PsGetSid helper-pipe client pieces: the GETSIDSV reply parser and the
// overlapped exchange (the client half of sub_1400059D0). Kept apart from
// PsGetSid.cpp so PsGetSidTests can compile them. See analysis/PsGetSid.md.
#pragma once

#include "../common/ByteReader.h"
#include "../common/UniqueHandle.h"

#include <windows.h>

#include <cstddef>
#include <optional>
#include <span>
#include <string>

namespace psgetsid
{
    // The 260-byte request and response exchanged with the GETSIDSV helper:
    // a status DWORD, then the SID text.
    constexpr DWORD kRemotePacket = 0x104;

    // How long the client waits for the helper to take the request and to
    // answer it. The original waits forever (C-L9).
    constexpr DWORD kRemoteTimeoutMs = 60000;

    struct SidReply
    {
        DWORD status = 0;
        std::string sid;
    };

    // Read the helper's answer. Only a whole packet counts (S-M24), and the SID
    // text ends at the first NUL or at the end of the packet, so an unterminated
    // reply never reads past the buffer.
    [[nodiscard]] inline std::optional<SidReply> ParseSidReply(std::span<const BYTE> reply)
    {
        if (reply.size() != kRemotePacket)
        {
            return std::nullopt;
        }
        const rews::ByteReader reader(reply.data(), reply.size());
        const auto status = reader.At<DWORD>(0);
        const auto text = reader.From(sizeof(DWORD));
        if (!status || !text)
        {
            return std::nullopt;
        }
        SidReply out;
        out.status = *status;
        for (const std::byte b : *text)
        {
            if (b == std::byte{0})
            {
                break;
            }
            out.sid.push_back(static_cast<char>(b));
        }
        return out;
    }

    // One read or write on the overlapped helper pipe, given at most timeoutMs.
    // On a timeout the I/O is cancelled and the last error is WAIT_TIMEOUT.
    [[nodiscard]] inline bool PipeTransfer(HANDLE pipe, bool write, void* data, DWORD size, DWORD timeoutMs, DWORD& moved)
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

    // Send the empty request and read the answer. A failed or short read leaves
    // the reason in the last error (ERROR_INVALID_DATA for a short reply).
    [[nodiscard]] inline std::optional<SidReply> ExchangeSid(HANDLE pipe, DWORD timeoutMs)
    {
        BYTE buffer[kRemotePacket] = {};
        DWORD moved = 0;
        if (!PipeTransfer(pipe, true, buffer, kRemotePacket, timeoutMs, moved) ||
            !PipeTransfer(pipe, false, buffer, kRemotePacket, timeoutMs, moved))
        {
            return std::nullopt;
        }
        auto reply = ParseSidReply(std::span<const BYTE>(buffer, moved));
        if (!reply)
        {
            ::SetLastError(ERROR_INVALID_DATA);
        }
        return reply;
    }
} // namespace psgetsid
