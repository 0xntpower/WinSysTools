// FrameworkTests -- checks the helpers in tests\common against answers from
// outside them, so a group test that leans on an oracle leans on a proven one.
//
//   check.h          RunChild exit codes and the timeout path
//   GuardedBuffer.h  the last byte reads, one past it faults
//   TempDir.h        write, read back, removed on scope exit, FixturePath
//   Oracles.h        FIPS DES vector through CNG, RFC 4648 Base64 vectors,
//                    a DPAPI seal read back with its "psw" description
//   ExportChecks.h   good and bad XML, JSON and CSV, cp1252 best fit
//
// The exe also runs as its own child with --fault (reads one byte past a
// GuardedBuffer) or --hang (sleeps past the RunChild timeout).
#include <windows.h>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>
#include "check.h"
#include "ExportChecks.h"
#include "GuardedBuffer.h"
#include "Oracles.h"
#include "TempDir.h"

namespace
{
    constexpr DWORD kChildTimeoutMs = 30000;
    constexpr DWORD kHangTimeoutMs = 500;

    [[nodiscard]] std::vector<uint8_t> FromHex(std::wstring_view hex)
    {
        std::vector<uint8_t> out;
        for (size_t i = 0; i + 1 < hex.size(); i += 2)
        {
            out.push_back(static_cast<uint8_t>(std::stoul(std::wstring(hex.substr(i, 2)), nullptr, 16)));
        }
        return out;
    }

    int ChildFault()
    {
        const std::vector<unsigned char> bytes = {1, 2, 3};
        const rews::test::GuardedBuffer g(bytes);
        const volatile unsigned char* p = g.data();
        return p[g.size()];
    }

    void TestRunChild()
    {
        const std::wstring self = rews::test::QuoteArg(rews::test::SelfPath());
        const DWORD fault = rews::test::RunChild(self + L" --fault", kChildTimeoutMs);
        NOTE("--fault child exit 0x%08lX", static_cast<unsigned long>(fault));
        CHECK(fault != 0 && fault != rews::test::kRunChildTimeout && fault != rews::test::kRunChildFailed);
        CHECK(rews::test::RunChild(self + L" --hang", kHangTimeoutMs) == rews::test::kRunChildTimeout);
        CHECK(rews::test::RunChild(L"rews-no-such-program.exe", kHangTimeoutMs) == rews::test::kRunChildFailed);
        CHECK(rews::test::QuoteArg(L"a b") == L"\"a b\"");
        CHECK(rews::test::QuoteArg(L"x\\\"y") == L"\"x\\\\\\\"y\"");
    }

    void TestGuardedBuffer()
    {
        const std::vector<unsigned char> bytes = {0xAA, 0xBB, 0xCC};
        const rews::test::GuardedBuffer g(bytes);
        CHECK(g.ok() && g.size() == 3 && g.data()[2] == 0xCC);
        const rews::test::GuardedBuffer empty(std::span<const unsigned char>{});
        CHECK(empty.ok() && empty.size() == 0);
        MEMORY_BASIC_INFORMATION mbi{};
        CHECK(::VirtualQuery(g.data() + g.size(), &mbi, sizeof(mbi)) != 0 && mbi.Protect == PAGE_NOACCESS);
    }

    void TestTempDir()
    {
        std::filesystem::path where;
        {
            const rews::test::TempDir t;
            CHECK(t.ok());
            where = t.path();
            const std::filesystem::path f = t.Write(L"a.bin", std::string_view("\x00\x01x", 3));
            CHECK(!f.empty());
            const std::vector<unsigned char> back = rews::test::ReadAll(f);
            CHECK(back.size() == 3 && back[0] == 0 && back[1] == 1 && back[2] == 'x');
        }
        CHECK(!where.empty() && !std::filesystem::exists(where));
        CHECK(std::filesystem::exists(rews::test::FixturePath(L"..\\common\\check.h")));
    }

    void TestOracles()
    {
        const uint8_t key[8] = {0x13, 0x34, 0x57, 0x79, 0x9B, 0xBC, 0xDF, 0xF1};
        const uint8_t plain[8] = {0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF};
        const uint8_t cipher[8] = {0x85, 0xE8, 0x13, 0x54, 0x0F, 0x0A, 0xB4, 0x05};
        uint8_t out[8] = {};
        CHECK(rews::oracle::DesEcb(key, plain, out, false) && std::memcmp(out, cipher, 8) == 0);
        CHECK(rews::oracle::DesEcb(key, cipher, out, true) && std::memcmp(out, plain, 8) == 0);

        const char* rfc[][2] = {{"Zg==", "f"}, {"Zm8=", "fo"}, {"Zm9v", "foo"}, {"Zm9vYg==", "foob"},
                                {"Zm9vYmE=", "fooba"}, {"Zm9vYmFy", "foobar"}};
        for (const auto& v : rfc)
        {
            std::string decoded;
            CHECK(rews::oracle::Base64Decode(v[0], decoded) && decoded == v[1]);
            CHECK(rews::oracle::Base64Encode(v[1]) == v[0]);
        }
        std::string junk;
        CHECK(!rews::oracle::Base64Decode("!!!!", junk));

        const std::wstring invented = L"Synthetic-Only-42";
        const std::wstring hex = rews::oracle::SealRdpPasswordHex(invented);
        CHECK(hex.size() > 64);
        std::vector<uint8_t> back;
        std::wstring description;
        CHECK(rews::oracle::Unseal(FromHex(hex), back, &description));
        CHECK(description == L"psw");
        CHECK(back.size() == invented.size() * sizeof(wchar_t) &&
              std::memcmp(back.data(), invented.data(), back.size()) == 0);
    }

    void TestExportChecks()
    {
        using namespace rews::exports;
        std::wstring why;
        CHECK(XmlParsesStrictly("<?xml version=\"1.0\"  encoding=\"ISO-8859-1\" ?>\r\n<a><b>x &amp; \xE9</b></a>\r\n", &why));
        CHECK(XmlParsesStrictly("<?xml version=\"1.0\" encoding=\"UTF-8\"?><a>\xC3\xA9</a>"));
        CHECK(!XmlParsesStrictly("<?xml version=\"1.0\"?><!DOCTYPE a [<!ENTITY e \"x\">]><a>&e;</a>", &why));
        NOTE("DTD rejected with %ls", why.c_str());
        CHECK(!XmlParsesStrictly("<a>\x01</a>"));
        CHECK(!XmlParsesStrictly("<a>&#x1;</a>"));
        CHECK(!XmlParsesStrictly("<a><x-inj></a>"));
        CHECK(!XmlParsesStrictly("<a>a & b</a>"));

        CHECK(JsonParsesStrictly(L"{\"a\":\"b\\\\c\\u0001\",\"n\":[1,2.5,-3e2,true,null]}"));
        CHECK(!JsonParsesStrictly(L"{\"a\":\"\\q\"}"));
        CHECK(!JsonParsesStrictly(L"{\"a\":\"\x0001\"}"));
        CHECK(!JsonParsesStrictly(L"{'a':1}"));
        CHECK(!JsonParsesStrictly(L"{\"a\":\"back\\slash\"}"));

        const std::vector<std::string> cells = CsvFormulaCells("a,\"=1\",b\r\n\"x\"\"=y\",+2,\"multi\r\nline\",@z\r\n-3");
        CHECK(cells.size() == 4);
        CHECK(cells.size() == 4 && cells[0] == "=1" && cells[1] == "+2" && cells[2] == "@z" && cells[3] == "-3");
        CHECK(CsvFormulaCells(std::string_view("\0,a", 3)).empty());
        CHECK(CsvFormulaCells("x\t=y", '\t').size() == 1);

        CHECK(HasRawMarkup(std::string_view("..<x-inj a=\"1\">")));
        CHECK(!HasRawMarkup(std::string_view("&lt;x-inj&gt;")));
        CHECK(HasRawMarkup(L"<x-inj>"));
        CHECK(NarrowAnsi(L"\uFF1Cx-inj\uFF1E", 1252) == "<x-inj>");
        CHECK(NarrowAnsi(L"\uFF1Cx-inj\uFF1E", 1252, true) == "?x-inj?");
        NOTE("ANSI code page %u", ::GetACP());
    }
}

int wmain(int argc, wchar_t** argv)
{
    if (argc > 1 && std::wstring_view(argv[1]) == L"--fault")
    {
        return ChildFault();
    }
    if (argc > 1 && std::wstring_view(argv[1]) == L"--hang")
    {
        ::Sleep(INFINITE);
        return 0;
    }
    TestRunChild();
    TestGuardedBuffer();
    TestTempDir();
    TestOracles();
    TestExportChecks();
    return rews::test::Report("FrameworkTests");
}
