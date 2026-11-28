// AdInsightTests -- the AdInsight pipe server, record handling and injector.
//
// PipeServer.h, TraceProtocol.h and Injector.h are compiled unchanged. The pipe
// tests run a real server on \\.\pipe\ADInsightPipe in this process and write
// records to it as the hook DLL does, including hostile ones. Nothing is
// injected in the normal run.
//
// --integration <ldaptest.exe> <ADInsightDll.dll> (T-L2) serves the pipe as the
// GUI does, starts the benign ldaptest client, injects the hook DLL into it
// through the tool's injector, and checks the records: the expected operation
// names arrive and the synthetic bind password never does. ldaptest talks only
// to localhost, where nothing answers.
#include <windows.h>

#include <cstring>
#include <set>
#include <string>
#include <vector>

#include "check.h"
#include "AdInsight/PipeServer.h"
#include "AdInsight/Injector.h"

namespace
{
    // A message-only window that collects what the server posts.
    struct Sink
    {
        adin::PipeServer* server = nullptr;
        std::vector<adin::TraceRecord> records;
        std::wstring error;
    };

    LRESULT CALLBACK SinkProc(HWND h, UINT msg, WPARAM w, LPARAM l)
    {
        auto* s = reinterpret_cast<Sink*>(::GetWindowLongPtrW(h, GWLP_USERDATA));
        if (s != nullptr && msg == adin::kMsgRecord && s->server != nullptr)
        {
            for (const adin::TraceRecord& r : s->server->Take())
            {
                s->records.push_back(r);
            }
            return 0;
        }
        if (s != nullptr && msg == adin::kMsgError)
        {
            s->error = reinterpret_cast<const wchar_t*>(l);
            return 0;
        }
        return ::DefWindowProcW(h, msg, w, l);
    }

    HWND MakeSink(Sink& s)
    {
        WNDCLASSW wc{};
        wc.lpfnWndProc = SinkProc;
        wc.hInstance = ::GetModuleHandleW(nullptr);
        wc.lpszClassName = L"rewsAdInsightSink";
        static_cast<void>(::RegisterClassW(&wc));
        const HWND h =
            ::CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
        if (h != nullptr)
        {
            ::SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&s));
        }
        return h;
    }

    void Pump(DWORD ms)
    {
        const ULONGLONG end = ::GetTickCount64() + ms;
        MSG m{};
        while (::GetTickCount64() < end)
        {
            while (::PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE))
            {
                ::DispatchMessageW(&m);
            }
            ::MsgWaitForMultipleObjects(0, nullptr, FALSE, 20, QS_ALLINPUT);
        }
    }

    // Open the pipe as the hook DLL does: identification level only.
    HANDLE OpenClient()
    {
        for (int i = 0; i < 100; ++i)
        {
            const HANDLE h = ::CreateFileW(adin::kPipeName, GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                           SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
            if (h != INVALID_HANDLE_VALUE)
            {
                return h;
            }
            ::Sleep(20);
        }
        return INVALID_HANDLE_VALUE;
    }

    adin::TraceRecord Record(uint32_t seq, adin::Phase phase, const wchar_t* op)
    {
        adin::TraceRecord r{};
        r.magic = adin::kRecordMagic;
        r.phase = static_cast<uint32_t>(phase);
        r.seq = seq;
        r.pid = 4242;
        wcsncpy_s(r.process, L"synthetic.exe", _TRUNCATE);
        wcsncpy_s(r.operation, op, _TRUNCATE);
        wcsncpy_s(r.dn, L"dc=example,dc=com", _TRUNCATE);
        wcsncpy_s(r.detail, L"filter: (objectClass=*)", _TRUNCATE);
        return r;
    }

    void TestTerminate()
    {
        adin::TraceRecord r{};
        std::memset(&r, 0x41, sizeof(r));
        adin::TerminateFields(r);
        CHECK(std::wcslen(r.process) == adin::kProcNameLen - 1);
        CHECK(std::wcslen(r.operation) == adin::kOperationLen - 1);
        CHECK(std::wcslen(r.dn) == adin::kDnLen - 1);
        CHECK(std::wcslen(r.detail) == adin::kDetailLen - 1);
    }

    void TestSddl()
    {
        const std::wstring sddl = adin::OwnerAndSystemSddl();
        CHECK(sddl.rfind(L"D:P(A;;GA;;;S-1-", 0) == 0);
        CHECK(sddl.size() > 20 && sddl.substr(sddl.size() - 13) == L")(A;;GA;;;SY)");
        PSECURITY_DESCRIPTOR sd = nullptr;
        CHECK(::ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &sd, nullptr));
        const rews::UniqueLocal own(sd);
        CHECK(sd != nullptr && ::IsValidSecurityDescriptor(sd));
    }

    void TestPipe()
    {
        Sink sink;
        const HWND wnd = MakeSink(sink);
        CHECK(wnd != nullptr);
        adin::PipeServer server;
        sink.server = &server;
        CHECK(server.Start(wnd));

        // A second server on the same name is refused, and says so (S-M2).
        Sink other;
        const HWND wnd2 = MakeSink(other);
        adin::PipeServer second;
        other.server = &second;
        Pump(200); // the first instance exists by now
        CHECK(second.Start(wnd2));
        Pump(500);
        CHECK(other.error == adin::kPipeCreateError);
        second.Stop();

        const HANDLE client = OpenClient();
        CHECK(client != INVALID_HANDLE_VALUE);
        ULONG serverPid = 0;
        CHECK(::GetNamedPipeServerProcessId(client, &serverPid) && serverPid == ::GetCurrentProcessId());

        auto send = [&](const void* p, DWORD n)
        {
            DWORD w = 0;
            return ::WriteFile(client, p, n, &w, nullptr) != FALSE && w == n;
        };
        // Three good records, then hostile ones: unterminated text, a wrong magic
        // and a short message. Only the good ones and the terminated one arrive.
        for (uint32_t i = 1; i <= 3; ++i)
        {
            const adin::TraceRecord r = Record(i, adin::Phase::Request, L"ldap_search_sW");
            CHECK(send(&r, sizeof(r)));
        }
        adin::TraceRecord wide = Record(4, adin::Phase::Request, L"ldap_bind_sW");
        for (wchar_t& c : wide.detail)
        {
            c = L'X';
        }
        for (wchar_t& c : wide.dn)
        {
            c = L'Y';
        }
        CHECK(send(&wide, sizeof(wide)));
        adin::TraceRecord bad = Record(5, adin::Phase::Request, L"ldap_unbind");
        bad.magic = 0;
        CHECK(send(&bad, sizeof(bad)));
        const adin::TraceRecord shortOne = Record(6, adin::Phase::Request, L"ldap_unbind");
        CHECK(send(&shortOne, sizeof(shortOne) - 8));
        const adin::TraceRecord resp = Record(1, adin::Phase::Response, L"ldap_search_sW");
        CHECK(send(&resp, sizeof(resp)));
        Pump(800);

        CHECK(sink.records.size() == 5);
        if (sink.records.size() == 5)
        {
            CHECK(sink.records[0].seq == 1 && sink.records[2].seq == 3);
            CHECK(sink.records[3].seq == 4 && std::wcslen(sink.records[3].detail) == adin::kDetailLen - 1);
            CHECK(std::wcslen(sink.records[3].dn) == adin::kDnLen - 1);
            CHECK(sink.records[4].phase == static_cast<uint32_t>(adin::Phase::Response));
        }
        ::CloseHandle(client);
        server.Stop();
        CHECK(!server.running());
        ::DestroyWindow(wnd);
        ::DestroyWindow(wnd2);
    }

    void TestInjectorRefuses()
    {
        // A process that does not exist cannot be injected, and nothing is left behind.
        CHECK(!adin::InjectIntoPid(0xFFFFFFF0u, L"C:\\does-not-exist\\ADInsightDll.dll", ::GetCurrentProcessId()));
        // The test exe carries no BINRES resource, so there is nothing to extract.
        CHECK(!adin::ExtractHookDll().valid());
    }

    int RunIntegration(const wchar_t* ldaptest, const wchar_t* hookDll)
    {
        Sink sink;
        const HWND wnd = MakeSink(sink);
        adin::PipeServer server;
        sink.server = &server;
        CHECK(wnd != nullptr && server.Start(wnd));

        std::wstring cmd = rews::test::QuoteArg(ldaptest) + L" 30";
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        CHECK(::CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi));
        const rews::UniqueHandle child(pi.hProcess);
        const rews::UniqueHandle childThread(pi.hThread);
        Pump(1500); // let it start its loop

        const bool injected = adin::InjectIntoPid(pi.dwProcessId, hookDll, ::GetCurrentProcessId());
        CHECK(injected);
        Pump(6000);
        static_cast<void>(::TerminateProcess(child.get(), 0));
        static_cast<void>(::WaitForSingleObject(child.get(), 5000));
        server.Stop();

        std::set<std::wstring> ops;
        bool leaked = false;
        bool presentNoted = false;
        for (const adin::TraceRecord& r : sink.records)
        {
            ops.insert(r.operation);
            const std::wstring all = std::wstring(r.process) + r.operation + r.dn + r.detail;
            leaked = leaked || all.find(L"PLACEHOLDER-NOT-A-REAL-SECRET") != std::wstring::npos;
            presentNoted = presentNoted || std::wstring(r.detail).find(L"Credentials: (present)") != std::wstring::npos;
            CHECK(r.pid == pi.dwProcessId);
        }
        NOTE("integration: %zu records, %zu distinct operations", sink.records.size(), ops.size());
        for (const wchar_t* op : {L"ldap_initW", L"ldap_connect", L"ldap_simple_bind_sW", L"ldap_search_sW", L"ldap_unbind"})
        {
            CHECK(ops.count(op) == 1);
        }
        CHECK(!leaked);
        CHECK(presentNoted);
        ::DestroyWindow(wnd);
        return rews::test::Report("AdInsightTests --integration");
    }
}

int wmain(int argc, wchar_t** argv)
{
    if (argc >= 4 && std::wcscmp(argv[1], L"--integration") == 0)
    {
        return RunIntegration(argv[2], argv[3]);
    }
    TestTerminate();
    TestSddl();
    TestPipe();
    TestInjectorRefuses();
    return rews::test::Report("AdInsightTests");
}
