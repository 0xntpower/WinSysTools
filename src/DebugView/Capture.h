// Capture.h -- the Win32 user-mode debug capture, the path that needs no driver.
//
// It reproduces the DBWIN monitor protocol recovered from Dbgview64.exe
// (sub_140005710 and sub_14000A960): a 4 KB shared section named DBWIN_BUFFER
// holds the writer pid in the first four bytes followed by the ANSI message,
// and two auto-reset events coordinate the hand-off. The monitor signals
// DBWIN_BUFFER_READY to mark the buffer free, waits on DBWIN_DATA_READY which a
// process raises from inside OutputDebugStringA after copying its line, reads
// the record, then signals buffer-ready again. A permissive security
// descriptor, matching the original, lets writers of any integrity level reach
// the objects. Any process in the session can therefore write a record with
// any pid.
//
// Like the original, an existing DBWinMutex or DBWIN_BUFFER is opened rather
// than refused (sub_140005710 calls OpenMutexA first and never checks
// ERROR_ALREADY_EXISTS), so a second monitor in the session shares the objects.
//
// Lines reach the window in batches (2B.D-H1): the reader queues each line and
// posts one wake-up only when the queue goes from empty to non-empty, so a
// flood costs one message per batch instead of one heap copy and one message
// per line, and the window's queue quota is never reached.
#pragma once
#include <windows.h>
#include <sddl.h>
#include <cstring>
#include <memory>
#include <stop_token>
#include <string>
#include <system_error>
#include <thread>
#include <vector>
#include "DbgRow.h"
#include "../common/UniqueHandle.h"
#include "../common/WorkerPost.h"

#pragma comment(lib, "advapi32.lib")

class DbwinCapture
{
  public:
    DbwinCapture() = default;
    DbwinCapture(const DbwinCapture&) = delete;
    DbwinCapture& operator=(const DbwinCapture&) = delete;
    ~DbwinCapture()
    {
        stop();
    }

    [[nodiscard]] bool running() const noexcept
    {
        return thread_.joinable();
    }

    // Create the shared objects and start the reader thread. The window gets msg
    // (wParam and lParam zero) whenever new lines are waiting, and calls take()
    // to collect them.
    [[nodiscard]] bool start(HWND hwnd, UINT msg)
    {
        if (running())
        {
            return true;
        }

        PSECURITY_DESCRIPTOR raw = nullptr;
        SECURITY_ATTRIBUTES sa{};
        if (::ConvertStringSecurityDescriptorToSecurityDescriptorW(
                L"D:(A;;GRGWGX;;;WD)(A;;GA;;;SY)(A;;GA;;;BA)(A;;GRGWGX;;;AN)"
                L"(A;;GRGWGX;;;RC)(A;;GRGWGX;;;S-1-15-2-1)S:(ML;;NW;;;LW)",
                SDDL_REVISION_1, &raw, nullptr))
        {
            sa.nLength = sizeof(sa);
            sa.lpSecurityDescriptor = raw;
            sa.bInheritHandle = FALSE;
        }
        const rews::UniqueLocal sd(raw);
        const bool ok = createObjects(sd ? &sa : nullptr);
        if (!ok)
        {
            cleanup();
            return false;
        }

        stopEvent_.reset(::CreateEventW(nullptr, TRUE, FALSE, nullptr));
        if (!stopEvent_)
        {
            cleanup();
            return false;
        }

        batch_ = std::make_unique<rews::PostBatch<DbgRow>>(hwnd, msg);
        try
        {
            thread_ = std::jthread([this](std::stop_token token) { readerLoop(token); });
        }
        catch (const std::system_error&)
        {
            cleanup();
            return false;
        }
        return true;
    }

    // Stop the reader and wait for it, however long a writer flood keeps it busy,
    // so the buffer is never unmapped under it (S-L26).
    void stop()
    {
        if (thread_.joinable())
        {
            thread_.request_stop(); // the stop callback signals stopEvent_
            thread_.join();
        }
        cleanup();
    }

    // UI side: every line captured since the last call, in order.
    [[nodiscard]] std::vector<DbgRow> take()
    {
        return batch_ ? batch_->TakeAll() : std::vector<DbgRow>{};
    }

  private:
    [[nodiscard]] bool createObjects(SECURITY_ATTRIBUTES* psa)
    {
        // A named mutex marks the live monitor, exactly as the original. An
        // existing one is shared, as the original does.
        hMutex_.reset(::CreateMutexW(psa, FALSE, L"DBWinMutex"));

        hMap_.reset(::CreateFileMappingW(INVALID_HANDLE_VALUE, psa, PAGE_READWRITE, 0, kBufferSize, L"DBWIN_BUFFER"));
        if (!hMap_)
        {
            return false;
        }

        buffer_ = ::MapViewOfFile(hMap_.get(), FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, kBufferSize);
        if (!buffer_)
        {
            return false;
        }

        hDataReady_.reset(::CreateEventW(psa, FALSE, FALSE, L"DBWIN_DATA_READY"));
        hBufferReady_.reset(::CreateEventW(psa, FALSE, FALSE, L"DBWIN_BUFFER_READY"));
        return hDataReady_ && hBufferReady_;
    }

    void cleanup()
    {
        stopEvent_.reset();
        if (buffer_)
        {
            static_cast<void>(::UnmapViewOfFile(buffer_)); // nothing to recover at teardown
            buffer_ = nullptr;
        }
        hMap_.reset();
        hDataReady_.reset();
        hBufferReady_.reset();
        hMutex_.reset();
    }

    void readerLoop(const std::stop_token& token)
    {
        const HANDLE stopEvent = stopEvent_.get();
        const std::stop_callback wake(token, [stopEvent]() noexcept { ::SetEvent(stopEvent); });

        // Mark the buffer free so the first writer may proceed.
        ::SetEvent(hBufferReady_.get());

        // The stop event comes first, so a steady writer cannot starve it.
        const HANDLE waits[2] = {stopEvent, hDataReady_.get()};
        for (;;)
        {
            const DWORD r = ::WaitForMultipleObjects(2, waits, FALSE, INFINITE);
            if (r != WAIT_OBJECT_0 + 1)
            {
                break; // stop signalled or a wait failure
            }

            // Snapshot the record before releasing the buffer back to writers.
            const BYTE* p = static_cast<const BYTE*>(buffer_);
            DWORD pid = 0;
            std::memcpy(&pid, p, sizeof(pid));
            const char* ansi = reinterpret_cast<const char*>(p + sizeof(DWORD));
            const size_t len = ::strnlen(ansi, kBufferSize - sizeof(DWORD));
            const std::string msg(ansi, len);

            FILETIME ft{};
            ::GetSystemTimeAsFileTime(&ft);
            LARGE_INTEGER now{};
            ::QueryPerformanceCounter(&now);

            // Release the buffer right away so capture keeps up with the writer.
            ::SetEvent(hBufferReady_.get());

            emit(pid, msg, ft, now.QuadPart);
        }
    }

    // Split one record into display lines and queue each for the window. A
    // record without an internal newline becomes a single line, matching the
    // original's default (Force Carriage Returns) behaviour.
    void emit(DWORD pid, const std::string& msg, FILETIME ft, long long qpc)
    {
        size_t start = 0;
        const size_t n = msg.size();
        // Drop a single trailing CR or LF so a plain "line\n" yields one row.
        size_t end = n;
        while (end > start && (msg[end - 1] == '\n' || msg[end - 1] == '\r'))
        {
            --end;
        }

        if (end == start)
        {
            post(pid, std::wstring(), ft, qpc);
            return;
        }
        for (size_t i = start; i <= end; ++i)
        {
            if (i == end || msg[i] == '\n')
            {
                size_t segEnd = i;
                if (segEnd > start && msg[segEnd - 1] == '\r')
                {
                    --segEnd;
                }
                post(pid, widen(msg.substr(start, segEnd - start)), ft, qpc);
                start = i + 1;
            }
        }
    }

    void post(DWORD pid, std::wstring text, FILETIME ft, long long qpc)
    {
        DbgRow row;
        row.pid = pid;
        row.ft = ft;
        row.qpc = qpc;
        row.message = std::move(text);
        // A failed wake-up leaves the line queued, the next line retries it.
        static_cast<void>(batch_->Push(std::move(row)));
    }

    static std::wstring widen(const std::string& a)
    {
        if (a.empty())
        {
            return std::wstring();
        }
        const int n = ::MultiByteToWideChar(CP_ACP, 0, a.c_str(), static_cast<int>(a.size()), nullptr, 0);
        if (n <= 0)
        {
            return std::wstring();
        }
        std::wstring w(static_cast<size_t>(n), L'\0');
        ::MultiByteToWideChar(CP_ACP, 0, a.c_str(), static_cast<int>(a.size()), w.data(), n);
        return w;
    }

    static constexpr DWORD kBufferSize = 4096;

    rews::UniqueHandle hMap_;
    void* buffer_ = nullptr;
    rews::UniqueHandle hDataReady_;
    rews::UniqueHandle hBufferReady_;
    rews::UniqueHandle hMutex_;
    rews::UniqueHandle stopEvent_;
    std::unique_ptr<rews::PostBatch<DbgRow>> batch_;
    std::jthread thread_; // last, so it is joined before the handles above close
};
