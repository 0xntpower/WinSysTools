// PipeServer.h -- the \\.\pipe\ADInsightPipe server the hook DLL reports to.
//
// One instance at a time with a reconnect loop, matching the original's single
// ADInsightPipe. The pipe is hardened (S-M2): every instance is created with
// FILE_FLAG_FIRST_PIPE_INSTANCE, so a process that created the name first makes
// the create fail instead of sharing the name, remote clients are refused, and
// the DACL grants access only to the token owner and SYSTEM. A failed create is
// reported to the window with kMsgError.
//
// Records reach the window in batches (I-L1): the reader queues each record and
// posts one kMsgRecord wake-up when the queue goes from empty to non-empty, and
// the window takes the whole batch with Take(). Every text field is terminated
// before it is queued (S-L1).
#pragma once

#include <windows.h>
#include <sddl.h>

#include <memory>
#include <stop_token>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#include "TraceProtocol.h"
#include "../common/UniqueHandle.h"
#include "../common/WorkerPost.h"

#pragma comment(lib, "advapi32.lib")

namespace adin
{
    inline constexpr wchar_t kPipeCreateError[] =
        L"Could not create the capture pipe \\\\.\\pipe\\ADInsightPipe. Another program may already be using it.";

    // The SDDL text of a protected DACL that grants full access to the current
    // token's default owner and to SYSTEM, and to nobody else. Empty when the
    // owner cannot be read.
    [[nodiscard]] inline std::wstring OwnerAndSystemSddl()
    {
        rews::UniqueHandle token;
        if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, token.put()))
        {
            return {};
        }
        DWORD len = 0;
        static_cast<void>(::GetTokenInformation(token.get(), TokenOwner, nullptr, 0, &len)); // sizing call
        if (len == 0)
        {
            return {};
        }
        std::vector<BYTE> buf(len);
        if (!::GetTokenInformation(token.get(), TokenOwner, buf.data(), len, &len))
        {
            return {};
        }
        LPWSTR raw = nullptr;
        if (!::ConvertSidToStringSidW(reinterpret_cast<const TOKEN_OWNER*>(buf.data())->Owner, &raw))
        {
            return {};
        }
        const rews::UniqueLocal text(raw);
        return std::wstring(L"D:P(A;;GA;;;") + raw + L")(A;;GA;;;SY)";
    }

    class PipeServer
    {
      public:
        PipeServer() = default;
        PipeServer(const PipeServer&) = delete;
        PipeServer& operator=(const PipeServer&) = delete;
        ~PipeServer()
        {
            Stop();
        }

        // Start the server thread. Records are announced to notify with kMsgRecord.
        [[nodiscard]] bool Start(HWND notify)
        {
            if (m_thread.joinable())
            {
                return true;
            }
            m_notify = notify;
            m_stop.reset(::CreateEventW(nullptr, TRUE, FALSE, nullptr));
            m_io.reset(::CreateEventW(nullptr, TRUE, FALSE, nullptr));
            if (!m_stop || !m_io)
            {
                return false;
            }
            m_batch = std::make_unique<rews::PostBatch<TraceRecord>>(notify, kMsgRecord);
            try
            {
                m_thread = std::jthread([this](std::stop_token token) { Run(token); });
            }
            catch (const std::system_error&)
            {
                return false;
            }
            return true;
        }

        // Stop the server and wait for its thread.
        void Stop()
        {
            if (m_thread.joinable())
            {
                m_thread.request_stop();
                m_thread.join();
            }
            m_stop.reset();
            m_io.reset();
        }

        [[nodiscard]] bool running() const noexcept
        {
            return m_thread.joinable();
        }

        // UI side: every record received since the last call.
        [[nodiscard]] std::vector<TraceRecord> Take()
        {
            return m_batch ? m_batch->TakeAll() : std::vector<TraceRecord>{};
        }

      private:
        void Run(const std::stop_token& token)
        {
            const HANDLE stop = m_stop.get();
            const std::stop_callback wake(token, [stop]() noexcept { ::SetEvent(stop); });

            const std::wstring sddl = OwnerAndSystemSddl();
            PSECURITY_DESCRIPTOR rawSd = nullptr;
            if (sddl.empty() ||
                !::ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &rawSd, nullptr))
            {
                ReportCreateFailure();
                return;
            }
            const rews::UniqueLocal sd(rawSd);
            SECURITY_ATTRIBUTES sa{sizeof(sa), rawSd, FALSE};

            for (;;)
            {
                const rews::UniqueFile pipe(::CreateNamedPipeW(
                    kPipeName, PIPE_ACCESS_INBOUND | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
                    PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, 0,
                    sizeof(TraceRecord) * 16, 0, &sa));
                if (!pipe)
                {
                    ReportCreateFailure();
                    return;
                }
                if (!WaitConnect(pipe.get()))
                {
                    return;
                }
                ReadLoop(pipe.get());
                static_cast<void>(::DisconnectNamedPipe(pipe.get()));
                if (::WaitForSingleObject(stop, 0) == WAIT_OBJECT_0)
                {
                    return;
                }
            }
        }

        void ReportCreateFailure()
        {
            static_cast<void>(::PostMessageW(m_notify, kMsgError, 0, reinterpret_cast<LPARAM>(kPipeCreateError)));
        }

        // Wait for a client, cancellable through the stop event. Returns false when
        // asked to stop or on a failure.
        [[nodiscard]] bool WaitConnect(HANDLE pipe)
        {
            OVERLAPPED ov = {};
            ov.hEvent = m_io.get();
            ::ResetEvent(m_io.get());
            const BOOL connected = ::ConnectNamedPipe(pipe, &ov);
            if (connected || ::GetLastError() == ERROR_PIPE_CONNECTED)
            {
                return true;
            }
            if (::GetLastError() != ERROR_IO_PENDING)
            {
                return false;
            }
            const HANDLE waits[2] = {m_stop.get(), m_io.get()};
            const DWORD w = ::WaitForMultipleObjects(2, waits, FALSE, INFINITE);
            if (w != WAIT_OBJECT_0 + 1)
            {
                static_cast<void>(::CancelIoEx(pipe, &ov));
                DWORD ignored = 0;
                static_cast<void>(::GetOverlappedResult(pipe, &ov, &ignored, TRUE)); // let the cancel finish
                return false;
            }
            return true;
        }

        void ReadLoop(HANDLE pipe)
        {
            for (;;)
            {
                TraceRecord rec = {};
                OVERLAPPED ov = {};
                ov.hEvent = m_io.get();
                ::ResetEvent(m_io.get());
                DWORD got = 0;
                const BOOL ok = ::ReadFile(pipe, &rec, sizeof(rec), &got, &ov);
                if (!ok && ::GetLastError() == ERROR_IO_PENDING)
                {
                    const HANDLE waits[2] = {m_stop.get(), m_io.get()};
                    const DWORD w = ::WaitForMultipleObjects(2, waits, FALSE, INFINITE);
                    if (w != WAIT_OBJECT_0 + 1)
                    {
                        static_cast<void>(::CancelIoEx(pipe, &ov));
                        DWORD ignored = 0;
                        static_cast<void>(::GetOverlappedResult(pipe, &ov, &ignored, TRUE));
                        return;
                    }
                    if (!::GetOverlappedResult(pipe, &ov, &got, FALSE))
                    {
                        return;
                    }
                }
                else if (!ok)
                {
                    return;
                }
                if (got == sizeof(rec) && rec.magic == kRecordMagic)
                {
                    TerminateFields(rec);
                    static_cast<void>(m_batch->Push(rec)); // a failed wake-up is retried by the next record
                }
            }
        }

        HWND m_notify = nullptr;
        rews::UniqueHandle m_stop;
        rews::UniqueHandle m_io;
        std::unique_ptr<rews::PostBatch<TraceRecord>> m_batch;
        std::jthread m_thread; // last, so it is joined before the handles above close
    };
} // namespace adin
