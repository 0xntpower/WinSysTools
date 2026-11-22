// PsShutdownTests -- the PsShutdown parser, reason folding, reply parser, helper
// pipe exchange and the BuildReasonArray structure, compiled from the shipped
// headers.
//
// Nothing here shuts down, reboots, locks, logs off or suspends anything. The
// test never calls Worker, ServiceClient or the immediate actions. The pipe tests
// talk to an in-process server on a pipe name unique to this run, never to
// \\.\pipe\psshutdownsvc. BuildReasonArray only reads the shutdown reasons.
#include <windows.h>
#include <reason.h>

#include <atomic>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "GuardedBuffer.h"
#include "check.h"
// ServiceClient.h and not ShutdownActions.h, so the immediate actions are not
// even compiled into the test.
#include "PsShutdown/ServiceClient.h"
#include "PsShutdown/Usage.h"

namespace
{
    using rews::test::UniqueHandle;

    // F0a-1: BuildReasonArray writes nothing past ReasonList, on x86 or x64.
    void TestReasonArray()
    {
        const HMODULE user32 = ::LoadLibraryExW(L"user32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        CHECK(user32 != nullptr);
        const auto build = reinterpret_cast<psshutdown::BuildReasonArrayFn>(
            reinterpret_cast<void*>(::GetProcAddress(user32, "BuildReasonArray")));
        if (build == nullptr)
        {
            NOTE("BuildReasonArray is not exported here, skipped");
            return;
        }
        constexpr size_t kProbe = 256;
        constexpr unsigned char kFill = 0xCC;
        for (int pass = 0; pass < 2; ++pass)
        {
            std::vector<unsigned char> probe(kProbe, kFill);
            const BOOL ok = build(reinterpret_cast<psshutdown::ReasonList*>(probe.data()), pass, pass);
            size_t last = 0;
            for (size_t i = 0; i < probe.size(); ++i)
            {
                if (probe[i] != kFill)
                {
                    last = i + 1;
                }
            }
            NOTE("BuildReasonArray(%d, %d) returned %d and wrote up to byte %zu, ReasonList is %zu bytes", pass, pass,
                 ok, last, sizeof(psshutdown::ReasonList));
            CHECK(last <= sizeof(psshutdown::ReasonList));
            psshutdown::ReasonList list;
            std::memcpy(&list, probe.data(), sizeof(list));
            if (ok)
            {
                CHECK(list.capacity >= list.count);
            }
        }
    }

    [[nodiscard]] bool ParseArgs(std::vector<const char*> args, psshutdown::Options& o)
    {
        std::vector<std::string> store;
        store.emplace_back("psshutdown");
        for (const char* a : args)
        {
            store.emplace_back(a);
        }
        std::vector<char*> argv;
        for (auto& s : store)
        {
            argv.push_back(s.data());
        }
        argv.push_back(nullptr);
        return psshutdown::Parse(static_cast<int>(store.size()), argv.data(), o);
    }

    void TestParse()
    {
        // Every case the regress lane runs against the original is a usage case.
        for (const auto& bad : std::vector<std::vector<const char*>>{
                 {}, {"-?"}, {"-z"}, {"-r", "-s"}, {"-l", "-t", "10"}, {"-e", "x:1:1", "-r"}, {"-e", "u:1:1", "-l"},
                 {"-r", "-t"}, {"-r", "\\\\a", "\\\\b"}, {"-r", "foo"}, {"-r", "\\a"}, {"-m"}, {"-u", "x", "-u", "y"}})
        {
            psshutdown::Options o;
            CHECK(!ParseArgs(bad, o));
        }

        psshutdown::Options r;
        CHECK(ParseArgs({"-r", "-t", "30", "\\\\host"}, r));
        CHECK(r.flags == psshutdown::kReboot && r.countdown == 30 && r.computer == "host" && r.haveComputer);

        psshutdown::Options def;
        CHECK(ParseArgs({"-f"}, def));
        CHECK(def.flags == (psshutdown::kPoweroff | psshutdown::kForce) && def.countdown == 20);

        psshutdown::Options lock;
        CHECK(ParseArgs({"-l"}, lock));
        CHECK(lock.flags == psshutdown::kLock && lock.countdown == 0);

        psshutdown::Options file;
        CHECK(ParseArgs({"-s", "@list.txt", "-u", "user", "-p", "pw"}, file));
        CHECK(file.computer == "@list.txt" && file.user == "user" && file.password == "pw");

        // -n and -v accept an empty value, as the original's == 0 test does.
        psshutdown::Options empty;
        CHECK(ParseArgs({"-r", "-n", ""}, empty));
        CHECK(empty.connectTimeout == -1);
        psshutdown::Options nonnum;
        CHECK(!ParseArgs({"-r", "-v", "abc"}, nonnum));

        // -e folds into the SHTDN_REASON layout (major in bits 16 to 23, minor in
        // 0 to 15, planned in bit 31) plus the 0x04000000 bias the original adds.
        psshutdown::Options e1;
        CHECK(ParseArgs({"-r", "-e", "p:2:18"}, e1));
        CHECK(e1.reason == (SHTDN_REASON_FLAG_PLANNED | SHTDN_REASON_MAJOR_OPERATINGSYSTEM |
                            SHTDN_REASON_MINOR_SECURITYFIX | 0x04000000u));
        psshutdown::Options e2;
        CHECK(ParseArgs({"-r", "-e", "u:4:5"}, e2));
        CHECK(e2.reason == (SHTDN_REASON_MAJOR_APPLICATION | SHTDN_REASON_MINOR_HUNG | 0x04000000u));

        CHECK(psshutdown::Upper("abc\\Def") == "ABC\\DEF");
        CHECK(psshutdown::Upper("").empty());
    }

    void TestReply()
    {
        psshutdown::ShutdownPacket full = {};
        full.status = 5;
        full.countdown = 3725;
        const auto* bytes = reinterpret_cast<const unsigned char*>(&full);
        for (const size_t n : {size_t{0}, size_t{2}, size_t{4}, size_t{0x110}, size_t{0x21C}, size_t{0x21F}})
        {
            const rews::test::GuardedBuffer g(std::span<const unsigned char>(bytes, n));
            CHECK(!psshutdown::ParseShutdownReply(std::span<const BYTE>(g.data(), g.size())));
        }
        const rews::test::GuardedBuffer g(std::span<const unsigned char>(bytes, sizeof(full)));
        const auto r = psshutdown::ParseShutdownReply(std::span<const BYTE>(g.data(), g.size()));
        CHECK(r && r->status == 5 && r->countdown == 3725);
    }

    enum class ServerMode
    {
        Full,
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
            path = L"\\\\.\\pipe\\rews-psshutdowntests-" + std::to_wstring(::GetCurrentProcessId()) + L"-" +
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
                psshutdown::ShutdownPacket request = {};
                DWORD got = 0;
                static_cast<void>(::ReadFile(pipe, &request, sizeof(request), &got, nullptr));
                DWORD put = 0;
                if (mode == ServerMode::Full)
                {
                    request.status = 0;
                    request.countdown = 90;
                    static_cast<void>(::WriteFile(pipe, &request, sizeof(request), &put, nullptr));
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
        psshutdown::Exchange step = psshutdown::Exchange::WriteFailed;
        DWORD error = 0;
        psshutdown::ShutdownReply reply;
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
        psshutdown::ShutdownPacket request = {};
        request.flags = psshutdown::kReboot;
        request.countdown = 90;
        const ULONGLONG start = ::GetTickCount64();
        r.step = psshutdown::ExchangePacket(pipe.get(), request, timeoutMs, r.reply);
        r.error = r.step == psshutdown::Exchange::Ok ? 0 : ::GetLastError();
        r.ms = ::GetTickCount64() - start;
        return r;
    }

    void TestExchange()
    {
        const Result ok = Run(ServerMode::Full, 5000);
        CHECK(ok.step == psshutdown::Exchange::Ok && ok.reply.status == 0 && ok.reply.countdown == 90);

        const Result two = Run(ServerMode::Short, 5000);
        CHECK(two.step == psshutdown::Exchange::ReadFailed && two.error == ERROR_INVALID_DATA);

        const Result closed = Run(ServerMode::Close, 5000);
        CHECK(closed.step == psshutdown::Exchange::ReadFailed);
        CHECK(closed.error == ERROR_BROKEN_PIPE || closed.error == ERROR_PIPE_NOT_CONNECTED);

        const Result held = Run(ServerMode::Hold, 500);
        CHECK(held.step == psshutdown::Exchange::ReadFailed && held.error == WAIT_TIMEOUT);
        CHECK(held.ms >= 400 && held.ms < 5000);
    }

    // ClearLine keeps the caller's last error even when stdout is not a console.
    void TestClearLine()
    {
        ::SetLastError(ERROR_FILE_NOT_FOUND);
        psshutdown::ClearLine();
        CHECK(::GetLastError() == ERROR_FILE_NOT_FOUND);
    }
}

int main()
{
    TestReasonArray();
    TestParse();
    TestReply();
    TestExchange();
    TestClearLine();
    return rews::test::Report("PsShutdownTests");
}
