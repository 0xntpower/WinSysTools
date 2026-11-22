// PsKillTests -- the PsKill snapshot parser, tree walk, kill primitive and the
// helper-pipe client, compiled from the shipped headers.
//
// Every process this test kills is one it started itself (a copy of this exe in
// --sleep or --parent mode). The pipe tests talk to an in-process server on a
// pipe name unique to this run, never to \\.\pipe\pskllsvc.
//
//   (no args)                 the unit tests
//   --sleep                   child mode, sleeps for a minute
//   --parent                  child mode, starts a --sleep child, then sleeps
//   --cli-kill <exe> [-t]     starts a --sleep (or with -t a --parent) child, runs
//                             <exe> -accepteula -nobanner [-t] <pid>, and prints the
//                             exit code, the output with the PID replaced by <pid>,
//                             and which of its own children survived. integration.ps1
//                             compares that between the original and the rebuild.
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "GuardedBuffer.h"
#include "check.h"
#include "PsKill/KillProcess.h"

namespace
{
    using rews::test::UniqueHandle;

    constexpr DWORD kChildSleepMs = 60000;
    constexpr DWORD kWaitMs = 10000;

    struct Child
    {
        UniqueHandle process;
        DWORD pid = 0;
    };

    // Start this exe again in a child mode, in the caller's console, with no window.
    [[nodiscard]] Child Spawn(const wchar_t* mode)
    {
        std::wstring cmd = rews::test::QuoteArg(rews::test::SelfPath()) + L" " + mode;
        std::vector<wchar_t> buf(cmd.begin(), cmd.end());
        buf.push_back(L'\0');
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        Child c;
        if (::CreateProcessW(nullptr, buf.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi))
        {
            ::CloseHandle(pi.hThread);
            c.process.reset(pi.hProcess);
            c.pid = pi.dwProcessId;
        }
        return c;
    }

    [[nodiscard]] bool Alive(HANDLE process)
    {
        return process != nullptr && ::WaitForSingleObject(process, 0) == WAIT_TIMEOUT;
    }

    [[nodiscard]] long long CreationTime(HANDLE process)
    {
        FILETIME c{}, e{}, k{}, u{};
        if (!::GetProcessTimes(process, &c, &e, &k, &u))
        {
            return 0;
        }
        return static_cast<long long>((static_cast<ULONGLONG>(c.dwHighDateTime) << 32) | c.dwLowDateTime);
    }

    // The PID of the first process whose parent is parentPid, waiting for it to appear.
    [[nodiscard]] DWORD WaitForChildOf(DWORD parentPid)
    {
        const ULONGLONG until = ::GetTickCount64() + kWaitMs;
        while (::GetTickCount64() < until)
        {
            for (const auto& p : pskill::SnapshotProcesses())
            {
                if (p.parentPid == parentPid)
                {
                    return p.pid;
                }
            }
            ::Sleep(50);
        }
        return 0;
    }

    // --- call counter: a hardware breakpoint on one function, counted in a VEH ---

    void* g_countTarget = nullptr;
    std::atomic<int> g_countCalls{0};
    constexpr DWORD kArmCode = 0xE0524701;
    constexpr DWORD kDisarmCode = 0xE0524702;
    constexpr DWORD kResumeFlag = 0x10000; // EFLAGS.RF, run the instruction the breakpoint stopped on

    LONG CALLBACK CountHandler(EXCEPTION_POINTERS* ep)
    {
        CONTEXT* const ctx = ep->ContextRecord;
        const DWORD code = ep->ExceptionRecord->ExceptionCode;
        if (code == kArmCode || code == kDisarmCode)
        {
            const bool arm = code == kArmCode;
            ctx->ContextFlags |= CONTEXT_DEBUG_REGISTERS;
            ctx->Dr0 = arm ? static_cast<decltype(ctx->Dr0)>(reinterpret_cast<std::uintptr_t>(g_countTarget)) : 0;
            ctx->Dr6 = 0;
            ctx->Dr7 = arm ? 1 : 0;
            return EXCEPTION_CONTINUE_EXECUTION;
        }
        if (code == EXCEPTION_SINGLE_STEP && ep->ExceptionRecord->ExceptionAddress == g_countTarget)
        {
            ++g_countCalls;
            ctx->Dr6 = 0;
            ctx->EFlags |= kResumeFlag;
            return EXCEPTION_CONTINUE_EXECUTION;
        }
        return EXCEPTION_CONTINUE_SEARCH;
    }

    // How many times body calls target on this thread, or -1 when the counter
    // could not be armed.
    template <class Body>
    [[nodiscard]] int CountCalls(void* target, Body body)
    {
        void* const veh = ::AddVectoredExceptionHandler(1, CountHandler);
        if (veh == nullptr || target == nullptr)
        {
            return -1;
        }
        g_countTarget = target;
        g_countCalls = 0;
        ::RaiseException(kArmCode, 0, 0, nullptr);
        body();
        ::RaiseException(kDisarmCode, 0, 0, nullptr);
        ::RemoveVectoredExceptionHandler(veh);
        return g_countCalls.load();
    }

    // --- an in-process stand-in for the helper service --------------------------

    enum class ServerMode
    {
        Full,  // a whole 0x118-byte answer
        Short, // two bytes, then close
        Close, // close without answering
        Hold,  // keep the pipe open and never answer
    };

    struct FakeHelper
    {
        std::wstring path;
        UniqueHandle stop{::CreateEventW(nullptr, TRUE, FALSE, nullptr)};
        std::thread thread;
        std::vector<BYTE> request;

        FakeHelper(ServerMode mode, DWORD status, DWORD count)
        {
            static std::atomic<int> serial{0};
            path = L"\\\\.\\pipe\\rews-pskilltests-" + std::to_wstring(::GetCurrentProcessId()) + L"-" +
                   std::to_wstring(++serial);
            HANDLE pipe = ::CreateNamedPipeW(path.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                             PIPE_TYPE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, 4096, 4096, 0,
                                             nullptr);
            thread = std::thread([this, pipe, mode, status, count]() {
                const UniqueHandle owned(pipe == INVALID_HANDLE_VALUE ? nullptr : pipe);
                if (!owned)
                {
                    return;
                }
                if (!::ConnectNamedPipe(pipe, nullptr) && ::GetLastError() != ERROR_PIPE_CONNECTED)
                {
                    return;
                }
                request.assign(pskill::kRemotePacketSize, 0);
                DWORD got = 0;
                if (!::ReadFile(pipe, request.data(), static_cast<DWORD>(request.size()), &got, nullptr))
                {
                    got = 0;
                }
                request.resize(got);
                DWORD put = 0;
                if (mode == ServerMode::Full)
                {
                    pskill::RemotePacket answer;
                    answer.status = status;
                    answer.count = count;
                    static_cast<void>(::WriteFile(pipe, &answer, sizeof(answer), &put, nullptr));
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
                    static_cast<void>(::WaitForSingleObject(stop.get(), kChildSleepMs));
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

    struct ExchangeResult
    {
        pskill::Exchange step = pskill::Exchange::WriteFailed;
        DWORD error = 0;
        pskill::RemoteReply reply;
        ULONGLONG ms = 0;
    };

    [[nodiscard]] ExchangeResult RunExchange(ServerMode mode, DWORD timeoutMs, DWORD status = 0, DWORD count = 0)
    {
        ExchangeResult r;
        FakeHelper helper(mode, status, count);
        const rews::UniqueFile pipe(::CreateFileW(helper.path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                                                  OPEN_EXISTING, pstools::kHelperPipeFlags | FILE_FLAG_OVERLAPPED,
                                                  nullptr));
        if (!pipe)
        {
            r.error = ::GetLastError();
            return r;
        }
        pskill::RemotePacket request;
        request.isName = 0;
        request.pid = 4242;
        request.tree = 1;
        const ULONGLONG start = ::GetTickCount64();
        r.step = pskill::ExchangePacket(pipe.get(), request, timeoutMs, r.reply);
        r.error = r.step == pskill::Exchange::Ok ? 0 : ::GetLastError();
        r.ms = ::GetTickCount64() - start;
        return r;
    }

    // --- synthetic snapshots -----------------------------------------------------

    struct FakeProc
    {
        DWORD pid;
        DWORD parent;
        long long created;
        const wchar_t* name;
    };

    // Records laid out the way the kernel returns them: each record, then its name.
    // The names are pointed at inside the buffer, so the buffer must not move.
    void BuildSnapshot(const std::vector<FakeProc>& procs, std::vector<BYTE>& out)
    {
        constexpr size_t kRecord = sizeof(rews::nt::SystemProcessInformation);
        constexpr size_t kNameRoom = 64;
        out.assign(procs.size() * (kRecord + kNameRoom), 0);
        for (size_t i = 0; i < procs.size(); ++i)
        {
            const size_t at = i * (kRecord + kNameRoom);
            rews::nt::SystemProcessInformation rec{};
            rec.NextEntryOffset = i + 1 < procs.size() ? static_cast<ULONG>(kRecord + kNameRoom) : 0;
            rec.UniqueProcessId = reinterpret_cast<HANDLE>(static_cast<ULONG_PTR>(procs[i].pid));
            rec.InheritedFromUniqueProcessId = reinterpret_cast<HANDLE>(static_cast<ULONG_PTR>(procs[i].parent));
            rec.CreateTime.QuadPart = procs[i].created;
            const size_t chars = std::wcslen(procs[i].name);
            std::memcpy(out.data() + at + kRecord, procs[i].name, chars * sizeof(wchar_t));
            rec.ImageName.Length = static_cast<USHORT>(chars * sizeof(wchar_t));
            rec.ImageName.MaximumLength = rec.ImageName.Length;
            rec.ImageName.Buffer = reinterpret_cast<PWSTR>(out.data() + at + kRecord);
            std::memcpy(out.data() + at, &rec, sizeof(rec));
        }
    }

    void TestParse()
    {
        std::vector<BYTE> buf;
        BuildSnapshot({{0, 0, 0, L""}, {100, 4, 10, L"root.exe"}, {104, 100, 20, L"kid.exe"}}, buf);
        const auto recs = pskill::ParseProcessSnapshot(buf);
        CHECK(recs.size() == 3);
        if (recs.size() == 3)
        {
            CHECK(recs[0].name.empty());
            CHECK(recs[1].pid == 100 && recs[1].parentPid == 4 && recs[1].createTime == 10);
            CHECK(recs[1].name == "root.exe");
            CHECK(recs[2].name == "kid.exe");
        }

        // Every truncation of a valid snapshot, flush against a no-access page.
        for (size_t n = 0; n <= buf.size(); n += (n < 300 ? 1 : 37))
        {
            const rews::test::GuardedBuffer g(std::span<const unsigned char>(buf.data(), n));
            const auto part = pskill::ParseProcessSnapshot(std::span<const BYTE>(g.data(), g.size()));
            CHECK(part.size() <= 3);
        }

        // A record whose name points past the end of the buffer, or wholly outside it.
        {
            std::vector<BYTE> one;
            BuildSnapshot({{8, 4, 1, L"abc.exe"}}, one);
            rews::test::GuardedBuffer g(one);
            auto* rec = reinterpret_cast<rews::nt::SystemProcessInformation*>(const_cast<unsigned char*>(g.data()));
            rec->ImageName.Buffer = reinterpret_cast<PWSTR>(const_cast<unsigned char*>(g.data()) + g.size() - 2);
            rec->ImageName.Length = 0xFFFE;
            const auto r1 = pskill::ParseProcessSnapshot(std::span<const BYTE>(g.data(), g.size()));
            CHECK(r1.size() == 1 && r1[0].name.empty());
            rec->ImageName.Buffer = reinterpret_cast<PWSTR>(one.data());
            rec->ImageName.Length = 2;
            const auto r2 = pskill::ParseProcessSnapshot(std::span<const BYTE>(g.data(), g.size()));
            CHECK(r2.size() == 1 && r2[0].name.empty());
            // A chain that points past the end stops after the first record.
            rec->NextEntryOffset = 0x7FFFFFF0;
            CHECK(pskill::ParseProcessSnapshot(std::span<const BYTE>(g.data(), g.size())).size() == 1);
        }

        // Random mutations of a live snapshot never read outside the buffer.
        std::vector<BYTE> live;
        CHECK(rews::nt::NtSuccess(rews::nt::QuerySystem(rews::nt::kSystemProcessInformation, live)));
        std::mt19937 rng(20261122);
        for (int round = 0; round < 200 && !live.empty(); ++round)
        {
            std::vector<BYTE> m(live.begin(), live.begin() + static_cast<std::ptrdiff_t>(std::min<size_t>(live.size(), 4096)));
            for (int k = 0; k < 8; ++k)
            {
                m[rng() % m.size()] = static_cast<BYTE>(rng());
            }
            const rews::test::GuardedBuffer g(m);
            static_cast<void>(pskill::ParseProcessSnapshot(std::span<const BYTE>(g.data(), g.size())));
        }
    }

    void TestLiveSnapshot()
    {
        const auto procs = pskill::SnapshotProcesses();
        CHECK(procs.size() > 3);
        const pskill::ProcessRecord* self = pskill::FindByPid(procs, ::GetCurrentProcessId());
        CHECK(self != nullptr);
        if (self != nullptr)
        {
            CHECK(pskill::NameMatches(self->name, "PsKillTests"));
            CHECK(self->createTime == CreationTime(::GetCurrentProcess()));
        }

        // T-H6: one snapshot costs a few calls, not one per 10,000 bytes. The
        // counter is checked first on a body that makes exactly three calls.
        const auto query = rews::nt::QuerySystemInformationEntry();
        const int three = CountCalls(reinterpret_cast<void*>(query), [query]() {
            for (int i = 0; i < 3; ++i)
            {
                ULONG need = 0;
                static_cast<void>(query(rews::nt::kSystemProcessInformation, nullptr, 0, &need));
            }
        });
        CHECK(three == 3);
        const int calls = CountCalls(reinterpret_cast<void*>(query),
                                     []() { static_cast<void>(pskill::SnapshotProcesses()); });
        NOTE("NtQuerySystemInformation calls for one snapshot: %d", calls);
        CHECK(calls >= 1 && calls <= 3);
    }

    void TestNamesAndTree()
    {
        CHECK(pskill::NameMatches("notepad.exe", "notepad"));
        CHECK(pskill::NameMatches("NOTEPAD.EXE", "notepad.exe"));
        CHECK(pskill::NameMatches("notepad", "notepad"));
        CHECK(!pskill::NameMatches("notepad.exe", "note"));
        CHECK(!pskill::NameMatches("notepad.exe", "notepad.ex"));
        CHECK(!pskill::NameMatches("", "x"));

        const std::vector<pskill::ProcessRecord> procs = {
            {100, 4, 10, "root.exe"},  {104, 100, 20, "kid.exe"},   {108, 104, 30, "grand.exe"},
            {112, 100, 5, "reused.exe"}, {116, 4, 40, "other.exe"}, {120, 120, 50, "self-parent.exe"},
        };
        pskill::KillSet set;
        pskill::CollectTree(procs, 100, 10, set);
        CHECK(set.size() == 3);
        CHECK(set.count(100) == 1 && set.count(104) == 1 && set.count(108) == 1);
        CHECK(set.count(112) == 0); // older than the root, so a reused PID and not a child
        CHECK(set.at(108) == 30);
        CHECK(!pskill::IsInTree(procs, 120, 100)); // a cycle ends
    }

    void TestKillPrimitive()
    {
        // S-L35: a PID whose creation time no longer matches is left alone.
        Child a = Spawn(L"--sleep");
        CHECK(a.pid != 0);
        if (a.pid != 0)
        {
            const long long born = CreationTime(a.process.get());
            CHECK(pskill::KillProcessById(a.pid, born + 1) == ERROR_INVALID_PARAMETER);
            CHECK(Alive(a.process.get()));
            CHECK(pskill::KillProcessById(a.pid, born) == 0);
            CHECK(::WaitForSingleObject(a.process.get(), kWaitMs) == WAIT_OBJECT_0);
            DWORD code = 0;
            CHECK(::GetExitCodeProcess(a.process.get(), &code) && code == 1);
            // Already gone: the handle may still be open here, so 758 or 87.
            const DWORD again = pskill::KillProcessById(a.pid);
            CHECK(again == pskill::kAlreadyExited || again == ERROR_INVALID_PARAMETER);
        }

        // Tree kill of a child and the grandchild it started.
        Child p = Spawn(L"--parent");
        CHECK(p.pid != 0);
        const DWORD grand = p.pid != 0 ? WaitForChildOf(p.pid) : 0;
        CHECK(grand != 0);
        const UniqueHandle grandHandle(grand != 0 ? ::OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE, FALSE, grand) : nullptr);
        if (p.pid != 0 && grandHandle)
        {
            DWORD count = 0;
            CHECK(pskill::KillLocal(nullptr, p.pid, true, count) == 0);
            CHECK(count >= 2);
            CHECK(::WaitForSingleObject(p.process.get(), kWaitMs) == WAIT_OBJECT_0);
            CHECK(::WaitForSingleObject(grandHandle.get(), kWaitMs) == WAIT_OBJECT_0);
        }
        if (grandHandle && Alive(grandHandle.get()))
        {
            ::TerminateProcess(grandHandle.get(), 1);
        }
        if (Alive(p.process.get()))
        {
            ::TerminateProcess(p.process.get(), 1);
        }

        // A name no process carries matches nothing.
        DWORD none = 0;
        CHECK(pskill::KillLocal("rews-no-such-process-7d1f", 0, false, none) == ERROR_INVALID_PARAMETER);
        CHECK(none == 0);
    }

    void TestReply()
    {
        pskill::RemotePacket full;
        full.status = 5;
        full.count = 3;
        const auto* bytes = reinterpret_cast<const unsigned char*>(&full);
        for (const size_t n : {size_t{0}, size_t{2}, size_t{4}, size_t{0x110}, size_t{0x117}})
        {
            const rews::test::GuardedBuffer g(std::span<const unsigned char>(bytes, n));
            CHECK(!pskill::ParseRemoteReply(std::span<const BYTE>(g.data(), g.size())));
        }
        const rews::test::GuardedBuffer g(std::span<const unsigned char>(bytes, sizeof(full)));
        const auto r = pskill::ParseRemoteReply(std::span<const BYTE>(g.data(), g.size()));
        CHECK(r && r->status == 5 && r->count == 3);
        std::vector<BYTE> longer(bytes, bytes + sizeof(full));
        longer.push_back(0);
        CHECK(!pskill::ParseRemoteReply(longer));
    }

    void TestExchange()
    {
        const ExchangeResult ok = RunExchange(ServerMode::Full, 5000, 0, 2);
        CHECK(ok.step == pskill::Exchange::Ok);
        CHECK(ok.reply.status == 0 && ok.reply.count == 2);

        const ExchangeResult denied = RunExchange(ServerMode::Full, 5000, ERROR_ACCESS_DENIED, 0);
        CHECK(denied.step == pskill::Exchange::Ok && denied.reply.status == ERROR_ACCESS_DENIED);

        // S-M24: two bytes never pass for the zero status of the request.
        const ExchangeResult two = RunExchange(ServerMode::Short, 5000);
        CHECK(two.step == pskill::Exchange::ReadFailed);
        CHECK(two.error == ERROR_INVALID_DATA);

        const ExchangeResult closed = RunExchange(ServerMode::Close, 5000);
        CHECK(closed.step == pskill::Exchange::ReadFailed);
        CHECK(closed.error == ERROR_BROKEN_PIPE || closed.error == ERROR_PIPE_NOT_CONNECTED);

        // C-L9: a helper that never answers costs the timeout, not forever.
        const ExchangeResult held = RunExchange(ServerMode::Hold, 500);
        CHECK(held.step == pskill::Exchange::ReadFailed);
        CHECK(held.error == WAIT_TIMEOUT);
        CHECK(held.ms >= 400 && held.ms < 5000);
    }

    // --- child and driver modes --------------------------------------------------

    int ParentMode()
    {
        Child c = Spawn(L"--sleep");
        ::Sleep(kChildSleepMs);
        if (Alive(c.process.get()))
        {
            ::TerminateProcess(c.process.get(), 0);
        }
        return 0;
    }

    // Runs exe with args and returns its exit code, its stdout and stderr merged.
    [[nodiscard]] DWORD RunCaptured(const std::wstring& cmdLine, std::string& output)
    {
        SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
        HANDLE readRaw = nullptr;
        HANDLE writeRaw = nullptr;
        if (!::CreatePipe(&readRaw, &writeRaw, &sa, 0))
        {
            return rews::test::kRunChildFailed;
        }
        UniqueHandle readEnd(readRaw);
        UniqueHandle writeEnd(writeRaw);
        ::SetHandleInformation(readEnd.get(), HANDLE_FLAG_INHERIT, 0);
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput = ::GetStdHandle(STD_INPUT_HANDLE);
        si.hStdOutput = writeEnd.get();
        si.hStdError = writeEnd.get();
        std::vector<wchar_t> buf(cmdLine.begin(), cmdLine.end());
        buf.push_back(L'\0');
        PROCESS_INFORMATION pi{};
        if (!::CreateProcessW(nullptr, buf.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &pi))
        {
            return rews::test::kRunChildFailed;
        }
        const UniqueHandle process(pi.hProcess);
        const UniqueHandle thread(pi.hThread);
        writeEnd.reset();
        char chunk[4096];
        DWORD got = 0;
        while (::ReadFile(readEnd.get(), chunk, sizeof(chunk), &got, nullptr) && got != 0)
        {
            output.append(chunk, got);
        }
        static_cast<void>(::WaitForSingleObject(process.get(), kWaitMs));
        DWORD code = rews::test::kRunChildFailed;
        static_cast<void>(::GetExitCodeProcess(process.get(), &code));
        return code;
    }

    void ReplaceAll(std::string& s, const std::string& from, const std::string& to)
    {
        for (size_t at = s.find(from); at != std::string::npos; at = s.find(from, at + to.size()))
        {
            s.replace(at, from.size(), to);
        }
    }

    int CliKill(const wchar_t* exe, bool tree)
    {
        Child root = Spawn(tree ? L"--parent" : L"--sleep");
        if (root.pid == 0)
        {
            std::printf("spawn failed\n");
            return 1;
        }
        UniqueHandle grand;
        if (tree)
        {
            const DWORD g = WaitForChildOf(root.pid);
            grand.reset(g != 0 ? ::OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE, FALSE, g) : nullptr);
        }
        std::wstring cmd = rews::test::QuoteArg(exe) + L" -accepteula -nobanner" + (tree ? L" -t " : L" ") +
                           std::to_wstring(root.pid);
        std::string out;
        const DWORD code = RunCaptured(cmd, out);
        ReplaceAll(out, std::to_string(root.pid), "<pid>");
        const bool rootAlive = ::WaitForSingleObject(root.process.get(), 2000) == WAIT_TIMEOUT;
        const bool grandAlive = grand && ::WaitForSingleObject(grand.get(), 2000) == WAIT_TIMEOUT;
        std::printf("exit=%ld\n%sroot-alive=%d grandchild-alive=%d\n", static_cast<long>(code), out.c_str(),
                    rootAlive ? 1 : 0, grandAlive ? 1 : 0);
        if (rootAlive)
        {
            ::TerminateProcess(root.process.get(), 0);
        }
        if (grandAlive)
        {
            ::TerminateProcess(grand.get(), 0);
        }
        return 0;
    }
}

int wmain(int argc, wchar_t** argv)
{
    if (argc >= 2 && std::wcscmp(argv[1], L"--sleep") == 0)
    {
        ::Sleep(kChildSleepMs);
        return 0;
    }
    if (argc >= 2 && std::wcscmp(argv[1], L"--parent") == 0)
    {
        return ParentMode();
    }
    if (argc >= 3 && std::wcscmp(argv[1], L"--cli-kill") == 0)
    {
        return CliKill(argv[2], argc >= 4 && std::wcscmp(argv[3], L"-t") == 0);
    }

    TestParse();
    TestLiveSnapshot();
    TestNamesAndTree();
    TestKillPrimitive();
    TestReply();
    TestExchange();
    return rews::test::Report("PsKillTests");
}
