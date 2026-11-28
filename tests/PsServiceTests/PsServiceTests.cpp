// PsServiceTests -- the DACL printer, the command exit status and the console
// eraser of src\PsService (S-L39, S-L46, C-L3, C-L8).
//
// The DACLs are built here, nothing is read from a real service's security. The
// exit-status checks run read-only queries against the local Service Control
// Manager (the EventLog configuration and a name no service has). No service is
// started, stopped or changed: that half needs a synthetic service and admin
// rights, and the WinLab VM was not available in this pass.
#include <windows.h>
#include <sddl.h>

#include <fcntl.h>
#include <io.h>

#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "TempDir.h"
#include "check.h"

#include "PsService/CommandLine.h"
#include "PsService/ServiceCommands.h"

namespace
{
    using namespace psservice;

    template <class Fn>
    [[nodiscard]] std::string Capture(const rews::test::TempDir& dir, FILE* stream, Fn fn)
    {
        const std::filesystem::path out = dir.path() / L"captured.txt";
        std::fflush(stream);
        const int saved = _dup(_fileno(stream));
        FILE* f = nullptr;
        if (saved < 0 || _wfreopen_s(&f, out.c_str(), L"w", stream) != 0)
        {
            return "<capture failed>";
        }
        fn();
        std::fflush(stream);
        const bool restored = _dup2(saved, _fileno(stream)) == 0;
        _close(saved);
        if (!restored)
        {
            return "<restore failed>";
        }
        const std::vector<unsigned char> bytes = rews::test::ReadAll(out);
        return std::string(bytes.begin(), bytes.end());
    }

    [[nodiscard]] std::vector<BYTE> Sid(const wchar_t* text)
    {
        PSID sid = nullptr;
        std::vector<BYTE> out;
        if (ConvertStringSidToSidW(text, &sid))
        {
            const auto* p = static_cast<const BYTE*>(sid);
            out.assign(p, p + GetLengthSid(sid));
            LocalFree(sid);
        }
        return out;
    }

    void TestDacl(const rews::test::TempDir& dir)
    {
        std::vector<BYTE> system = Sid(L"S-1-5-18");
        std::vector<BYTE> admins = Sid(L"S-1-5-32-544");
        std::vector<BYTE> acl(1024);
        auto* dacl = reinterpret_cast<PACL>(acl.data());
        CHECK(InitializeAcl(dacl, static_cast<DWORD>(acl.size()), ACL_REVISION_DS) != FALSE);
        CHECK(AddAccessAllowedAce(dacl, ACL_REVISION_DS, SERVICE_ALL_ACCESS, system.data()) != FALSE);
        CHECK(AddAccessDeniedAce(dacl, ACL_REVISION_DS, SERVICE_STOP, admins.data()) != FALSE);
        // An object ACE keeps its SID after the GUIDs, not at offset 8 (S-L39).
        GUID guid = {0x11111111, 0x2222, 0x3333, {4, 4, 4, 4, 4, 4, 4, 4}};
        CHECK(AddAccessAllowedObjectAce(dacl, ACL_REVISION_DS, 0, SERVICE_START, &guid, nullptr, admins.data()) !=
              FALSE);

        const std::string text = Capture(dir, stdout, [&] { PrintDaclEntries(dacl); });
        // SYSTEM and Administrators resolve to localised names, so check the frame.
        CHECK(text.rfind("\t[ALLOW] ", 0) == 0);
        CHECK(text.find("\t        All\r\n") != std::string::npos);
        CHECK(text.find("\t[DENY]  ") != std::string::npos);
        CHECK(text.find("\t        Stop\r\n") != std::string::npos);
        CHECK(text.find("\t        Start\r\n") == std::string::npos); // the object ACE is skipped
        size_t lines = 0;
        for (const char ch : text)
        {
            lines += ch == '\n' ? 1u : 0u;
        }
        CHECK(lines == 4);

        CHECK(Capture(dir, stdout, [] { PrintDaclEntries(nullptr); }) == "\t[ALLOW] Builtin\\Everyone: ALL\r\n");
    }

    void TestAccountCache()
    {
        std::vector<BYTE> system = Sid(L"S-1-5-18");
        const std::wstring first = AceAccountName(system.data());
        const std::wstring again = AceAccountName(system.data());
        CHECK(!first.empty() && first == again && first == LookupAceAccount(system.data()));
    }

    void TestClearLine(const rews::test::TempDir& dir)
    {
        // On a redirected stream the width stays zero: two CRs and nothing else.
        CHECK(Capture(dir, stderr, [] { ClearLine(); }) == "\r\r");
    }

    void TestExitStatus()
    {
        g_machine = L"\\\\" + pstools::LocalComputerNameW();
        const ScHandle scm(::OpenSCManagerW(nullptr, L"ServicesActive", kScmAccess));
        CHECK(scm.valid());
        if (!scm)
        {
            return;
        }
        rews::test::TempDir dir;
        const std::vector<std::wstring> missing = {L"NoSuchSvcXYZ-rews"};
        const std::vector<std::wstring> eventLog = {L"EventLog"};
        bool result = true;
        static_cast<void>(Capture(dir, stdout, [&] { result = Dispatch(scm.get(), 1, missing, L"psservice"); }));
        CHECK(!result);
        static_cast<void>(Capture(dir, stdout, [&] { result = Dispatch(scm.get(), 7, missing, L"psservice"); }));
        CHECK(!result);
        static_cast<void>(Capture(dir, stdout, [&] { result = Dispatch(scm.get(), 12, missing, L"psservice"); }));
        CHECK(!result);
        static_cast<void>(Capture(dir, stdout, [&] { result = Dispatch(scm.get(), 3, missing, L"psservice"); }));
        CHECK(!result);
        static_cast<void>(Capture(dir, stdout, [&] { result = Dispatch(scm.get(), 8, {}, L"psservice"); }));
        CHECK(!result); // depend without a name is usage
        std::string config;
        config = Capture(dir, stdout, [&] { result = Dispatch(scm.get(), 7, eventLog, L"psservice"); });
        CHECK(result && config.find("SERVICE_NAME: EventLog") != std::string::npos);
        config = Capture(dir, stdout, [&] { result = Dispatch(scm.get(), 1, eventLog, L"psservice"); });
        CHECK(result && config.find("SERVICE_NAME: EventLog") != std::string::npos);
    }

    void TestCommandLine()
    {
        CHECK(CommandCode(L"query") == 1);
        CHECK(CommandCode(L"stop") == 3);
        CHECK(CommandCode(L"restart") == 10);
        CHECK(CommandCode(L"security") == 12);
        CHECK(CommandCode(L"frobnicate") == 0);
    }
}

int main()
{
    rews::test::TempDir dir;
    CHECK(dir.ok());
    TestDacl(dir);
    TestAccountCache();
    TestClearLine(dir);
    TestExitStatus();
    TestCommandLine();
    return rews::test::Report("PsServiceTests");
}
