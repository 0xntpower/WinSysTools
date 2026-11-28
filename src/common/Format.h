// Format.h -- printf formatting into a string sized to fit (B-M3, 1A-L5).
//
//   FormatW(L"%08lX %s", v, name)   std::wstring
//   FormatA("%lu", n)               std::string
//
// The result is measured with _vscwprintf or _vscprintf first and then written
// by the same CRT formatter, so the text is byte-identical to swprintf or
// sprintf into a large enough buffer. It replaces wsprintfW (capped at 1,024
// characters, no floating point) and fixed wchar_t b[32] to b[1024] buffers.
// Output that the old buffer cut short now comes out complete, which needs a
// deviation note where the original truncated too (lead decision: allowed).
//
// Wide format strings keep the Microsoft meaning: %s is a wide string and %S or
// %hs a narrow one, as in every existing call site. That is why this header
// refuses to build with _CRT_STDIO_ISO_WIDE_SPECIFIERS, which would make %s
// narrow and silently change every report.
//
// The format must be a string literal (HRC 9.5). The _Printf_format_string_
// annotation lets /analyze check the arguments. An invalid format makes the CRT
// raise its invalid-parameter handler, as swprintf_s would.
#pragma once

#if defined(_CRT_STDIO_ISO_WIDE_SPECIFIERS)
#error "Format.h needs the Microsoft wide specifiers. Do not define _CRT_STDIO_ISO_WIDE_SPECIFIERS."
#endif

#include <cstdarg>
#include <cstdio>
#include <string>

namespace rews
{
    [[nodiscard]] inline std::wstring FormatV(_In_z_ _Printf_format_string_ const wchar_t* fmt, va_list args)
    {
        va_list sizing{};
        va_copy(sizing, args);
        const int needed = ::_vscwprintf(fmt, sizing);
        va_end(sizing);
        std::wstring out;
        if (needed > 0)
        {
            out.resize(static_cast<size_t>(needed));
            const int written = ::_vsnwprintf_s(out.data(), out.size() + 1, _TRUNCATE, fmt, args);
            out.resize(written < 0 ? 0 : static_cast<size_t>(written));
        }
        return out;
    }

    [[nodiscard]] inline std::string FormatV(_In_z_ _Printf_format_string_ const char* fmt, va_list args)
    {
        va_list sizing{};
        va_copy(sizing, args);
        const int needed = ::_vscprintf(fmt, sizing);
        va_end(sizing);
        std::string out;
        if (needed > 0)
        {
            out.resize(static_cast<size_t>(needed));
            const int written = ::_vsnprintf_s(out.data(), out.size() + 1, _TRUNCATE, fmt, args);
            out.resize(written < 0 ? 0 : static_cast<size_t>(written));
        }
        return out;
    }

    [[nodiscard]] inline std::wstring FormatW(_In_z_ _Printf_format_string_ const wchar_t* fmt, ...)
    {
        va_list args{};
        va_start(args, fmt);
        std::wstring out = FormatV(fmt, args);
        va_end(args);
        return out;
    }

    [[nodiscard]] inline std::string FormatA(_In_z_ _Printf_format_string_ const char* fmt, ...)
    {
        va_list args{};
        va_start(args, fmt);
        std::string out = FormatV(fmt, args);
        va_end(args);
        return out;
    }
}
