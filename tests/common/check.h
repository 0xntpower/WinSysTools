// check.h -- assert-style helpers shared by the rews test projects.
//
// CHECK(cond) counts one check and prints "FAIL file:line  cond" when it does
// not hold. The test keeps going, so one run lists every failure. NOTE prints
// an informational line that is not a failure. main ends with
// "return rews::test::Report("<Tool>Tests")", which prints the totals and
// returns 0 only when nothing failed. run-tests.ps1 counts any other exit code,
// any dialog and any timeout as a failure.
//
// RunChild starts a program on the caller's desktop (inside quietrun that is the
// hidden one), waits up to timeoutMs, kills it on a timeout and returns its exit
// code, or kRunChildTimeout or kRunChildFailed.
#pragma once
#include <windows.h>
#include <cstdio>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace rews::test
{
    inline int g_checks = 0;
    inline int g_fails = 0;

    inline void Check(bool ok, const char* expr, const char* file, int line)
    {
        ++g_checks;
        if (!ok)
        {
            ++g_fails;
            std::printf("FAIL %s:%d  %s\n", file, line, expr);
            std::fflush(stdout);
        }
    }

    [[nodiscard]] inline int Report(const char* name)
    {
        std::printf("%s: %d checks, %d failures\n", name, g_checks, g_fails);
        std::fflush(stdout);
        return g_fails == 0 ? 0 : 1;
    }

    inline constexpr DWORD kRunChildTimeout = 0xFFFFFFFEu;
    inline constexpr DWORD kRunChildFailed = 0xFFFFFFFFu;

    // Quotes one argument the way CommandLineToArgvW splits it back.
    [[nodiscard]] inline std::wstring QuoteArg(std::wstring_view a)
    {
        if (!a.empty() && a.find_first_of(L" \t\"") == std::wstring_view::npos)
        {
            return std::wstring(a);
        }
        std::wstring out = L"\"";
        size_t slashes = 0;
        for (const wchar_t c : a)
        {
            if (c == L'\\')
            {
                ++slashes;
                continue;
            }
            out.append(c == L'"' ? slashes * 2 + 1 : slashes, L'\\');
            slashes = 0;
            out += c;
        }
        out.append(slashes * 2, L'\\');
        out += L'"';
        return out;
    }

    // Path of the running test exe, used to start it again in a child mode.
    [[nodiscard]] inline std::wstring SelfPath()
    {
        std::wstring buf(MAX_PATH, L'\0');
        for (;;)
        {
            const DWORD n = ::GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
            if (n == 0)
            {
                return {};
            }
            if (n < buf.size())
            {
                buf.resize(n);
                return buf;
            }
            buf.resize(buf.size() * 2);
        }
    }

    struct HandleCloser
    {
        void operator()(HANDLE h) const noexcept
        {
            if (h != nullptr && h != INVALID_HANDLE_VALUE)
            {
                ::CloseHandle(h);
            }
        }
    };
    using UniqueHandle = std::unique_ptr<std::remove_pointer_t<HANDLE>, HandleCloser>;

    [[nodiscard]] inline DWORD RunChild(const std::wstring& commandLine, DWORD timeoutMs, const wchar_t* cwd = nullptr)
    {
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        std::vector<wchar_t> cmd(commandLine.begin(), commandLine.end());
        cmd.push_back(L'\0');
        if (!::CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, cwd, &si, &pi))
        {
            return kRunChildFailed;
        }
        const UniqueHandle process(pi.hProcess);
        const UniqueHandle thread(pi.hThread);
        if (::WaitForSingleObject(process.get(), timeoutMs) != WAIT_OBJECT_0)
        {
            ::TerminateProcess(process.get(), kRunChildTimeout);
            ::WaitForSingleObject(process.get(), 5000);
            return kRunChildTimeout;
        }
        DWORD code = kRunChildFailed;
        if (!::GetExitCodeProcess(process.get(), &code))
        {
            return kRunChildFailed;
        }
        return code;
    }
}

#define CHECK(cond) ::rews::test::Check(static_cast<bool>(cond), #cond, __FILE__, __LINE__)

#define NOTE(...)                                                                                                     \
    do                                                                                                                \
    {                                                                                                                 \
        std::printf("  note ");                                                                                       \
        std::printf(__VA_ARGS__);                                                                                     \
        std::printf("\n");                                                                                            \
    } while (false)
