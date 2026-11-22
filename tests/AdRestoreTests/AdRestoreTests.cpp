// AdRestoreTests -- the search filter escaping, the console masking and the EULA
// keys of src\AdRestore (S-L36, S-L8, A-M3). This box is not domain joined, so
// nothing here binds a directory.
//
// AdRestore is one file with its helpers in an anonymous namespace, so the file
// is compiled into this one with its wmain renamed. The tool itself is unchanged.
#define wmain AdRestoreWmain
#include "AdRestore/AdRestore.cpp"
#undef wmain

#include <fcntl.h>
#include <io.h>

#include <filesystem>
#include <vector>

#include "TempDir.h"
#include "check.h"

namespace
{
    template <class Fn>
    [[nodiscard]] std::wstring CaptureWide(const rews::test::TempDir& dir, Fn fn)
    {
        const std::filesystem::path out = dir.path() / L"stdout.txt";
        std::fflush(stdout);
        const int saved = _dup(_fileno(stdout));
        FILE* f = nullptr;
        if (saved < 0 || _wfreopen_s(&f, out.c_str(), L"w", stdout) != 0)
        {
            return L"<capture failed>";
        }
        fn();
        std::fflush(stdout);
        const bool restored = _dup2(saved, _fileno(stdout)) == 0;
        _close(saved);
        if (!restored)
        {
            return L"<restore failed>";
        }
        const std::vector<unsigned char> bytes = rews::test::ReadAll(out);
        return std::wstring(bytes.begin(), bytes.end()); // ASCII text, one byte per character
    }
}

int main()
{
    // RFC 4515 section 4 examples, plus the wildcard that stays.
    CHECK(EscapeFilterValue(L"Parens R Us (for all your parenthetical needs)") ==
          L"Parens R Us \\28for all your parenthetical needs\\29");
    CHECK(EscapeFilterValue(L"C:\\MyFile") == L"C:\\5cMyFile");
    CHECK(EscapeFilterValue(L"comp") == L"comp");
    CHECK(EscapeFilterValue(L"a*b") == L"a*b");
    CHECK(EscapeFilterValue(L"x)(objectClass=*") == L"x\\29\\28objectClass=*");
    CHECK(EscapeFilterValue(L"") == L"");
    const std::wstring longText(5000, L'(');
    CHECK(EscapeFilterValue(longText.c_str()).size() == 15000);

    rews::test::TempDir dir;
    CHECK(dir.ok());
    CHECK(CaptureWide(dir, [] { OutText(L"cn\x1b[2Jx\ttab\x07"); }) == L"cn.[2Jx\ttab.");
    CHECK(CaptureWide(dir, [] { OutText(nullptr); }).empty());

    const rews::eula::Descriptor d = EulaDescriptor();
    CHECK(std::wstring(d.appKey) == L"Software\\Sysinternals\\AdRestore");
    CHECK(d.checks == rews::eula::Checks::SuiteAndApp && d.view == KEY_WOW64_64KEY && !d.requireDword &&
          d.record == rews::eula::Record::Always);
    return rews::test::Report("AdRestoreTests");
}
