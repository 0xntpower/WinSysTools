// ScanResult.h -- what a data layer returns to its frame (A-M5).
//
// Most enumerators return a bare std::vector, so access denied, a missing
// service or a COM failure looks the same as "nothing found". ScanResult keeps
// the rows and adds the first error and where it happened. The type is
// [[nodiscard]], so a caller that drops it gets a compile error under /WX.
//
//   items     the rows read, possibly partial when error is set
//   error     S_OK, or the first failure as an HRESULT. Win32 codes go in
//             through FromWin32
//   where     a short label for the step that failed, such as L"IVssBackupComponents::Query"
//
// Lead decision: the frame shows Describe() in its status bar where it has
// one. Exports stay as the original's, so a failed scan still exports as an
// empty list.
#pragma once

#include <windows.h>

#include <string>
#include <utility>
#include <vector>

namespace rews
{
    template <class T>
    struct [[nodiscard]] ScanResult
    {
        std::vector<T> items;
        HRESULT error = S_OK;
        std::wstring where;

        [[nodiscard]] bool ok() const noexcept
        {
            return SUCCEEDED(error);
        }

        // Record the first failure only, so the root cause is what shows.
        void Fail(HRESULT hr, std::wstring step)
        {
            if (SUCCEEDED(error))
            {
                error = hr;
                where = std::move(step);
            }
        }

        void FailWin32(DWORD code, std::wstring step)
        {
            Fail(HRESULT_FROM_WIN32(code), std::move(step));
        }

        // "<where>: <system message>", or empty when the scan succeeded. A code
        // the system cannot describe shows as 0x%08X.
        [[nodiscard]] std::wstring Describe() const
        {
            if (ok())
            {
                return {};
            }
            wchar_t* text = nullptr;
            const DWORD n = ::FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                                                 FORMAT_MESSAGE_IGNORE_INSERTS,
                                             nullptr, static_cast<DWORD>(error), 0, reinterpret_cast<LPWSTR>(&text), 0,
                                             nullptr);
            std::wstring msg;
            if (n != 0 && text != nullptr)
            {
                msg.assign(text, n);
                while (!msg.empty() && (msg.back() == L'\n' || msg.back() == L'\r' || msg.back() == L' '))
                {
                    msg.pop_back();
                }
            }
            if (text != nullptr)
            {
                ::LocalFree(text);
            }
            if (msg.empty())
            {
                wchar_t hex[16] = {};
                ::swprintf_s(hex, L"0x%08X", static_cast<unsigned int>(error));
                msg = hex;
            }
            return where.empty() ? msg : where + L": " + msg;
        }
    };
}
