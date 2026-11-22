// LiveKdTests -- the dump-file creation, the symbol prompt and folder, and the
// debugger discovery of src\LiveKd (S-M3, S-M12, T-H3 local half).
//
// Nothing here takes a live dump or starts a debugger. CreateDumpFile is called
// on temp files only, and every file it makes is deleted through its handle,
// since the dump DACL keeps the test itself out afterwards.
#include <windows.h>
#include <aclapi.h>
#include <sddl.h>

#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "TempDir.h"
#include "check.h"

#include "LiveKd/Debugger.h"
#include "common/FileOut.h"

namespace
{
    using namespace livekd;

    [[nodiscard]] std::string Narrow(const std::filesystem::path& p)
    {
        return p.string();
    }

    void DropThroughHandle(HANDLE h)
    {
        FILE_DISPOSITION_INFO drop{};
        drop.DeleteFile = TRUE;
        static_cast<void>(SetFileInformationByHandle(h, FileDispositionInfo, &drop, sizeof(drop)));
    }

    // The DACL of an open file as SDDL.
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
        SECURITY_ATTRIBUTES sa{};
        PSECURITY_DESCRIPTOR sd = nullptr;
        CHECK(BuildDumpSecurity(sa, sd));

        // A new file: one link, the protected SYSTEM and Administrators DACL.
        const std::string fresh = Narrow(dir.path() / L"fresh.dmp");
        {
            const rews::UniqueFile f = CreateDumpFile(fresh, FILE_ATTRIBUTE_NORMAL, sa);
            CHECK(f.valid());
            if (f)
            {
                CHECK(DaclOf(f.get()) == L"D:PAI(A;;FA;;;SY)(A;;FA;;;BA)" ||
                      DaclOf(f.get()) == L"D:P(A;;FA;;;SY)(A;;FA;;;BA)");
                DropThroughHandle(f.get());
            }
        }

        // An existing file with an open DACL is replaced by a new one, not written into.
        const std::filesystem::path existing = dir.path() / L"existing.dmp";
        CHECK(rews::test::WriteAll(existing, std::string("old content")));
        {
            const rews::UniqueFile f = CreateDumpFile(Narrow(existing), FILE_ATTRIBUTE_NORMAL, sa);
            CHECK(f.valid());
            if (f)
            {
                LARGE_INTEGER size{};
                CHECK(GetFileSizeEx(f.get(), &size) && size.QuadPart == 0);
                CHECK(DaclOf(f.get()).rfind(L"D:P", 0) == 0);
                DropThroughHandle(f.get());
            }
        }

        // A hard link planted at the dump name: the file it shares stays as it was.
        const std::filesystem::path victim = dir.path() / L"victim.txt";
        const std::filesystem::path planted = dir.path() / L"planted.dmp";
        CHECK(rews::test::WriteAll(victim, std::string("victim bytes")));
        CHECK(CreateHardLinkW(planted.c_str(), victim.c_str(), nullptr) != FALSE);
        {
            const rews::UniqueFile f = CreateDumpFile(Narrow(planted), FILE_ATTRIBUTE_NORMAL, sa);
            CHECK(f.valid());
            if (f)
            {
                static_cast<void>(rews::WriteAll(f.get(), std::string_view("dump bytes")));
                DropThroughHandle(f.get());
            }
        }
        const std::vector<unsigned char> after = rews::test::ReadAll(victim);
        CHECK(std::string(after.begin(), after.end()) == "victim bytes");

        // A file symbolic link at the dump name, when this account may make one.
        const std::filesystem::path linkTarget = dir.path() / L"link-target.txt";
        const std::filesystem::path link = dir.path() / L"link.dmp";
        CHECK(rews::test::WriteAll(linkTarget, std::string("target bytes")));
        if (CreateSymbolicLinkW(link.c_str(), linkTarget.c_str(), SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE))
        {
            const rews::UniqueFile f = CreateDumpFile(Narrow(link), FILE_ATTRIBUTE_NORMAL, sa);
            CHECK(f.valid());
            if (f)
            {
                static_cast<void>(rews::WriteAll(f.get(), std::string_view("dump bytes")));
                DropThroughHandle(f.get());
            }
            const std::vector<unsigned char> t = rews::test::ReadAll(linkTarget);
            CHECK(std::string(t.begin(), t.end()) == "target bytes");
        }
        else
        {
            NOTE("symbolic link case skipped, error %lu (needs Developer Mode or the privilege)", GetLastError());
        }

        // A junction on the way to the dump: refused, nothing lands in its target.
        const std::filesystem::path real = dir.path() / L"real";
        const std::filesystem::path junction = dir.path() / L"junction";
        std::filesystem::create_directories(real);
        CHECK(MakeJunction(junction, real));
        CHECK(rews::PathHasLinkedDirectory((junction / L"x.dmp").wstring()));
        CHECK(rews::PathHasLinkedDirectory((junction / L"sub" / L"x.dmp").wstring()));
        CHECK(!rews::PathHasLinkedDirectory((real / L"x.dmp").wstring()));
        {
            const rews::UniqueFile f = CreateDumpFile(Narrow(junction / L"x.dmp"), FILE_ATTRIBUTE_NORMAL, sa);
            CHECK(!f.valid() && GetLastError() == ERROR_CANT_ACCESS_FILE);
        }
        CHECK(!std::filesystem::exists(real / L"x.dmp"));

        // A directory at the dump name is not removed.
        const std::filesystem::path folder = dir.path() / L"folder.dmp";
        std::filesystem::create_directories(folder);
        {
            const rews::UniqueFile f = CreateDumpFile(Narrow(folder), FILE_ATTRIBUTE_NORMAL, sa);
            CHECK(!f.valid());
        }
        CHECK(std::filesystem::is_directory(folder));

        std::error_code ec;
        std::filesystem::remove(junction, ec); // the link only
        LocalFree(sd);
    }

    [[nodiscard]] std::string Ask(const rews::test::TempDir& dir, const std::string& input, bool& accepted,
                                  std::string& prompt)
    {
        const std::filesystem::path in = dir.path() / L"stdin.txt";
        const std::filesystem::path out = dir.path() / L"stdout.txt";
        static_cast<void>(rews::test::WriteAll(in, input));
        FILE* fin = nullptr;
        FILE* fout = nullptr;
        std::string folder = "<unset>";
        accepted = false;
        if (_wfopen_s(&fin, in.c_str(), L"r") == 0 && _wfopen_s(&fout, out.c_str(), L"w") == 0)
        {
            accepted = AskSymbolFolder(fin, fout, folder);
        }
        if (fin != nullptr)
        {
            std::fclose(fin);
        }
        if (fout != nullptr)
        {
            std::fclose(fout);
        }
        const std::vector<unsigned char> text = rews::test::ReadAll(out);
        prompt.assign(text.begin(), text.end());
        return folder;
    }

    void TestSymbolPrompt(const rews::test::TempDir& dir)
    {
        bool accepted = false;
        std::string prompt;
        CHECK(Ask(dir, "y\n\n", accepted, prompt) == "C:\\ProgramData\\Symbols" && accepted);
        CHECK(prompt.find("(default is C:\\ProgramData\\Symbols): ") != std::string::npos);
        CHECK(Ask(dir, "y\nD:\\Sym Cache\n", accepted, prompt) == "D:\\Sym Cache" && accepted);
        // The line end of the first answer is not read as an empty second answer.
        CHECK(Ask(dir, "yes\r\nE:\\s\r\n", accepted, prompt) == "E:\\s" && accepted);
        static_cast<void>(Ask(dir, "n\n", accepted, prompt));
        CHECK(!accepted && prompt.find("Livekd will now exit.") != std::string::npos);
        static_cast<void>(Ask(dir, "", accepted, prompt));
        CHECK(!accepted);
        // Only a lower-case n declines, as in the original's fgetchar() == 'n'.
        static_cast<void>(Ask(dir, "N\n\n", accepted, prompt));
        CHECK(accepted);

        CHECK(SymbolPathFor("C:\\ProgramData\\Symbols") ==
              "srv*C:\\ProgramData\\Symbols*https://msdl.microsoft.com/download/symbols");
    }

    void TestSymbolFolder(const rews::test::TempDir& dir)
    {
        const std::filesystem::path made = dir.path() / L"symbols";
        CHECK(PrepareSymbolFolder(Narrow(made)));
        CHECK(std::filesystem::is_directory(made));
        {
            const rews::UniqueFile h(CreateFileW(made.c_str(), READ_CONTROL, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                                 OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr));
            CHECK(h.valid());
            if (h)
            {
                const std::wstring dacl = DaclOf(h.get());
                CHECK(dacl.rfind(L"D:P", 0) == 0);
                CHECK(dacl.find(L";;;SY)") != std::wstring::npos && dacl.find(L";;;BA)") != std::wstring::npos);
                CHECK(dacl.find(L";;;BU)") == std::wstring::npos && dacl.find(L";;;WD)") == std::wstring::npos);
            }
        }
        // The folder made by this user is accepted again.
        CHECK(PrepareSymbolFolder(Narrow(made)));

        // A junction in its place is refused.
        const std::filesystem::path real = dir.path() / L"symreal";
        const std::filesystem::path junction = dir.path() / L"symjunction";
        std::filesystem::create_directories(real);
        CHECK(MakeJunction(junction, real));
        CHECK(!PrepareSymbolFolder(Narrow(junction)));
        std::error_code ec;
        std::filesystem::remove(junction, ec);

        // A file in its place is refused.
        const std::filesystem::path file = dir.path() / L"symfile";
        CHECK(rews::test::WriteAll(file, std::string("x")));
        CHECK(!PrepareSymbolFolder(Narrow(file)));
    }

    // The current directory is never searched (S-H1, f158a8f). A kd.exe planted
    // there is not picked, whatever else is installed.
    void TestDiscovery(const rews::test::TempDir& dir)
    {
        const std::filesystem::path plant = dir.path() / L"plant";
        std::filesystem::create_directories(plant);
        CHECK(rews::test::WriteAll(plant / L"kd.exe", std::string("MZ marker")));
        wchar_t before[MAX_PATH] = {};
        CHECK(GetCurrentDirectoryW(MAX_PATH, before) != 0);
        CHECK(SetCurrentDirectoryW(plant.c_str()) != FALSE);
        std::string picked;
        const bool found = DiscoverDebugger("kd.exe", picked);
        CHECK(!found || picked.find(Narrow(plant)) == std::string::npos);
        CHECK(SetCurrentDirectoryW(before) != FALSE);
        NOTE("discovery found=%d picked=%s", found ? 1 : 0, picked.c_str());
    }

    void TestEula()
    {
        const rews::eula::Descriptor d = EulaDescriptor();
        CHECK(std::wstring(d.appKey) == L"Software\\Sysinternals\\LiveKd");
        CHECK(d.checks == rews::eula::Checks::SuiteAndApp);
        CHECK(d.view == KEY_WOW64_64KEY && !d.requireDword && d.record == rews::eula::Record::Always);
    }
}

int main()
{
    rews::test::TempDir dir;
    CHECK(dir.ok());
    TestCreateDumpFile(dir);
    TestSymbolPrompt(dir);
    TestSymbolFolder(dir);
    TestDiscovery(dir);
    TestEula();
    return rews::test::Report("LiveKdTests");
}
