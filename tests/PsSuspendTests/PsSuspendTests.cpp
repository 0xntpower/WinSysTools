// PsSuspendTests -- the PsSuspend reply parser, name match and the local
// suspend and resume, compiled from the shipped headers.
//
// The only process suspended here is a child of this test (--sleep mode), and
// it is resumed and ended before the test returns.
#include <windows.h>

#include <cwchar>
#include <string>
#include <vector>

#include "GuardedBuffer.h"
#include "check.h"
#include "PsSuspend/SuspendEngine.h"

namespace
{
    using rews::test::UniqueHandle;

    constexpr DWORD kChildSleepMs = 60000;

    void TestReply()
    {
        pssuspend::SuspendPacket full = {};
        full.status = 5;
        full.count = 2;
        const auto* bytes = reinterpret_cast<const unsigned char*>(&full);
        for (const size_t n : {size_t{0}, size_t{2}, size_t{4}, size_t{0x10C}, size_t{0x113}})
        {
            const rews::test::GuardedBuffer g(std::span<const unsigned char>(bytes, n));
            CHECK(!pssuspend::ParseSuspendReply(std::span<const BYTE>(g.data(), g.size())));
        }
        const rews::test::GuardedBuffer g(std::span<const unsigned char>(bytes, sizeof(full)));
        const auto r = pssuspend::ParseSuspendReply(std::span<const BYTE>(g.data(), g.size()));
        CHECK(r && r->status == 5 && r->count == 2);
        std::vector<BYTE> longer(bytes, bytes + sizeof(full));
        longer.push_back(0);
        CHECK(!pssuspend::ParseSuspendReply(longer));
    }

    void TestNames()
    {
        CHECK(pssuspend::NameMatches("notepad.exe", "notepad"));
        CHECK(pssuspend::NameMatches("NOTEPAD.EXE", "notepad.exe"));
        CHECK(!pssuspend::NameMatches("notepad.exe", "note"));
        CHECK(!pssuspend::NameMatches("", "x"));
    }

    // The previous suspend count of the child's main thread, left unchanged.
    [[nodiscard]] DWORD SuspendCount(HANDLE thread)
    {
        const DWORD before = ::SuspendThread(thread);
        if (before != static_cast<DWORD>(-1))
        {
            ::ResumeThread(thread);
        }
        return before;
    }

    void TestLocal()
    {
        std::wstring cmd = rews::test::QuoteArg(rews::test::SelfPath()) + L" --sleep";
        std::vector<wchar_t> buf(cmd.begin(), cmd.end());
        buf.push_back(L'\0');
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        CHECK(::CreateProcessW(nullptr, buf.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi) != FALSE);
        if (pi.hProcess == nullptr)
        {
            return;
        }
        const UniqueHandle process(pi.hProcess);
        const UniqueHandle thread(pi.hThread);

        pssuspend::Options o;
        o.pid = static_cast<int>(pi.dwProcessId);
        int count = 0;
        CHECK(pssuspend::LocalAct(o, count) == 0);
        CHECK(count == 1);
        CHECK(SuspendCount(thread.get()) == 1);

        o.resume = true;
        CHECK(pssuspend::LocalAct(o, count) == 0);
        CHECK(count == 1);
        CHECK(SuspendCount(thread.get()) == 0);

        pssuspend::Options missing;
        missing.byName = true;
        missing.name = "rews-no-such-process-7d1f";
        CHECK(pssuspend::LocalAct(missing, count) == pssuspend::kErrorInvalidParameter);
        CHECK(count == 0);

        ::TerminateProcess(process.get(), 0);
        CHECK(::WaitForSingleObject(process.get(), 10000) == WAIT_OBJECT_0);
    }
}

int wmain(int argc, wchar_t** argv)
{
    if (argc >= 2 && std::wcscmp(argv[1], L"--sleep") == 0)
    {
        ::Sleep(kChildSleepMs);
        return 0;
    }
    TestReply();
    TestNames();
    TestLocal();
    return rews::test::Report("PsSuspendTests");
}
