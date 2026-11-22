// PsGetSidTests -- the GETSIDSV reply parser and the overlapped exchange from
// src\PsGetSid\SidPipe.h, against hostile replies and an in-process helper.
//
// The pipe tests talk to a server in this process on a pipe name unique to this
// run, never to \\.\pipe\getsidsv.
#include <windows.h>

#include <atomic>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "GuardedBuffer.h"
#include "check.h"
#include "common/PsTools.h"
#include "PsGetSid/SidPipe.h"

namespace
{
    using rews::test::UniqueHandle;

    [[nodiscard]] std::vector<BYTE> Packet(DWORD status, const char* text, bool terminate)
    {
        std::vector<BYTE> p(psgetsid::kRemotePacket, terminate ? 0 : 'A');
        std::memcpy(p.data(), &status, sizeof(status));
        if (text != nullptr)
        {
            std::memcpy(p.data() + sizeof(status), text, std::strlen(text) + (terminate ? 1 : 0));
        }
        return p;
    }

    void TestParse()
    {
        const auto good = Packet(0, "S-1-5-21-1-2-3", true);
        for (const size_t n : {size_t{0}, size_t{2}, size_t{4}, size_t{0x103}})
        {
            const rews::test::GuardedBuffer g(std::span<const unsigned char>(good.data(), n));
            CHECK(!psgetsid::ParseSidReply(std::span<const BYTE>(g.data(), g.size())));
        }
        const rews::test::GuardedBuffer g(good);
        const auto r = psgetsid::ParseSidReply(std::span<const BYTE>(g.data(), g.size()));
        CHECK(r && r->status == 0 && r->sid == "S-1-5-21-1-2-3");

        // S-M24: no terminator anywhere, flush against a no-access page. The text
        // stops at the end of the packet instead of reading past it.
        const auto open = Packet(0, nullptr, false);
        const rews::test::GuardedBuffer h(open);
        const auto u = psgetsid::ParseSidReply(std::span<const BYTE>(h.data(), h.size()));
        CHECK(u && u->sid.size() == psgetsid::kRemotePacket - sizeof(DWORD));

        const auto failed = Packet(ERROR_ACCESS_DENIED, "", true);
        const auto f = psgetsid::ParseSidReply(failed);
        CHECK(f && f->status == ERROR_ACCESS_DENIED && f->sid.empty());

        std::vector<BYTE> longer = good;
        longer.push_back(0);
        CHECK(!psgetsid::ParseSidReply(longer));
    }

    enum class ServerMode
    {
        Full,
        Unterminated,
        Short,
        Close,
        Hold,
    };

    struct FakeHelper
    {
        std::wstring path;
        UniqueHandle stop{::CreateEventW(nullptr, TRUE, FALSE, nullptr)};
        std::thread thread;

        explicit FakeHelper(ServerMode mode)
        {
            static std::atomic<int> serial{0};
            path = L"\\\\.\\pipe\\rews-psgetsidtests-" + std::to_wstring(::GetCurrentProcessId()) + L"-" +
                   std::to_wstring(++serial);
            HANDLE pipe = ::CreateNamedPipeW(path.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                             PIPE_TYPE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, 4096, 4096, 0,
                                             nullptr);
            thread = std::thread([this, pipe, mode]() {
                const UniqueHandle owned(pipe == INVALID_HANDLE_VALUE ? nullptr : pipe);
                if (!owned || (!::ConnectNamedPipe(pipe, nullptr) && ::GetLastError() != ERROR_PIPE_CONNECTED))
                {
                    return;
                }
                BYTE request[psgetsid::kRemotePacket] = {};
                DWORD got = 0;
                static_cast<void>(::ReadFile(pipe, request, sizeof(request), &got, nullptr));
                DWORD put = 0;
                if (mode == ServerMode::Full || mode == ServerMode::Unterminated)
                {
                    const auto answer = Packet(0, mode == ServerMode::Full ? "S-1-5-21-7-8-9" : nullptr,
                                               mode == ServerMode::Full);
                    static_cast<void>(
                        ::WriteFile(pipe, answer.data(), static_cast<DWORD>(answer.size()), &put, nullptr));
                    static_cast<void>(::FlushFileBuffers(pipe));
                }
                else if (mode == ServerMode::Short)
                {
                    const BYTE two[2] = {0, 0};
                    static_cast<void>(::WriteFile(pipe, two, sizeof(two), &put, nullptr));
                    static_cast<void>(::FlushFileBuffers(pipe));
                }
                else if (mode == ServerMode::Hold)
                {
                    static_cast<void>(::WaitForSingleObject(stop.get(), 60000));
                }
            });
        }

        ~FakeHelper()
        {
            ::SetEvent(stop.get());
            if (thread.joinable())
            {
                thread.join();
            }
        }

        FakeHelper(const FakeHelper&) = delete;
        FakeHelper& operator=(const FakeHelper&) = delete;
    };

    struct Result
    {
        std::optional<psgetsid::SidReply> reply;
        DWORD error = 0;
        ULONGLONG ms = 0;
    };

    [[nodiscard]] Result Run(ServerMode mode, DWORD timeoutMs)
    {
        Result r;
        FakeHelper helper(mode);
        const rews::UniqueFile pipe(::CreateFileW(helper.path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                                                  OPEN_EXISTING, pstools::kHelperPipeFlags | FILE_FLAG_OVERLAPPED,
                                                  nullptr));
        if (!pipe)
        {
            r.error = ::GetLastError();
            return r;
        }
        const ULONGLONG start = ::GetTickCount64();
        r.reply = psgetsid::ExchangeSid(pipe.get(), timeoutMs);
        r.error = r.reply ? 0 : ::GetLastError();
        r.ms = ::GetTickCount64() - start;
        return r;
    }

    void TestExchange()
    {
        const Result ok = Run(ServerMode::Full, 5000);
        CHECK(ok.reply && ok.reply->status == 0 && ok.reply->sid == "S-1-5-21-7-8-9");

        const Result open = Run(ServerMode::Unterminated, 5000);
        CHECK(open.reply && open.reply->sid.size() == psgetsid::kRemotePacket - sizeof(DWORD));

        const Result two = Run(ServerMode::Short, 5000);
        CHECK(!two.reply && two.error == ERROR_INVALID_DATA);

        const Result closed = Run(ServerMode::Close, 5000);
        CHECK(!closed.reply && (closed.error == ERROR_BROKEN_PIPE || closed.error == ERROR_PIPE_NOT_CONNECTED));

        const Result held = Run(ServerMode::Hold, 500);
        CHECK(!held.reply && held.error == WAIT_TIMEOUT);
        CHECK(held.ms >= 400 && held.ms < 5000);
    }
}

int main()
{
    TestParse();
    TestExchange();
    return rews::test::Report("PsGetSidTests");
}
