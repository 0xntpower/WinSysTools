// ProcDumpTests -- the dump-file creation, the switch parse and the dump naming
// of src\ProcDump (S-M6, S-M21, S-L25).
//
// The unit part never dumps anything. "--fault <pidfile>" turns this exe into a
// throwaway target for integration.ps1: it writes its PID, waits, then raises an
// access violation with the error box turned off, so the -e trigger has something
// of ours to catch.
#include <windows.h>
#include <aclapi.h>
#include <sddl.h>

#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "TempDir.h"
#include "check.h"

#include "ProcDump/CommandLine.h"
#include "ProcDump/DumpWriter.h"
#include "common/FileOut.h"

namespace
{
    using namespace procdump;

    void DropThroughHandle(HANDLE h)
    {
        FILE_DISPOSITION_INFO drop{};
        drop.DeleteFile = TRUE;
        static_cast<void>(SetFileInformationByHandle(h, FileDispositionInfo, &drop, sizeof(drop)));
    }

    [[nodiscard]] std::wstring DaclOf(HANDLE h)
    {
        PSECURITY_DESCRIPTOR sd = nullptr;
        if (GetSecurityInfo(h, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr, nullptr, nullptr, nullptr, &sd) !=
            ERROR_SUCCESS)
        {
            return L"<none>";
        }
        LPWSTR text = nullptr;
        std::wstring out = L"<none>";
        if (ConvertSecurityDescriptorToStringSecurityDescriptorW(sd, SDDL_REVISION_1, DACL_SECURITY_INFORMATION, &text,
                                                                 nullptr))
        {
            out = text;
            LocalFree(text);
        }
        LocalFree(sd);
        return out;
    }

    [[nodiscard]] bool MakeJunction(const std::filesystem::path& link, const std::filesystem::path& target)
    {
        const std::wstring cmd = L"cmd.exe /d /c mklink /J " + rews::test::QuoteArg(link.wstring()) + L" " +
                                 rews::test::QuoteArg(target.wstring());
        return rews::test::RunChild(cmd, 10000) == 0 && std::filesystem::exists(link);
    }

    void TestCreateDumpFile(const rews::test::TempDir& dir)
    {
        // DACL: SYSTEM, Administrators and this account, protected (S-M21).
        const std::wstring sddl = DumpSddl();
        CHECK(sddl.rfind(L"D:P(A;;FA;;;SY)(A;;FA;;;BA)(A;;FA;;;S-1-", 0) == 0);

        const std::filesystem::path fresh = dir.path() / L"fresh.dmp";
        {
            const rews::UniqueFile f = CreateDumpFile(fresh.wstring(), false);
            CHECK(f.valid());
            if (f)
            {
                const std::wstring dacl = DaclOf(f.get());
                CHECK(dacl.rfind(L"D:P", 0) == 0 && dacl.find(L";;;BU)") == std::wstring::npos &&
                      dacl.find(L";;;WD)") == std::wstring::npos && dacl.find(L";;;AU)") == std::wstring::npos);
            }
        }
        // Without -o an existing name is never touched.
        CHECK(std::filesystem::exists(fresh));
        {
            const rews::UniqueFile f = CreateDumpFile(fresh.wstring(), false);
            CHECK(!f.valid() && GetLastError() == ERROR_FILE_EXISTS);
        }
        // With -o it is replaced by a new, empty file.
        {
            const rews::UniqueFile f = CreateDumpFile(fresh.wstring(), true);
            CHECK(f.valid());
            if (f)
            {
                DropThroughHandle(f.get());
            }
        }

        // A hard link planted at the name with -o: the file it shares stays as it was.
        const std::filesystem::path victim = dir.path() / L"victim.txt";
        const std::filesystem::path planted = dir.path() / L"planted.dmp";
        CHECK(rews::test::WriteAll(victim, std::string("victim bytes")));
        CHECK(CreateHardLinkW(planted.c_str(), victim.c_str(), nullptr) != FALSE);
        {
            const rews::UniqueFile f = CreateDumpFile(planted.wstring(), true);
            CHECK(f.valid());
            if (f)
            {
                static_cast<void>(rews::WriteAll(f.get(), std::string_view("dump bytes")));
                DropThroughHandle(f.get());
            }
        }
        const std::vector<unsigned char> after = rews::test::ReadAll(victim);
        CHECK(std::string(after.begin(), after.end()) == "victim bytes");
        // Without -o the planted link makes the create fail.
        CHECK(CreateHardLinkW(planted.c_str(), victim.c_str(), nullptr) != FALSE);
        {
            const rews::UniqueFile f = CreateDumpFile(planted.wstring(), false);
            CHECK(!f.valid());
        }

        // A junction on the way: refused, nothing lands in its target. A relative
        // path is checked after it is made full.
        const std::filesystem::path real = dir.path() / L"real";
        const std::filesystem::path junction = dir.path() / L"junction";
        std::filesystem::create_directories(real);
        CHECK(MakeJunction(junction, real));
        CHECK(rews::PathHasLinkedDirectory((junction / L"x.dmp").wstring()));
        CHECK(!rews::PathHasLinkedDirectory((real / L"x.dmp").wstring()));
        {
            const rews::UniqueFile f = CreateDumpFile((junction / L"x.dmp").wstring(), false);
            CHECK(!f.valid() && GetLastError() == ERROR_CANT_ACCESS_FILE);
        }
        wchar_t before[MAX_PATH] = {};
        CHECK(GetCurrentDirectoryW(MAX_PATH, before) != 0);
        CHECK(SetCurrentDirectoryW(dir.path().c_str()) != FALSE);
        {
            const rews::UniqueFile f = CreateDumpFile(L"junction\\y.dmp", true);
            CHECK(!f.valid() && GetLastError() == ERROR_CANT_ACCESS_FILE);
        }
        CHECK(SetCurrentDirectoryW(before) != FALSE);
        CHECK(!std::filesystem::exists(real / L"x.dmp") && !std::filesystem::exists(real / L"y.dmp"));
        std::error_code ec;
        std::filesystem::remove(junction, ec);
    }

    [[nodiscard]] bool Parse(std::vector<std::wstring> args, Config& cfg)
    {
        args.insert(args.begin(), L"procdump");
        std::vector<wchar_t*> argv;
        for (std::wstring& a : args)
        {
            argv.push_back(a.data());
        }
        argv.push_back(nullptr);
        return ParseArgs(static_cast<int>(args.size()), argv.data(), cfg);
    }

    void TestParse()
    {
        Config a;
        CHECK(Parse({L"-ma", L"1234"}, a) && a.type == DumpType::Full && a.target == L"1234");
        Config b;
        CHECK(Parse({L"-mc", L"2", L"-o", L"notepad", L"out.dmp"}, b) && b.type == DumpType::Custom &&
              b.customMask == 2 && b.overwrite && b.dumpArg == L"out.dmp");
        // -md is not reproduced, so it is a usage error (S-L25).
        Config c;
        CHECK(!Parse({L"-md", L"cb.dll", L"1234"}, c));
        Config d;
        CHECK(!Parse({L"-x", L"1234"}, d));
        Config e;
        CHECK(Parse({L"-e", L"1", L"-mm", L"1234"}, e) && e.onException && e.firstChance);
    }

    void TestNaming()
    {
        Target t;
        t.pid = 4242;
        t.name = L"ping.exe";
        Config cfg;
        cfg.hasDumpArg = true;
        cfg.dumpArg = L"PROCESSNAME_PID_EXCEPTIONCODE";
        CHECK(BuildDumpPath(cfg, t, 0xC0000005) == L"ping.exe_4242_C0000005.dmp");
        cfg.dumpArg = L"name.DMP";
        CHECK(BuildDumpPath(cfg, t, 0) == L"name.DMP");
    }

    void TestEula()
    {
        const rews::eula::Descriptor d = EulaDescriptor();
        CHECK(std::wstring(d.appKey) == L"Software\\Sysinternals\\ProcDump");
        CHECK(d.checks == rews::eula::Checks::SuiteAndApp && d.view == KEY_WOW64_64KEY && !d.requireDword);
    }

    // The throwaway target for the -e case.
    int Fault(const wchar_t* pidFile)
    {
        SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
        const std::string pid = std::to_string(GetCurrentProcessId());
        static_cast<void>(rews::test::WriteAll(pidFile, pid));
        Sleep(4000);
        RaiseException(EXCEPTION_ACCESS_VIOLATION, EXCEPTION_NONCONTINUABLE, 0, nullptr); // what -e catches
        return 0;
    }
}

int wmain(int argc, wchar_t** argv)
{
    if (argc == 3 && std::wstring(argv[1]) == L"--fault")
    {
        return Fault(argv[2]);
    }
    rews::test::TempDir dir;
    CHECK(dir.ok());
    TestCreateDumpFile(dir);
    TestParse();
    TestNaming();
    TestEula();
    return rews::test::Report("ProcDumpTests");
}
