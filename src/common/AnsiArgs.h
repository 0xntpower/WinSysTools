// AnsiArgs.h -- enter an ANSI main through wmain without best-fit mapping (B-M5).
//
// The CRT builds char** argv for main() by converting the UTF-16 command line
// with best fit, so a fullwidth quote becomes '"' and a soft hyphen becomes '-'.
// That splits and injects arguments (the WorstFit research). A console tool
// keeps its ANSI body, renames main to AnsiMain, and adds this entry point:
//
//   int wmain(int argc, wchar_t** argv) { return rews::RunAnsiMain(argc, argv, AnsiMain) }
//
// Each argument is narrowed to the ANSI code page with WC_NO_BEST_FIT_CHARS. An
// argument that cannot be represented exactly is refused: the tool prints one
// line on stderr and exits with code 1 before its own code runs (lead decision,
// recorded per tool as a deviation). Arguments the code page can hold reach
// AnsiMain byte-identical to what the CRT would have built.
//
// argv[0], the program path, is never refused. It is narrowed the same way with
// '?' for characters the code page lacks, so a tool run from such a folder still
// starts. Tools only print it.
//
// When the ANSI code page is UTF-8 there is no best fit, and the conversion
// fails closed on unpaired surrogates instead (WC_ERR_INVALID_CHARS).
#pragma once

#include <windows.h>

#include <cstdio>
#include <string>
#include <vector>

namespace rews
{
    namespace detail
    {
        // Narrow one argument. Returns false when it cannot be represented and
        // lossy is not allowed.
        [[nodiscard]] inline bool NarrowArg(UINT acp, const wchar_t* arg, bool allowLossy, std::string& out)
        {
            const bool utf8 = acp == CP_UTF8;
            const DWORD flags = utf8 ? (allowLossy ? 0 : WC_ERR_INVALID_CHARS) : WC_NO_BEST_FIT_CHARS;
            const char* const defaultChar = utf8 ? nullptr : "?";
            BOOL lossy = FALSE;
            BOOL* const lossyOut = utf8 ? nullptr : &lossy;
            const int n = ::WideCharToMultiByte(acp, flags, arg, -1, nullptr, 0, defaultChar, lossyOut);
            if (n <= 0 || (lossy && !allowLossy))
            {
                return false;
            }
            out.assign(static_cast<size_t>(n), '\0');
            lossy = FALSE;
            if (::WideCharToMultiByte(acp, flags, arg, -1, out.data(), n, defaultChar, lossyOut) != n ||
                (lossy && !allowLossy))
            {
                return false;
            }
            out.resize(static_cast<size_t>(n - 1)); // drop the terminator the -1 length counted
            return true;
        }
    }

    using AnsiMainFn = int (*)(int, char**);

    [[nodiscard]] inline int RunAnsiMain(int argc, wchar_t** argv, AnsiMainFn ansiMain)
    {
        const UINT acp = ::GetACP();
        std::vector<std::string> store(static_cast<size_t>(argc > 0 ? argc : 0));
        for (int i = 0; i < argc; ++i)
        {
            if (!detail::NarrowArg(acp, argv[i], i == 0, store[static_cast<size_t>(i)]))
            {
                std::fprintf(stderr, "Argument %d cannot be represented in the ANSI code page.\n", i);
                return 1;
            }
        }
        std::vector<char*> ptrs;
        ptrs.reserve(store.size() + 1);
        for (std::string& s : store)
        {
            ptrs.push_back(s.data());
        }
        ptrs.push_back(nullptr);
        return ansiMain(argc, ptrs.data());
    }
}
