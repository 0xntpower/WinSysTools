// Strings shared leaf helpers: the scan constants, the Config state, the RAII
// Win32 handle, the stdout-pipe probe, and the printable classifiers.
// See analysis/Strings.md for the sub_ address map.
#pragma once

#include "../common/UniqueHandle.h"

#include <windows.h>

#include <mbstring.h>

#include <array>
#include <vector>

namespace strings
{
    // One file read is capped at this many bytes, matching the original. The
    // buffer holds one extra window so the two-byte Unicode probe at the final
    // index never reads outside the allocation.
    constexpr DWORD kChunkSize = 0xFFFF;
    constexpr int kBufferSize = 0x10000;

    // A printable ASCII byte sits in the inclusive range 0x20 to 0x7E. The
    // original expresses the complement as (unsigned char)(c - 32) > 0x5E.
    constexpr int kAsciiLow = 0x20;
    constexpr int kPrintableSpan = 0x5E;

    // How many files are opened between progress dots on a large scan.
    constexpr int kProgressInterval = 500;
    constexpr int kProgressDots = 3;

    struct Config
    {
        bool asciiSearch = false;   // -a selected
        bool unicodeSearch = false; // -u selected
        bool printOffset = false;   // -o
        bool recurse = false;       // -s
        bool showName = false;      // prefix each line with the file name
        int minLength = 3;          // -n, default 3
        long long startOffset = 0;  // -f, seek before scanning
        long long maxBytes = -1;    // -b, any negative value means scan to end, as in the original
        int filesScanned = 0;       // files opened so far
        int progressState = 0;      // cycles 0..kProgressDots
        bool foundAny = false;      // a string was printed
        // One read buffer for the whole run, zeroed once (C-L7). It holds one byte
        // past the largest read so the two-byte Unicode probe stays inside it.
        std::vector<char> buffer = std::vector<char>(kBufferSize, '\0');
    };

    // A FindFirstFile handle, which FindClose releases (the old shared wrapper
    // passed it to CloseHandle, which leaked it).
    struct FindHandleTraits
    {
        using Handle = HANDLE;
        [[nodiscard]] static Handle Empty() noexcept
        {
            return INVALID_HANDLE_VALUE;
        }
        static void Close(Handle h) noexcept
        {
            ::FindClose(h);
        }
    };
    using FindHandle = rews::UniqueResource<FindHandleTraits>;

    // True when stdout is a pipe. The original routes the banner and the usage
    // lines to stdout in that case and to stderr otherwise.
    [[nodiscard]] inline bool StdoutIsPipe() noexcept
    {
        const HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
        return GetFileType(out) == FILE_TYPE_PIPE;
    }

    [[nodiscard]] inline bool IsPrintableAscii(unsigned char c) noexcept
    {
        return static_cast<unsigned char>(c - kAsciiLow) <= kPrintableSpan;
    }

    // Tests a little-endian 16-bit value with _ismbcprint, adding back 0x7E ('~')
    // which that CRT routine rejects, so the classification matches the original.
    // The answers for all 65,536 values are taken once into a table instead of one
    // CRT call per byte scanned (C-M3). Strings never calls setlocale or _setmbcp,
    // so the table sees the same multibyte code page every later call would.
    [[nodiscard]] inline bool IsPrintableWide(unsigned int value) noexcept
    {
        static const std::array<bool, 0x10000>* const table = []
        {
            static std::array<bool, 0x10000> t{}; // static storage, not 64 KiB of stack
            for (unsigned int c = 0; c < t.size(); ++c)
            {
                t[c] = _ismbcprint(c) != 0 || c == 0x7E;
            }
            return &t;
        }();
        return value < table->size() && (*table)[value];
    }
} // namespace strings
