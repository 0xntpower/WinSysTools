// CommonTests.cpp -- checks for the shared units in src\common.
//
// Every unit is exercised with ordinary input, with hostile input where it
// parses or escapes data, and with known answers from outside the code: the CRT
// formatter for FormatW, ExpandEnvironmentStringsW and the old per-tool RegKey
// logic for RegKey, WideCharToMultiByte for the UTF-8 writer. Registry checks
// use a throwaway key under HKCU\Software that the test creates and deletes.
// The clipboard is never written, because the hidden desktop quietrun uses
// shares the user's clipboard.
#include <windows.h>

#include "common/AnsiArgs.h"
#include "common/ByteReader.h"
#include "common/CfgIni.h"
#include "common/Clipboard.h"
#include "common/ComInit.h"
#include "common/Escape.h"
#include "common/Eula.h"
#include "common/FileOut.h"
#include "common/Format.h"
#include "common/NtDefs.h"
#include "common/PsTools.h"
#include "common/RegKey.h"
#include "common/ScanResult.h"
#include "common/UniqueHandle.h"
#include "common/Wipe.h"
#include "common/WorkerPost.h"

#include "check.h"
#include "GuardedBuffer.h"
#include "TempDir.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#pragma comment(lib, "version.lib")

void TestWtlUnits();          // WtlUnits.cpp
int WtlPermissiveCompiled();  // WtlUnitsPermissive.cpp

namespace
{
    constexpr size_t kMax = (std::numeric_limits<size_t>::max)();

    std::wstring TestRegRoot()
    {
        return L"Software\\rews-CommonTests-" + std::to_wstring(::GetCurrentProcessId());
    }

    // ---- ByteReader ---------------------------------------------------------

    void TestByteReader()
    {
        const rews::ByteReader empty;
        CHECK(empty.Size() == 0);
        CHECK(!empty.At<std::uint8_t>(0));
        CHECK(empty.Slice(0, 0).has_value() && empty.Slice(0, 0)->empty());
        CHECK(empty.From(0).has_value());
        CHECK(!empty.From(1));
        CHECK(rews::ByteReader(nullptr, 0).Size() == 0);
        CHECK(rews::ByteReader(nullptr, 16).Size() == 0);

        const unsigned char raw[] = {0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08};
        const rews::test::GuardedBuffer guarded{std::span<const unsigned char>(raw)};
        CHECK(guarded.ok());
        const rews::ByteReader r(guarded.data(), guarded.size());
        CHECK(r.Size() == 8);
        CHECK(r.At<std::uint32_t>(0) == 0x04030201u);
        CHECK(r.At<std::uint32_t>(4) == 0x08070605u);
        CHECK(r.At<std::uint32_t>(3) == 0x07060504u); // unaligned
        CHECK(r.At<std::uint64_t>(0) == 0x0807060504030201ull);
        CHECK(r.At<std::uint8_t>(7) == 0x08);
        // Every read that would cross the end, including the wrap-around offsets.
        CHECK(!r.At<std::uint32_t>(5));
        CHECK(!r.At<std::uint8_t>(8));
        CHECK(!r.At<std::uint64_t>(1));
        CHECK(!r.At<std::uint32_t>(kMax));
        CHECK(!r.At<std::uint32_t>(kMax - 1));
        CHECK(!r.At<std::uint32_t>(kMax - 3));
        CHECK(r.Slice(2, 6).has_value() && r.Slice(2, 6)->size() == 6);
        CHECK(!r.Slice(2, 7));
        CHECK(r.Slice(8, 0).has_value());
        CHECK(!r.Slice(9, 0));
        CHECK(!r.Slice(4, kMax));
        CHECK(!r.Slice(kMax, 1));
        CHECK(!r.Slice(kMax, kMax));
        CHECK(r.From(8).has_value() && r.From(8)->empty());
        CHECK(!r.From(9));
        CHECK(!r.From(kMax));

        // A hostile icon group: the count says 0xFFFF entries of 14 bytes, the
        // resource holds two. The loop must stop at the end without touching the
        // guard page after the buffer.
        std::vector<unsigned char> grp(6 + 2 * 14, 0);
        grp[4] = 0xFF;
        grp[5] = 0xFF;
        grp[6 + 8] = 0x10;
        grp[6 + 14 + 8] = 0x20;
        const rews::test::GuardedBuffer hostile{std::span<const unsigned char>(grp)};
        const rews::ByteReader g(hostile.data(), hostile.size());
        const auto count = g.At<std::uint16_t>(4);
        CHECK(count == 0xFFFF);
        std::uint32_t total = 0;
        int entries = 0;
        for (std::uint32_t i = 0; count && i < *count; ++i)
        {
            const auto bytes = g.At<std::uint32_t>(6 + std::size_t{i} * 14 + 8);
            if (!bytes)
            {
                break;
            }
            total += *bytes;
            ++entries;
        }
        CHECK(entries == 2);
        CHECK(total == 0x30);

        // A record whose length field points outside the page.
        const rews::ByteReader page(raw, sizeof(raw));
        const auto len = page.At<std::uint32_t>(0); // 0x04030201, far past the end
        CHECK(len.has_value() && !page.Slice(0, *len));
        const auto rec = page.Slice(0, 6);
        CHECK(rec.has_value());
        const rews::ByteReader inner{*rec};
        CHECK(!inner.At<std::uint32_t>(4)); // inside the page but outside the record
    }

    // ---- Escape ---------------------------------------------------------------

    void TestEscape()
    {
        using rews::Controls;
        using rews::Quotes;
        CHECK(rews::EscapeHtml(L"a<b>&\"c\"", Quotes::Keep) == L"a&lt;b&gt;&amp;\"c\"");
        CHECK(rews::EscapeHtml(L"a<b>&\"c\"", Quotes::Escape) == L"a&lt;b&gt;&amp;&quot;c&quot;");
        CHECK(rews::EscapeHtml(std::string_view("a<\"b"), Quotes::Escape) == "a&lt;&quot;b");
        CHECK(rews::EscapeHtml(L"", Quotes::Escape).empty());
        CHECK(rews::EscapeHtml(L"\r\n\t", Quotes::Keep) == L"\r\n\t");

        // S-M18: a task description that breaks out of href without < > or &.
        const std::wstring attr = rews::EscapeHtmlAttr(L"http://x\" autofocus onfocus=\"fetch('//e')");
        CHECK(attr.find(L'"') == std::wstring::npos);
        CHECK(attr == L"http://x&quot; autofocus onfocus=&quot;fetch('//e')");

        // S-L10: C0 controls dropped except tab, CR and LF. DEL and C1 stay.
        const std::wstring c0 = std::wstring(L"a") + L'\0' + L"\x01\x08\x0B\x0C\x1F\tb\r\n\x7F\x85<";
        CHECK(rews::EscapeXml(c0, Quotes::Keep, Controls::DropC0) == L"a\tb\r\n\x7F\x85&lt;");
        CHECK(rews::EscapeXml(c0, Quotes::Keep, Controls::Keep) == std::wstring(L"a") + L'\0' + L"\x01\x08\x0B\x0C\x1F\tb\r\n\x7F\x85&lt;");
        CHECK(rews::EscapeXml(std::string_view("x\x02y\"", 4), Quotes::Escape, Controls::DropC0) == "xy&quot;");

        // CSV as the copies do it, with no formula prefix (S-L9, by design).
        CHECK(rews::CsvField(L"plain") == L"plain");
        CHECK(rews::CsvField(L"a,b") == L"\"a,b\"");
        CHECK(rews::CsvField(L"a\"b") == L"\"a\"\"b\"");
        CHECK(rews::CsvField(L"a\nb") == L"\"a\nb\"");
        CHECK(rews::CsvField(L"a\rb") == L"\"a\rb\"");
        CHECK(rews::CsvField(L"=1+1") == L"=1+1");
        CHECK(rews::CsvField(L"\"") == L"\"\"\"\"");
        CHECK(rews::CsvField(std::string_view("x,\"y\"")) == "\"x,\"\"y\"\"\"");

        // S-M16: fullwidth < and > best-fit to real markup under cp1252. Escaping
        // the UTF-16 first lets them through, narrowing first catches them.
        const std::wstring fullwidth = L"\xFF1Cimg src=x onerror=a\xFF1E";
        const std::string wrongOrder = rews::ToAnsi(rews::EscapeHtml(fullwidth, Quotes::Keep), 1252,
                                                    rews::AnsiMapping::BestFit);
        CHECK(wrongOrder.find('<') != std::string::npos); // the flaw S-M16 describes
        const std::string fixed = rews::EscapeHtmlAnsi(fullwidth, 1252, Quotes::Keep);
        CHECK(fixed.find('<') == std::string::npos && fixed.find('>') == std::string::npos);
        CHECK(fixed == "&lt;img src=x onerror=a&gt;");
        CHECK(rews::ToAnsi(fullwidth, 1252, rews::AnsiMapping::Strict) == "?img src=x onerror=a?");
        CHECK(rews::ToAnsi(L"caf\xE9", 1252, rews::AnsiMapping::BestFit) == "caf\xE9");
        CHECK(rews::ToAnsi(L"caf\xE9", 1252, rews::AnsiMapping::Strict) == "caf\xE9");
        CHECK(rews::CsvFieldAnsi(L"a\xFF0C" L"b", 1252) == "\"a,b\""); // fullwidth comma
        CHECK(rews::EscapeXmlAnsi(L"\xFF02q\xFF02", 1252, Quotes::Escape, rews::Controls::DropC0) == "&quot;q&quot;");
        CHECK(rews::ToAnsi(L"", 1252, rews::AnsiMapping::Strict).empty());
        CHECK(rews::ToAnsi(L"\xD83D\xDE00", CP_UTF8, rews::AnsiMapping::Strict) == "\xF0\x9F\x98\x80");

        // A large hostile cell.
        const std::wstring big(1 << 20, L'<');
        const std::wstring bigOut = rews::EscapeHtml(big, Quotes::Escape);
        CHECK(bigOut.size() == big.size() * 4);
    }

    // ---- Format -----------------------------------------------------------------

#define KAT_W(...)                                                                                                    \
    do                                                                                                                \
    {                                                                                                                 \
        std::vector<wchar_t> ref_(8192);                                                                              \
        const int n_ = ::swprintf_s(ref_.data(), ref_.size(), __VA_ARGS__);                                           \
        CHECK(n_ >= 0);                                                                                               \
        CHECK(rews::FormatW(__VA_ARGS__) == std::wstring(ref_.data(), n_ < 0 ? 0 : static_cast<size_t>(n_)));        \
    } while (false)

#define KAT_A(...)                                                                                                    \
    do                                                                                                                \
    {                                                                                                                 \
        std::vector<char> ref_(8192);                                                                                 \
        const int n_ = ::sprintf_s(ref_.data(), ref_.size(), __VA_ARGS__);                                            \
        CHECK(n_ >= 0);                                                                                               \
        CHECK(rews::FormatA(__VA_ARGS__) == std::string(ref_.data(), n_ < 0 ? 0 : static_cast<size_t>(n_)));         \
    } while (false)

    void TestFormat()
    {
        const unsigned long long big = 18446744073709551615ull;
        const void* const ptr = &big;
        KAT_W(L"%d %i %u", -5, 42, 4000000000u);
        KAT_W(L"%08lX|%lu|%ld", 0xBEEFul, 123456789ul, -7l);
        KAT_W(L"%I64u %llu %I64X %lld", big, big, big, -1ll);
        KAT_W(L"%s|%-10s|%10s|%.2s", L"abc", L"left", L"right", L"truncate");
        KAT_W(L"%S %hs %ls", "narrow", "hs", L"ls");
        KAT_W(L"%c%C%c", L'W', 'n', L'\x05D0');
        KAT_W(L"%f", 1e300);
        KAT_W(L"%.3f %e %g %G %a", 3.14159, 12345.678, 0.0001, 1e20, 1.0);
        KAT_W(L"%5.1f%%", 99.95);
        KAT_W(L"%*d|%-*d|%.*f", 6, 42, 6, 42, 2, 2.5);
        KAT_W(L"%p", ptr);
        KAT_W(L"%x %X %o %#x %#o", 255, 255, 8, 255, 8);
        KAT_W(L"%hd %hu", static_cast<short>(-1), static_cast<unsigned short>(65535));
        KAT_W(L"%zu %Iu", size_t{7}, size_t{8});
        KAT_W(L"%04d-%02d-%02d %02d:%02d:%02d", 2026, 11, 22, 13, 5, 9);
        KAT_W(L"no specifiers");
        KAT_A("%d %s %S %hs %ls", 1, "s", L"S", "hs", L"ls");
        KAT_A("%f %08lX", 1e300, 0xDEADul);

        CHECK(rews::FormatW(L"%s", L"").empty());
        CHECK(rews::FormatW(L"").empty());
        CHECK(rews::FormatA("%s", "").empty());
        CHECK(rews::FormatW(L"%f", 1e300).size() > 300);

        // Past wsprintfW's 1,024-character ceiling.
        const std::wstring longArg(5000, L'x');
        const std::wstring longOut = rews::FormatW(L"[%s]", longArg.c_str());
        CHECK(longOut.size() == 5002 && longOut.front() == L'[' && longOut.back() == L']');

        // wsprintfW and the CRT agree on the integer and string specifiers the
        // tools pass to wsprintfW today, so moving a call site changes no byte.
        wchar_t ws[1025] = {};
#pragma warning(suppress : 28719)
        const int wn = ::wsprintfW(ws, L"%08lX %lu %s %d %u %c %ld %x", 0xBEEFul, 42ul, L"str", -3, 7u, L'q', -9l, 0xabc);
        CHECK(wn > 0);
        CHECK(rews::FormatW(L"%08lX %lu %s %d %u %c %ld %x", 0xBEEFul, 42ul, L"str", -3, 7u, L'q', -9l, 0xabc) == ws);
    }

    // ---- AnsiArgs ---------------------------------------------------------------

    std::vector<std::string> g_seenArgs;
    bool g_ansiMainCalled = false;

    int CaptureMain(int argc, char** argv)
    {
        g_ansiMainCalled = true;
        g_seenArgs.assign(argv, argv + argc);
        return argv[argc] == nullptr ? 42 : 43;
    }

    void TestAnsiArgs()
    {
        wchar_t a0[] = L"prog.exe";
        wchar_t a1[] = L"-u";
        wchar_t a2[] = L"plain arg";
        wchar_t* av[] = {a0, a1, a2, nullptr};
        g_ansiMainCalled = false;
        CHECK(rews::RunAnsiMain(3, av, CaptureMain) == 42);
        CHECK(g_ansiMainCalled);
        CHECK(g_seenArgs == (std::vector<std::string>{"prog.exe", "-u", "plain arg"}));

        wchar_t e0[] = L"prog.exe";
        wchar_t* ev[] = {e0, nullptr};
        CHECK(rews::RunAnsiMain(1, ev, CaptureMain) == 42);
        CHECK(g_seenArgs.size() == 1);

        const UINT acp = ::GetACP();
        NOTE("ANSI code page %u", acp);
        if (acp != CP_UTF8)
        {
            // WorstFit: a fullwidth quote best-fits to '"' and splits arguments.
            wchar_t h1[] = L"x\xFF02 -p evil";
            wchar_t* hv[] = {a0, h1, nullptr};
            g_ansiMainCalled = false;
            CHECK(rews::RunAnsiMain(2, hv, CaptureMain) == 1);
            CHECK(!g_ansiMainCalled);

            // argv[0] is narrowed with '?' instead of refused.
            wchar_t p0[] = L"C:\\dir\xFF02\\prog.exe";
            wchar_t* pv[] = {p0, a1, nullptr};
            g_ansiMainCalled = false;
            CHECK(rews::RunAnsiMain(2, pv, CaptureMain) == 42);
            CHECK(g_ansiMainCalled && g_seenArgs.size() == 2 && g_seenArgs[0] == "C:\\dir?\\prog.exe");
        }
        // An unpaired surrogate never has an exact mapping.
        wchar_t s1[] = L"bad\xD800";
        wchar_t* sv[] = {a0, s1, nullptr};
        g_ansiMainCalled = false;
        CHECK(rews::RunAnsiMain(2, sv, CaptureMain) == 1);
        CHECK(!g_ansiMainCalled);
    }

    // ---- RegKey -----------------------------------------------------------------

    // The old per-tool logic (MIMEView's queryString and queryDword, rdpv's
    // without expansion or REG_BINARY), kept here as the oracle the shared
    // class must match.
    std::optional<std::wstring> OldQueryString(HKEY key, const std::wstring& name, bool expand)
    {
        DWORD type = 0;
        DWORD bytes = 0;
        if (::RegQueryValueExW(key, name.c_str(), nullptr, &type, nullptr, &bytes) != ERROR_SUCCESS)
        {
            return std::nullopt;
        }
        if (type != REG_SZ && type != REG_EXPAND_SZ)
        {
            return std::nullopt;
        }
        std::wstring buf(bytes / sizeof(wchar_t) + 1, L'\0');
        DWORD cb = static_cast<DWORD>(buf.size() * sizeof(wchar_t));
        if (::RegQueryValueExW(key, name.c_str(), nullptr, &type, reinterpret_cast<LPBYTE>(buf.data()), &cb) !=
            ERROR_SUCCESS)
        {
            return std::nullopt;
        }
        buf.resize(wcslen(buf.c_str()));
        if (expand && type == REG_EXPAND_SZ && !buf.empty())
        {
            const DWORD need = ::ExpandEnvironmentStringsW(buf.c_str(), nullptr, 0);
            if (need)
            {
                std::wstring exp(need, L'\0');
                ::ExpandEnvironmentStringsW(buf.c_str(), exp.data(), need);
                exp.resize(need - 1);
                return exp;
            }
        }
        return buf;
    }

    std::optional<DWORD> OldQueryDword(HKEY key, const std::wstring& name, bool allowBinary)
    {
        DWORD type = 0;
        DWORD value = 0;
        DWORD cb = sizeof(value);
        if (::RegQueryValueExW(key, name.c_str(), nullptr, &type, reinterpret_cast<LPBYTE>(&value), &cb) !=
            ERROR_SUCCESS)
        {
            return std::nullopt;
        }
        if (type != REG_DWORD && !(allowBinary && type == REG_BINARY))
        {
            return std::nullopt;
        }
        return value;
    }

    bool SetRaw(HKEY key, const wchar_t* name, DWORD type, const void* data, DWORD bytes)
    {
        return ::RegSetValueExW(key, name, 0, type, static_cast<const BYTE*>(data), bytes) == ERROR_SUCCESS;
    }

    void TestRegKey()
    {
        const std::wstring root = TestRegRoot();
        rews::RegKey k;
        CHECK(!k.valid());
        CHECK(!k.queryString(L"x", rews::ExpandSz::Keep));
        if (!k.create(HKEY_CURRENT_USER, root))
        {
            CHECK(false);
            return;
        }
        const HKEY h = k.get();
        const wchar_t sz[] = L"hello";
        const wchar_t ex[] = L"%SystemRoot%\\x";
        const wchar_t exEmpty[] = L"";
        const wchar_t nul[] = L"ab\0cd";
        const wchar_t multi[] = L"one\0two\0";
        const wchar_t unterminated[] = {L'u', L'n', L't'};
        const DWORD dw = 7;
        const unsigned char bin2[] = {0x34, 0x12};
        const unsigned char bin4[] = {0x78, 0x56, 0x34, 0x12};
        const unsigned char bin8[] = {1, 2, 3, 4, 5, 6, 7, 8};
        const unsigned long long qw = 0x1122334455667788ull;
        CHECK(SetRaw(h, L"sz", REG_SZ, sz, sizeof(sz)));
        CHECK(SetRaw(h, L"ex", REG_EXPAND_SZ, ex, sizeof(ex)));
        CHECK(SetRaw(h, L"exEmpty", REG_EXPAND_SZ, exEmpty, sizeof(exEmpty)));
        CHECK(SetRaw(h, L"emptyZeroBytes", REG_SZ, sz, 0));
        CHECK(SetRaw(h, L"nul", REG_SZ, nul, sizeof(nul)));
        CHECK(SetRaw(h, L"multi", REG_MULTI_SZ, multi, sizeof(multi)));
        CHECK(SetRaw(h, L"unterminated", REG_SZ, unterminated, sizeof(unterminated)));
        CHECK(SetRaw(h, L"oddBytes", REG_SZ, sz, 5));
        CHECK(SetRaw(h, L"dw", REG_DWORD, &dw, sizeof(dw)));
        CHECK(SetRaw(h, L"bin2", REG_BINARY, bin2, sizeof(bin2)));
        CHECK(SetRaw(h, L"bin4", REG_BINARY, bin4, sizeof(bin4)));
        CHECK(SetRaw(h, L"bin8", REG_BINARY, bin8, sizeof(bin8)));
        CHECK(SetRaw(h, L"qw", REG_QWORD, &qw, sizeof(qw)));
        CHECK(SetRaw(h, nullptr, REG_SZ, sz, sizeof(sz)));
        // Around the 256-character stack read (N-L6): terminated and unterminated
        // values that just fit, just miss, and far exceed it.
        for (const size_t len : {254u, 255u, 256u, 257u, 600u})
        {
            const std::wstring s(len, static_cast<wchar_t>(L'a' + len % 26));
            CHECK(SetRaw(h, (L"t" + std::to_wstring(len)).c_str(), REG_SZ, s.c_str(),
                         static_cast<DWORD>((len + 1) * sizeof(wchar_t))));
            CHECK(SetRaw(h, (L"u" + std::to_wstring(len)).c_str(), REG_SZ, s.data(),
                         static_cast<DWORD>(len * sizeof(wchar_t))));
        }
        const std::wstring longExpand = L"%SystemRoot%\\" + std::wstring(300, L'e');
        CHECK(SetRaw(h, L"exLong", REG_EXPAND_SZ, longExpand.c_str(),
                     static_cast<DWORD>((longExpand.size() + 1) * sizeof(wchar_t))));

        const wchar_t* const names[] = {L"sz",   L"ex",   L"exEmpty", L"emptyZeroBytes", L"nul", L"multi", L"unterminated",
                                        L"oddBytes", L"dw", L"bin2", L"bin4", L"bin8", L"qw", L"", L"missing",
                                        L"t254", L"t255", L"t256", L"t257", L"t600", L"u254", L"u255", L"u256",
                                        L"u257", L"u600", L"exLong"};
        for (const wchar_t* n : names)
        {
            const bool odd = std::wstring_view(n) == L"oddBytes";
            if (!odd)
            {
                CHECK(k.queryString(n, rews::ExpandSz::Keep) == OldQueryString(h, n, false));
                CHECK(k.queryString(n, rews::ExpandSz::Expand) == OldQueryString(h, n, true));
            }
            CHECK(k.hasValue(n) == OldQueryString(h, n, false).has_value());
            CHECK(k.queryDword(n, rews::DwordFrom::Dword) == OldQueryDword(h, n, false));
            CHECK(k.queryDword(n, rews::DwordFrom::DwordOrBinary) == OldQueryDword(h, n, true));
        }
        CHECK(k.queryString(L"u256", rews::ExpandSz::Keep) == std::wstring(256, static_cast<wchar_t>(L'a' + 256 % 26)));
        CHECK(k.queryString(L"t600", rews::ExpandSz::Keep).value_or(L"").size() == 600);
        // The one known difference: RegGetValueW drops the dangling byte of an
        // odd-length REG_SZ, where the copies turned it into one more character.
        CHECK(k.queryString(L"oddBytes", rews::ExpandSz::Keep) == L"he");
        CHECK(OldQueryString(h, L"oddBytes", false) == L"hel");
        CHECK(k.queryString(L"sz", rews::ExpandSz::Keep) == L"hello");
        CHECK(k.queryString(L"ex", rews::ExpandSz::Keep) == L"%SystemRoot%\\x");
        wchar_t expanded[MAX_PATH] = {};
        CHECK(::ExpandEnvironmentStringsW(ex, expanded, MAX_PATH) != 0);
        CHECK(k.queryString(L"ex", rews::ExpandSz::Expand) == expanded);
        CHECK(k.queryString(L"nul", rews::ExpandSz::Keep) == L"ab");
        CHECK(k.queryString(L"emptyZeroBytes", rews::ExpandSz::Keep) == L"");
        CHECK(k.queryString(L"unterminated", rews::ExpandSz::Keep) == L"unt");
        CHECK(!k.queryString(L"multi", rews::ExpandSz::Keep));
        CHECK(!k.queryString(L"dw", rews::ExpandSz::Keep));
        CHECK(k.queryDefault(rews::ExpandSz::Keep) == L"hello");
        CHECK(k.queryStringOr(L"missing", rews::ExpandSz::Keep, L"fb") == L"fb");
        CHECK(k.hasValue(L"sz") && k.hasValue(L"ex") && !k.hasValue(L"dw") && !k.hasValue(L"missing"));

        CHECK(k.queryDword(L"dw", rews::DwordFrom::Dword) == 7u);
        CHECK(!k.queryDword(L"bin4", rews::DwordFrom::Dword));
        CHECK(k.queryDword(L"bin4", rews::DwordFrom::DwordOrBinary) == 0x12345678u);
        CHECK(k.queryDword(L"bin2", rews::DwordFrom::DwordOrBinary) == 0x1234u);
        CHECK(!k.queryDword(L"bin8", rews::DwordFrom::DwordOrBinary));
        CHECK(!k.queryDword(L"qw", rews::DwordFrom::DwordOrBinary));
        CHECK(k.queryFlags(L"bin2") == 0x1234u);
        CHECK(k.queryFlags(L"dw") == 7u);
        CHECK(!k.queryFlags(L"bin8"));

        const auto b8 = k.queryBinary(L"bin8");
        CHECK(b8.has_value() && b8->size() == 8 && std::memcmp(b8->data(), bin8, 8) == 0);
        const auto bsz = k.queryBinary(L"sz");
        CHECK(bsz.has_value() && bsz->size() == sizeof(sz) && std::memcmp(bsz->data(), sz, sizeof(sz)) == 0);
        // RegSetValueExW may store the unterminated string with the NUL that
        // happens to follow it in memory, so compare against what is stored.
        const auto bun = k.queryBinary(L"unterminated");
        DWORD storedType = 0;
        DWORD stored = 0;
        CHECK(::RegQueryValueExW(h, L"unterminated", nullptr, &storedType, nullptr, &stored) == ERROR_SUCCESS);
        CHECK(bun.has_value() && bun->size() == stored && stored >= sizeof(unterminated));
        const auto bempty = k.queryBinary(L"emptyZeroBytes");
        CHECK(bempty.has_value() && bempty->empty());
        CHECK(!k.queryBinary(L"missing"));

        CHECK(k.setString(L"w", L"written"));
        CHECK(k.queryString(L"w", rews::ExpandSz::Keep) == L"written");
        CHECK(k.setDword(L"wd", 99));
        CHECK(k.queryDword(L"wd", rews::DwordFrom::Dword) == 99u);
        CHECK(k.setBinary(L"wb", bin2, sizeof(bin2)));
        CHECK(k.queryBinary(L"wb") == (std::vector<BYTE>{0x34, 0x12}));
        CHECK(k.deleteValue(L"wb"));
        CHECK(!k.deleteValue(L"wb"));
        CHECK(k.lastWriteTime().has_value());

        rews::RegKey sub;
        CHECK(sub.create(HKEY_CURRENT_USER, root + L"\\b"));
        CHECK(sub.setString(L"v", L"bee"));
        CHECK(sub.create(HKEY_CURRENT_USER, root + L"\\a"));
        sub.reset();
        const std::vector<std::wstring> keys = k.subKeys();
        CHECK(keys == (std::vector<std::wstring>{L"a", L"b"}));
        CHECK(k.subValue(L"b", L"v", rews::ExpandSz::Keep) == L"bee");
        CHECK(k.subValue(L"nope", L"v", rews::ExpandSz::Keep).empty());

        rews::RegKey moved(std::move(k));
        CHECK(!k.valid() && moved.valid()); // NOLINT(bugprone-use-after-move): checking the moved-from state
        rews::RegKey assigned;
        assigned = std::move(moved);
        CHECK(!moved.valid() && assigned.valid()); // NOLINT(bugprone-use-after-move)
        rews::RegKey reopened;
        CHECK(reopened.open(HKEY_CURRENT_USER, root));
        CHECK(reopened.queryString(L"sz", rews::ExpandSz::Keep) == L"hello");
        HKEY raw = nullptr;
        CHECK(::RegOpenKeyExW(HKEY_CURRENT_USER, root.c_str(), 0, KEY_READ, &raw) == ERROR_SUCCESS);
        rews::RegKey adopted;
        CHECK(adopted.adopt(raw));
        CHECK(adopted.queryDword(L"dw", rews::DwordFrom::Dword) == 7u);
        CHECK(!rews::RegKey().open(HKEY_CURRENT_USER, root + L"\\does-not-exist"));

        assigned.reset();
        reopened.reset();
        adopted.reset();
        CHECK(::RegDeleteTreeW(HKEY_CURRENT_USER, root.c_str()) == ERROR_SUCCESS); // removes root itself too
        CHECK(!rews::RegKey().open(HKEY_CURRENT_USER, root));
    }

    // ---- UniqueHandle and Wipe -------------------------------------------------

    void TestUniqueHandle()
    {
        rews::UniqueHandle ev{::CreateEventW(nullptr, TRUE, FALSE, nullptr)};
        CHECK(ev.valid() && static_cast<bool>(ev));
        const HANDLE raw = ev.get();
        rews::UniqueHandle other(std::move(ev));
        CHECK(!ev.valid() && other.get() == raw); // NOLINT(bugprone-use-after-move)
        const HANDLE released = other.release();
        CHECK(released == raw && !other.valid());
        rews::UniqueHandle back{released};
        back.reset();
        CHECK(!back.valid());

        rews::UniqueFile missing{::CreateFileW(L"Z:\\rews-commontests\\no-such-file", GENERIC_READ, 0, nullptr,
                                               OPEN_EXISTING, 0, nullptr)};
        CHECK(!missing.valid() && missing.get() == INVALID_HANDLE_VALUE);
        rews::UniqueFile defaulted;
        CHECK(defaulted.get() == INVALID_HANDLE_VALUE);

        rews::UniqueHKey key;
        CHECK(::RegOpenKeyExW(HKEY_CURRENT_USER, L"Software", 0, KEY_READ, key.put()) == ERROR_SUCCESS);
        CHECK(key.valid());
        rews::UniqueModule mod{::LoadLibraryExW(L"version.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)};
        CHECK(mod.valid());
        rews::UniqueLocal local{::LocalAlloc(LMEM_FIXED, 16)};
        CHECK(local.valid());
    }

    // An allocator that records whether every byte of a buffer is zero when the
    // string hands it back, which is the moment a secret would leak into freed
    // memory.
    struct FreedState
    {
        static inline int freed = 0;
        static inline bool allZero = true;
    };

    template <class T>
    struct ZeroCheckAlloc
    {
        using value_type = T;
        ZeroCheckAlloc() = default;
        template <class U>
        explicit ZeroCheckAlloc(const ZeroCheckAlloc<U>&) noexcept
        {
        }
        [[nodiscard]] T* allocate(size_t n)
        {
            return std::allocator<T>().allocate(n);
        }
        void deallocate(T* p, size_t n) noexcept
        {
            // Debug builds also allocate an iterator-debugging proxy through
            // this allocator, so only character buffers are inspected.
            if constexpr (std::is_same_v<T, char>)
            {
                ++FreedState::freed;
                for (size_t i = 0; i < n; ++i)
                {
                    FreedState::allZero = FreedState::allZero && p[i] == '\0';
                }
            }
            std::allocator<T>().deallocate(p, n);
        }
        bool operator==(const ZeroCheckAlloc&) const noexcept
        {
            return true;
        }
    };

    void TestWipe()
    {
        using CheckedString = std::basic_string<char, std::char_traits<char>, ZeroCheckAlloc<char>>;
        {
            CheckedString s;
            s.reserve(64); // on the heap, so the buffer reaches the allocator
            s = "correct horse battery staple";
            const char* const p = s.data();
            const size_t cap = s.capacity();
            rews::SecureWipe(s);
            CHECK(s.empty() && s.capacity() == cap && s.data() == p);
        }
        CHECK(FreedState::freed == 1 && FreedState::allZero);

        std::wstring w = L"short"; // small-string buffer
        {
            const rews::WipeOnExit<std::wstring> guard(w);
        }
        CHECK(w.empty());
        std::string none;
        rews::SecureWipe(none);
        CHECK(none.empty());
    }

    // ---- FileOut ------------------------------------------------------------------

    void TestFileOut()
    {
        const rews::test::TempDir dir;
        CHECK(dir.ok());
        const std::filesystem::path file = dir.path() / L"out.bin";
        {
            rews::UniqueFile f{::CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr)};
            CHECK(f.valid());
            CHECK(rews::WriteAll(f.get(), "abc", 3));
            CHECK(rews::WriteAll(f.get(), std::string_view("def")));
            CHECK(rews::WriteAll(f.get(), nullptr, 0));
        }
        CHECK(rews::test::ReadAll(file) == (std::vector<unsigned char>{'a', 'b', 'c', 'd', 'e', 'f'}));
        {
            rews::UniqueFile ro{::CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0,
                                              nullptr)};
            CHECK(!rews::WriteAll(ro.get(), "x", 1)); // a handle opened read-only
        }

        std::ofstream good(dir.path() / L"good.txt");
        good << "data";
        CHECK(rews::FlushOk(good));
        std::ofstream bad;
        bad << "never opened";
        CHECK(!rews::FlushOk(bad));

        // UTF-8 writer: surrogate pairs straddle every chunk boundary.
        std::wstring text;
        for (int i = 0; i < 70000; ++i)
        {
            text += L'a';
            text += L"\xD83D\xDE00"; // U+1F600
            text += static_cast<wchar_t>(0x05D0 + (i % 27));
        }
        const std::filesystem::path u8 = dir.path() / L"u8.txt";
        {
            rews::UniqueFile f{::CreateFileW(u8.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr)};
            rews::Utf8FileWriter w(f.get());
            for (size_t pos = 0; pos < text.size(); pos += 7)
            {
                w.Put(std::wstring_view(text).substr(pos, 7));
            }
            CHECK(w.Finish());
        }
        const int n = ::WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr,
                                            nullptr);
        std::string expect(static_cast<size_t>(n), '\0');
        ::WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), expect.data(), n, nullptr,
                              nullptr);
        const std::vector<unsigned char> got = rews::test::ReadAll(u8);
        CHECK(got.size() == expect.size() && std::memcmp(got.data(), expect.data(), expect.size()) == 0);
        {
            rews::UniqueFile ro{::CreateFileW(u8.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0,
                                              nullptr)};
            rews::Utf8FileWriter w(ro.get());
            w.Put(L"x");
            CHECK(!w.Finish()); // a failed write is reported
            w.Put(L"y");
            CHECK(!w.ok());
        }

        // Temp reports: unique name, the .tmp stem is gone, the file is new.
        auto rep = rews::CreateTempReport(L"rct");
        CHECK(rep.has_value());
        if (rep)
        {
            CHECK(rep->path.size() > 9 && rep->path.substr(rep->path.size() - 9) == L".tmp.html");
            CHECK(rep->file.valid());
            CHECK(::GetFileAttributesW(rep->path.substr(0, rep->path.size() - 5).c_str()) == INVALID_FILE_ATTRIBUTES);
            CHECK(rews::WriteAll(rep->file.get(), std::string_view("<html></html>")));
            rep->file.reset();
            CHECK(::GetFileAttributesW(rep->path.c_str()) != INVALID_FILE_ATTRIBUTES);
        }
        const std::wstring fixedName = L"rews-commontests-" + std::to_wstring(::GetCurrentProcessId()) + L".html";
        auto fixed1 = rews::CreateTempReportNamed(fixedName.c_str());
        CHECK(fixed1.has_value());
        std::wstring fixedPath;
        if (fixed1)
        {
            fixedPath = fixed1->path;
            CHECK(rews::WriteAll(fixed1->file.get(), std::string_view("first")));
            fixed1->file.reset();
            // A second report with the same name replaces the first one.
            auto fixed2 = rews::CreateTempReportNamed(fixedName.c_str());
            CHECK(fixed2.has_value());
            if (fixed2)
            {
                fixed2->file.reset();
                CHECK(rews::test::ReadAll(fixedPath).empty());
            }
            // A directory planted at the name is never followed or replaced.
            CHECK(::DeleteFileW(fixedPath.c_str()));
            CHECK(::CreateDirectoryW(fixedPath.c_str(), nullptr));
            CHECK(!rews::CreateTempReportNamed(fixedName.c_str()).has_value());
            CHECK(::RemoveDirectoryW(fixedPath.c_str()));
            // A symbolic link planted at the name is removed, not written through.
            const std::filesystem::path target = dir.path() / L"link-target.txt";
            CHECK(rews::test::WriteAll(target, std::string_view("keep")));
            if (::CreateSymbolicLinkW(fixedPath.c_str(), target.c_str(), SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE))
            {
                auto viaLink = rews::CreateTempReportNamed(fixedName.c_str());
                CHECK(viaLink.has_value());
                if (viaLink)
                {
                    CHECK(rews::WriteAll(viaLink->file.get(), std::string_view("report")));
                    viaLink->file.reset();
                }
                CHECK(rews::test::ReadAll(target) == (std::vector<unsigned char>{'k', 'e', 'e', 'p'}));
                CHECK((::GetFileAttributesW(fixedPath.c_str()) & FILE_ATTRIBUTE_REPARSE_POINT) == 0);
            }
            else
            {
                NOTE("symbolic link not created (error %lu), the link case is skipped", ::GetLastError());
            }
        }

        // Delete at exit: both reports go, one held open without delete sharing
        // is counted as not deleted.
        rews::TempReportList list;
        if (rep)
        {
            list.Add(rep->path);
        }
        if (!fixedPath.empty())
        {
            list.Add(fixedPath);
        }
        list.Add(dir.path() / L"never-existed.html");
        CHECK(list.DeleteAll() == 0);
        if (rep)
        {
            CHECK(::GetFileAttributesW(rep->path.c_str()) == INVALID_FILE_ATTRIBUTES);
        }
        auto held = rews::CreateTempReport(L"rct");
        CHECK(held.has_value());
        if (held)
        {
            list.Add(held->path);
            CHECK(list.DeleteAll() == 1); // our own write handle has no delete sharing
            held->file.reset();
            list.Add(held->path);
            CHECK(list.DeleteAll() == 0);
        }
    }

    // ---- PsTools -------------------------------------------------------------------

    std::string g_keys;
    size_t g_keyPos = 0;

    int ScriptedKey()
    {
        return g_keyPos < g_keys.size() ? static_cast<unsigned char>(g_keys[g_keyPos++]) : EOF;
    }

    wint_t ScriptedWideKey()
    {
        return g_keyPos < g_keys.size() ? static_cast<wint_t>(static_cast<unsigned char>(g_keys[g_keyPos++])) : WEOF;
    }

    void Script(std::string keys)
    {
        g_keys = std::move(keys);
        g_keyPos = 0;
    }

    // Capture what PrintSystemError writes to the stderr handle.
    std::string CaptureSystemError(DWORD code, const std::filesystem::path& file)
    {
        rews::UniqueFile f{::CreateFileW(file.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, 0,
                                         nullptr)};
        const HANDLE saved = ::GetStdHandle(STD_ERROR_HANDLE);
        ::SetStdHandle(STD_ERROR_HANDLE, f.get());
        pstools::PrintSystemError(code);
        ::SetStdHandle(STD_ERROR_HANDLE, saved);
        f.reset();
        const std::vector<unsigned char> bytes = rews::test::ReadAll(file);
        return std::string(bytes.begin(), bytes.end());
    }

    void TestPsTools()
    {
        // EULA prompt: end of input declines instead of looping (S-L42).
        const std::string app = "rews-CommonTests-" + std::to_string(::GetCurrentProcessId());
        const std::wstring appKey = L"Software\\Sysinternals\\" + std::wstring(app.begin(), app.end());
        CHECK(!pstools::IsEulaAccepted(app.c_str()));
        Script("");
        CHECK(!pstools::AcceptEula(app.c_str(), false, ScriptedKey));
        Script("qn");
        CHECK(!pstools::AcceptEula(app.c_str(), false, ScriptedKey));
        CHECK(!pstools::IsEulaAccepted(app.c_str()));
        Script("xY");
        CHECK(pstools::AcceptEula(app.c_str(), false, ScriptedKey));
        CHECK(pstools::IsEulaAccepted(app.c_str()));
        CHECK(::RegDeleteKeyW(HKEY_CURRENT_USER, appKey.c_str()) == ERROR_SUCCESS);

        // Hidden password: Enter ends it, end of input empties it, the length is capped.
        Script("s3cret\r");
        CHECK(pstools::PromptHiddenPassword(ScriptedKey) == "s3cret");
        Script("partial");
        CHECK(pstools::PromptHiddenPassword(ScriptedKey).empty());
        Script(std::string(300, 'p') + "\r");
        CHECK(pstools::PromptHiddenPassword(ScriptedKey) == std::string(pstools::kMaxPasswordChars, 'p'));
        Script("wide\r");
        CHECK(pstools::PromptHiddenPasswordW(ScriptedWideKey) == L"wide");
        Script("wid");
        CHECK(pstools::PromptHiddenPasswordW(ScriptedWideKey).empty());

        // StripFlag, both widths.
        char n0[] = "tool";
        char n1[] = "-ACCEPTEULA";
        char n2[] = "x";
        char* nv[] = {n0, n1, n2, nullptr};
        int nc = 3;
        CHECK(pstools::StripFlag(nc, nv, "-accepteula", "/accepteula"));
        CHECK(nc == 2 && std::strcmp(nv[1], "x") == 0);
        wchar_t w0[] = L"tool";
        wchar_t w1[] = L"x";
        wchar_t w2[] = L"/NoBanner";
        wchar_t* wv[] = {w0, w1, w2, nullptr};
        int wc = 3;
        CHECK(pstools::StripFlag(wc, wv, L"-nobanner", L"/nobanner"));
        CHECK(wc == 2);
        CHECK(!pstools::StripFlag(wc, wv, L"-nobanner", L"/nobanner"));

        CHECK(!pstools::LocalComputerName().empty());
        const std::wstring wideName = pstools::LocalComputerNameW();
        CHECK(!wideName.empty());

        // A disconnect for a computer this process never connected does nothing.
        CHECK(pstools::detail::g_connected.empty());
        pstools::RemoteDisconnect("never-connected");
        pstools::RemoteDisconnect(L"never-connected");
        CHECK(!pstools::RemoteConnect("x", "", "pw"));
        CHECK(!pstools::RemoteConnect(L"x", L"", L"pw"));

        // ForEachComputer, with a recording callback and no network.
        const rews::test::TempDir dir;
        std::vector<std::string> seen;
        std::string failOn;
        const pstools::ComputerFn record = [&](const char* c)
        {
            seen.emplace_back(c);
            return failOn != c;
        };
        auto run = [&](const std::string& list, const std::string& fail = std::string())
        {
            seen.clear();
            failOn = fail;
            return pstools::ForEachComputer(list, false, record);
        };
        const std::string longLine(300, 'a');
        const std::string fill259(259, 'c');
        const std::string fill258(258, 'd');
        const auto lines = dir.Write(L"lines.txt", "alpha\nbeta\n\ngamma");
        CHECK(run("@" + lines.string()));
        CHECK(seen == (std::vector<std::string>{"alpha", "beta", "gamma"}));
        CHECK(!run("@" + lines.string(), "beta"));
        CHECK(seen.size() == 3); // a failure does not stop the rest
        const auto longFile = dir.Write(L"long.txt", longLine + "\nb\n" + fill259 + "\n" + fill258 + "\n");
        CHECK(run("@" + longFile.string()));
        CHECK(seen == (std::vector<std::string>{longLine, "b", fill259, fill258}));
        const auto crlf = dir.Write(L"crlf.txt", "x\r\ny\r\n");
        CHECK(run("@" + crlf.string()));
        CHECK(seen == (std::vector<std::string>{"x", "y"}));
        // Not "nul.txt": before Windows 11 a device name with an extension still
        // opens the NUL device, so the read would see nothing.
        const auto withNul = dir.Write(L"embedded-nul.txt", std::string_view("a\0b\nc\n", 6));
        CHECK(run("@" + withNul.string()));
        CHECK(seen == (std::vector<std::string>{"a", "c"}));
        const auto empty = dir.Write(L"empty.txt", "\n\n");
        CHECK(!run("@" + empty.string())); // no target ran (S-L45)
        CHECK(seen.empty());
        CHECK(!run("@" + (dir.path() / L"missing.txt").string())); // unopenable file (S-L45)
        CHECK(run(",a,,b,"));
        CHECK(seen == (std::vector<std::string>{"a", "b"}));
        CHECK(!run("a,b", "b"));
        CHECK(!run(",,,"));
        CHECK(run("solo"));
        CHECK(!run("solo", "solo"));
        CHECK(seen == (std::vector<std::string>{"solo"}));
        {
            // The file stays readable while another handle has it open for writing.
            rews::UniqueFile writer{::CreateFileW(lines.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                                  nullptr, OPEN_EXISTING, 0, nullptr)};
            CHECK(writer.valid());
            CHECK(run("@" + lines.string()));
        }

        // PrintSystemError: an insert placeholder is printed, not expanded
        // (S-L18), and the 2484 to 2999 network codes now reach netmsg.dll.
        const std::string text193 = CaptureSystemError(ERROR_BAD_EXE_FORMAT, dir.path() / L"e193.txt");
        CHECK(text193.find("%1") != std::string::npos);
        rews::UniqueModule netmsg{
            ::LoadLibraryExW(L"netmsg.dll", nullptr, LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_SEARCH_SYSTEM32)};
        DWORD probe = 0;
        int differ = 0;
        for (DWORD code = 2484; netmsg && code <= 2999; ++code)
        {
            // How the widened range changes output here: the text with netmsg
            // searched first against the system table alone.
            char* both = nullptr;
            const DWORD nBoth = ::FormatMessageA(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                                                     FORMAT_MESSAGE_FROM_HMODULE | FORMAT_MESSAGE_IGNORE_INSERTS,
                                                 netmsg.get(), code, 0, reinterpret_cast<LPSTR>(&both), 0, nullptr);
            const rews::UniqueLocal ownBoth{both};
            char* alone = nullptr;
            const DWORD nAlone = ::FormatMessageA(
                FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr,
                code, 0, reinterpret_cast<LPSTR>(&alone), 0, nullptr);
            const rews::UniqueLocal ownAlone{alone};
            if (std::string(both != nullptr ? both : "", nBoth) != std::string(alone != nullptr ? alone : "", nAlone))
            {
                ++differ;
            }
            if (probe != 0)
            {
                continue;
            }
            char* sys = nullptr;
            const DWORD fromSystem = ::FormatMessageA(
                FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr,
                code, 0, reinterpret_cast<LPSTR>(&sys), 0, nullptr);
            const rews::UniqueLocal ownSys{sys};
            char* net = nullptr;
            const DWORD fromNet =
                ::FormatMessageA(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_HMODULE |
                                     FORMAT_MESSAGE_IGNORE_INSERTS,
                                 netmsg.get(), code, 0, reinterpret_cast<LPSTR>(&net), 0, nullptr);
            const rews::UniqueLocal ownNet{net};
            if (fromSystem == 0 && fromNet != 0)
            {
                probe = code;
            }
        }
        NOTE("codes 2484..2999 whose text changes when netmsg.dll is searched first: %d", differ);
        if (probe != 0)
        {
            NOTE("network code %lu has text only in netmsg.dll", probe);
            CHECK(!CaptureSystemError(probe, dir.path() / L"enet.txt").empty());
        }
        else
        {
            NOTE("no code in 2484..2999 resolves only through netmsg.dll here");
        }
        CHECK(!CaptureSystemError(ERROR_ACCESS_DENIED, dir.path() / L"e5.txt").empty());

        // ParseCommandLine and the password wipe in Targets.
        char p0[] = "tool";
        char p1[] = "\\\\host";
        char p2[] = "-u";
        char p3[] = "user";
        char p4[] = "-p";
        char p5[] = "pw";
        char* pv[] = {p0, p1, p2, p3, p4, p5, nullptr};
        {
            pstools::Targets t;
            CHECK(pstools::ParseCommandLine(6, pv, t));
            CHECK(t.computerList == "host" && t.user == "user" && t.password == "pw" && t.havePassword);
        }
        char* noComputer[] = {p0, p2, p3, nullptr};
        pstools::Targets t2;
        CHECK(!pstools::ParseCommandLine(3, noComputer, t2));
    }

    // ---- CfgIni ---------------------------------------------------------------------

    void TestCfgIni()
    {
        const std::wstring self = rews::test::SelfPath();
        const std::wstring cfg = cfgini::DefaultPath();
        CHECK(cfg == self.substr(0, self.size() - 4) + L".cfg");

        const rews::test::TempDir dir;
        const std::wstring path = (dir.path() / L"t.cfg").wstring();
        const std::wstring longValue(10000, L'v');
        cfgini::PutStr(path, L"Long", longValue);
        CHECK(cfgini::GetStr(path, L"Long") == longValue); // was cut at 4,095
        CHECK(cfgini::GetStr(path, L"Missing", L"dflt") == L"dflt");
        cfgini::PutInt(path, L"Int", -42);
        CHECK(cfgini::GetInt(path, L"Int", 0) == -42);
        std::vector<uint8_t> blob(4000);
        for (size_t i = 0; i < blob.size(); ++i)
        {
            blob[i] = static_cast<uint8_t>(i * 7);
        }
        cfgini::PutBlob(path, L"Blob", blob.data(), blob.size());
        CHECK(cfgini::GetBlob(path, L"Blob") == blob); // 12,000 characters, was cut at 8,199
        cfgini::PutBlob(path, L"Small", "\x01\xAB", 2);
        CHECK(cfgini::GetBlob(path, L"Small") == (std::vector<uint8_t>{0x01, 0xAB}));
        CHECK(cfgini::GetStr(path, L"Small").rfind(L"01 AB", 0) == 0);
        // The file bytes: the default keeps the last space, NoTrailingSpace cuts it.
        // GetPrivateProfileString strips it on reading, so the raw file is checked.
        cfgini::PutBlob(path, L"Tight", "\x01\xAB", 2, cfgini::BlobEnd::NoTrailingSpace);
        cfgini::PutBlob(path, L"None", "", 0, cfgini::BlobEnd::NoTrailingSpace);
        CHECK(cfgini::GetBlob(path, L"Tight") == (std::vector<uint8_t>{0x01, 0xAB}));
        {
            const std::vector<unsigned char> raw = rews::test::ReadAll(dir.path() / L"t.cfg");
            const std::string text(raw.begin(), raw.end());
            CHECK(text.find("Small=01 AB \r\n") != std::string::npos);
            CHECK(text.find("Tight=01 AB\r\n") != std::string::npos);
            CHECK(text.find("None=\r\n") != std::string::npos);
        }

        const std::wstring longDir(400, L'L');
        CHECK(::SetEnvironmentVariableW(L"REWS_CT_LONG", longDir.c_str()));
        CHECK(cfgini::Resolve(L"%REWS_CT_LONG%\\x.cfg") == longDir + L"\\x.cfg");
        CHECK(::SetEnvironmentVariableW(L"REWS_CT_LONG", nullptr));
        wchar_t cwd[MAX_PATH] = {};
        CHECK(::GetCurrentDirectoryW(MAX_PATH, cwd) != 0);
        CHECK(cfgini::Resolve(L"plain.cfg") == std::wstring(cwd) + L"\\plain.cfg");
        CHECK(cfgini::Resolve(L"C:\\abs\\y.cfg") == L"C:\\abs\\y.cfg");
    }

    // ---- NtDefs -----------------------------------------------------------------------

    void TestNtDefs()
    {
        std::vector<BYTE> buf;
        const rews::nt::NTSTATUS st = rews::nt::QuerySystem(rews::nt::kSystemProcessInformation, buf, 64);
        CHECK(rews::nt::NtSuccess(st));
        CHECK(!buf.empty());
        // Walk the records through ByteReader and find this process.
        const rews::ByteReader page(buf.data(), buf.size());
        const DWORD self = ::GetCurrentProcessId();
        bool found = false;
        int records = 0;
        size_t offset = 0;
        for (int guard = 0; guard < 100000; ++guard)
        {
            const auto rec = page.Slice(offset, sizeof(rews::nt::SystemProcessInformation));
            if (!rec)
            {
                break;
            }
            const rews::ByteReader r{*rec};
            ++records;
            const auto pid = r.At<HANDLE>(offsetof(rews::nt::SystemProcessInformation, UniqueProcessId));
            if (pid && reinterpret_cast<ULONG_PTR>(*pid) == self)
            {
                found = true;
            }
            const auto next = r.At<ULONG>(offsetof(rews::nt::SystemProcessInformation, NextEntryOffset));
            if (!next || *next == 0)
            {
                break;
            }
            offset += *next;
        }
        CHECK(found);
        CHECK(records > 3);
        std::vector<BYTE> none;
        CHECK(!rews::nt::NtSuccess(rews::nt::QuerySystem(0xFFFFu, none)));
        CHECK(none.empty());
    }

    // ---- WorkerPost -------------------------------------------------------------------

    struct Tracked
    {
        static inline int live = 0;
        int value = 0;
        explicit Tracked(int v)
            : value(v)
        {
            ++live;
        }
        ~Tracked()
        {
            --live;
        }
        Tracked(const Tracked&) = delete;
        Tracked& operator=(const Tracked&) = delete;
    };

    HWND MessageWindow()
    {
        return ::CreateWindowExW(0, L"Message", nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    }

    void TestWorkerPost()
    {
        constexpr UINT kMsg = WM_APP + 7;
        HWND hwnd = MessageWindow();
        CHECK(hwnd != nullptr);
        CHECK(rews::PostOwned(hwnd, kMsg, 0, std::make_unique<Tracked>(5)));
        CHECK(Tracked::live == 1);
        MSG m{};
        CHECK(::PeekMessageW(&m, hwnd, kMsg, kMsg, PM_REMOVE));
        {
            const std::unique_ptr<Tracked> got = rews::TakePosted<Tracked>(m.lParam);
            CHECK(got && got->value == 5);
        }
        CHECK(Tracked::live == 0);

        CHECK(rews::PostOwned(hwnd, kMsg, 0, std::make_unique<Tracked>(1)));
        CHECK(rews::PostOwned(hwnd, kMsg, 0, std::make_unique<Tracked>(2)));
        CHECK(Tracked::live == 2);
        rews::DrainPosted<Tracked>(hwnd, kMsg);
        CHECK(Tracked::live == 0);

        CHECK(::DestroyWindow(hwnd));
        CHECK(!rews::PostOwned(hwnd, kMsg, 0, std::make_unique<Tracked>(3)));
        CHECK(Tracked::live == 0); // freed, not leaked

        // A flood through PostBatch: every value arrives, in order, with few wake-ups.
        HWND batchWnd = MessageWindow();
        rews::PostBatch<int> batch(batchWnd, kMsg);
        constexpr int kCount = 50000;
        std::jthread worker(
            [&batch](std::stop_token stop)
            {
                for (int i = 0; i < kCount && !stop.stop_requested(); ++i)
                {
                    static_cast<void>(batch.Push(i));
                }
            });
        std::vector<int> received;
        int wakes = 0;
        const ULONGLONG deadline = ::GetTickCount64() + 30000;
        while (static_cast<int>(received.size()) < kCount && ::GetTickCount64() < deadline)
        {
            if (::PeekMessageW(&m, batchWnd, kMsg, kMsg, PM_REMOVE))
            {
                ++wakes;
                const std::vector<int> part = batch.TakeAll();
                received.insert(received.end(), part.begin(), part.end());
            }
            else
            {
                ::Sleep(1);
            }
        }
        worker.join();
        bool ordered = static_cast<int>(received.size()) == kCount;
        for (int i = 0; ordered && i < kCount; ++i)
        {
            ordered = received[static_cast<size_t>(i)] == i;
        }
        CHECK(ordered);
        CHECK(wakes > 0 && wakes <= kCount);
        NOTE("PostBatch: %d values in %d wake-ups", kCount, wakes);
        CHECK(::DestroyWindow(batchWnd));

        rews::CancelSource source;
        const rews::CancelToken token = source.get_token();
        CHECK(!token.stop_requested());
        source.request_stop();
        CHECK(token.stop_requested());
    }

    // ---- ComInit and ScanResult -------------------------------------------------------

    void TestComInit()
    {
        std::thread t(
            []
            {
                {
                    const rews::ComInit sta(COINIT_APARTMENTTHREADED);
                    CHECK(sta.ok());
                    {
                        const rews::ComInit mta(COINIT_MULTITHREADED);
                        CHECK(mta.Result() == RPC_E_CHANGED_MODE);
                        CHECK(!mta.ok());
                    }
                    // The failed guard did not uninitialise the STA.
                    const HRESULT again = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
                    CHECK(again == S_FALSE);
                    if (SUCCEEDED(again))
                    {
                        ::CoUninitialize();
                    }
                }
                // Balanced: COM is fully uninitialised here, so a new MTA init works.
                const HRESULT fresh = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
                CHECK(fresh == S_OK);
                if (SUCCEEDED(fresh))
                {
                    ::CoUninitialize();
                }
            });
        t.join();
    }

    rews::ScanResult<int> FailingScan()
    {
        rews::ScanResult<int> r;
        r.items = {1, 2};
        r.FailWin32(ERROR_ACCESS_DENIED, L"OpenThing");
        r.Fail(E_FAIL, L"later");
        return r;
    }

    void TestScanResult()
    {
        const rews::ScanResult<int> ok;
        CHECK(ok.ok() && ok.Describe().empty());
        const rews::ScanResult<int> bad = FailingScan();
        CHECK(!bad.ok());
        CHECK(bad.error == HRESULT_FROM_WIN32(ERROR_ACCESS_DENIED));
        CHECK(bad.where == L"OpenThing"); // the first failure is kept
        CHECK(bad.items.size() == 2);
        const std::wstring d = bad.Describe();
        CHECK(d.rfind(L"OpenThing: ", 0) == 0 && d.size() > 11 && d.back() != L'\n');
        rews::ScanResult<int> unknown;
        unknown.Fail(static_cast<HRESULT>(0xE0001234), L"");
        CHECK(unknown.Describe() == L"0xE0001234");
    }

    // ---- Eula -------------------------------------------------------------------------

    void TestEula()
    {
        const std::wstring key = TestRegRoot() + L"\\Eula";
        rews::eula::Descriptor d;
        d.appKey = key.c_str();
        d.title = L"CommonTests";
        d.body = L"unused";
        d.checks = rews::eula::Checks::AppOnly;
        d.prompt = rews::eula::Prompt::ConsoleYesNo;
        CHECK(!rews::eula::IsAccepted(d));
        Script("");
        CHECK(!rews::eula::EnsureAccepted(d, nullptr, false, ScriptedWideKey)); // end of input declines
        CHECK(!rews::eula::IsAccepted(d));
        Script("n");
        CHECK(!rews::eula::EnsureAccepted(d, nullptr, false, ScriptedWideKey));
        Script("zy");
        CHECK(rews::eula::EnsureAccepted(d, nullptr, false, ScriptedWideKey));
        CHECK(rews::eula::IsAccepted(d));

        // Record::Always rewrites the flag, Record::WhenNew leaves a set flag alone.
        rews::RegKey k;
        CHECK(k.open(HKEY_CURRENT_USER, key, KEY_READ | KEY_WRITE));
        CHECK(k.setDword(L"EulaAccepted", 2));
        d.record = rews::eula::Record::WhenNew;
        CHECK(rews::eula::EnsureAccepted(d, nullptr, false, ScriptedWideKey));
        CHECK(k.queryDword(L"EulaAccepted", rews::DwordFrom::Dword) == 2u);
        d.record = rews::eula::Record::Always;
        CHECK(rews::eula::EnsureAccepted(d, nullptr, false, ScriptedWideKey));
        CHECK(k.queryDword(L"EulaAccepted", rews::DwordFrom::Dword) == 1u);

        // requireDword: a string flag does not count.
        CHECK(k.deleteValue(L"EulaAccepted"));
        CHECK(k.setString(L"EulaAccepted", L"1"));
        d.requireDword = true;
        CHECK(!rews::eula::IsAccepted(d));
        d.requireDword = false;
        CHECK(rews::eula::IsAccepted(d));
        CHECK(k.deleteValue(L"EulaAccepted"));

        // The notice declines without reading a key, and the switch accepts.
        d.prompt = rews::eula::Prompt::ConsoleNotice;
        Script("y");
        CHECK(!rews::eula::EnsureAccepted(d, nullptr, false, ScriptedWideKey));
        CHECK(g_keyPos == 0);
        CHECK(rews::eula::EnsureAccepted(d, nullptr, true, ScriptedWideKey));
        CHECK(rews::eula::IsAccepted(d));
        k.reset();
        CHECK(::RegDeleteTreeW(HKEY_CURRENT_USER, TestRegRoot().c_str()) == ERROR_SUCCESS);
        CHECK(!rews::RegKey().open(HKEY_CURRENT_USER, TestRegRoot()));
    }

    // ---- Version -----------------------------------------------------------------------

    std::wstring VersionString(const std::vector<BYTE>& info, const wchar_t* name)
    {
        const std::wstring sub = std::wstring(L"\\StringFileInfo\\040904b0\\") + name;
        void* value = nullptr;
        UINT len = 0;
        if (!::VerQueryValueW(info.data(), sub.c_str(), &value, &len) || value == nullptr || len == 0)
        {
            return {};
        }
        return std::wstring(static_cast<const wchar_t*>(value), len - 1);
    }

    void TestVersion()
    {
        const std::wstring self = rews::test::SelfPath();
        DWORD dummy = 0;
        const DWORD size = ::GetFileVersionInfoSizeW(self.c_str(), &dummy);
        CHECK(size != 0);
        std::vector<BYTE> info(size);
        CHECK(::GetFileVersionInfoW(self.c_str(), 0, size, info.data()));
        VS_FIXEDFILEINFO* fixed = nullptr;
        UINT len = 0;
        CHECK(::VerQueryValueW(info.data(), L"\\", reinterpret_cast<void**>(&fixed), &len) && fixed != nullptr);
        if (fixed != nullptr)
        {
            CHECK(fixed->dwFileVersionMS == MAKELONG(8, 9) && fixed->dwFileVersionLS == MAKELONG(6, 7));
            CHECK(fixed->dwProductVersionMS == MAKELONG(2, 1) && fixed->dwProductVersionLS == MAKELONG(0, 3));
        }
        CHECK(VersionString(info, L"FileVersion") == L"9.8.7.6");
        CHECK(VersionString(info, L"ProductVersion") == L"1.2.3");
        CHECK(VersionString(info, L"Comments") == L"rews 1.2.3 (abc1234)");
    }

    // ---- Clipboard (compile only) ----------------------------------------------------

    // Taking the address checks that the declaration and its default argument
    // compile. Calling it would replace the user's clipboard.
    [[maybe_unused]] const auto kClipboardEntry = &rews::CopyTextToClipboard;
}

int main()
{
    TestByteReader();
    TestEscape();
    TestFormat();
    TestAnsiArgs();
    TestRegKey();
    TestUniqueHandle();
    TestWipe();
    TestFileOut();
    TestPsTools();
    TestCfgIni();
    TestNtDefs();
    TestWorkerPost();
    TestComInit();
    TestScanResult();
    TestEula();
    TestVersion();
    TestWtlUnits();
    CHECK(WtlPermissiveCompiled() == 1);
    return rews::test::Report("CommonTests");
}
