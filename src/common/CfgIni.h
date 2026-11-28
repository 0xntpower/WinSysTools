// CfgIni.h -- the original .cfg configuration store (Unicode tools).
//
// The modern utilities keep their settings in a <exe>.cfg INI file next
// to the executable, section [General], not in the registry. Recovered from the
// shared config class present in ProductKeyScanner, WinUpdatesView, SimpleWMIView
// and TaskSchedulerView: each binary imports only GetPrivateProfile*/
// WritePrivateProfile* and has no Reg value-writer, the path is the module path
// with its extension replaced by .cfg, and the /cfg switch overrides that path
// with environment variables expanded.
//
// On-disk format (TaskSchedulerView sub_140016628 / sub_1400161A0 / sub_140008188):
//   integers  -- signed decimal, read with GetPrivateProfileInt
//   strings   -- written directly
//   blobs     -- uppercase hex bytes separated by one space ("%2.2X "), read back
//                by pairing consecutive non-space hex characters. PutBlob ends the
//                value with that last space by default (BlobEnd::TrailingSpace).
//                Some originals cut it (CredentialsFileView FUN_140011e64,
//                WinUpdatesView, TaskSchedulerView, SimpleWMIView), and those
//                tools pass BlobEnd::NoTrailingSpace. Reading is the same for both.
#pragma once

#include <windows.h>

#include <cstdint>
#include <iterator>
#include <string>
#include <vector>

namespace cfgini
{
    inline constexpr wchar_t kSection[] = L"General";

    namespace detail
    {
        // Longest path or value read. Far above any real config, it only stops a
        // runaway growth loop.
        inline constexpr DWORD kMaxChars = 1u << 20;

        // The module path at any length. GetModuleFileNameW truncates silently
        // and reports a full buffer, so grow until the path fits.
        [[nodiscard]] inline std::wstring ModulePath()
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
                if (buf.size() >= kMaxChars)
                {
                    return {};
                }
                buf.resize(buf.size() * 2);
            }
        }

        // A [General] value at any length. GetPrivateProfileStringW returns
        // size - 1 when it had to cut the value, so grow until it does not.
        [[nodiscard]] inline std::wstring ReadValue(const std::wstring& path, const wchar_t* name, const wchar_t* def,
                                                    DWORD firstSize)
        {
            std::wstring buf(firstSize, L'\0');
            for (;;)
            {
                const DWORD n = ::GetPrivateProfileStringW(kSection, name, def, buf.data(),
                                                           static_cast<DWORD>(buf.size()), path.c_str());
                if (n + 1 < buf.size() || buf.size() >= kMaxChars)
                {
                    buf.resize(n);
                    return buf;
                }
                buf.resize(buf.size() * 2);
            }
        }
    }

    [[nodiscard]] inline std::wstring DefaultPath()
    {
        std::wstring path = detail::ModulePath();
        const size_t dot = path.find_last_of(L'.');
        const size_t slash = path.find_last_of(L"\\/");
        if (dot != std::wstring::npos && (slash == std::wstring::npos || dot > slash))
        {
            path.resize(dot);
        }
        return path + L".cfg";
    }

    // Resolve a /cfg argument: expand environment variables, and if the result
    // carries no path separator, anchor it to the current directory (matching the
    // original path builder, for example WinUpdatesView sub_140010D38).
    [[nodiscard]] inline std::wstring Resolve(const std::wstring& arg)
    {
        // ExpandEnvironmentStringsW returns the size it needs, terminator
        // included, so a result larger than the buffer means try again bigger.
        std::wstring path(MAX_PATH, L'\0');
        for (;;)
        {
            const DWORD n = ::ExpandEnvironmentStringsW(arg.c_str(), path.data(), static_cast<DWORD>(path.size()));
            if (n == 0 || n > detail::kMaxChars)
            {
                return arg;
            }
            if (n <= path.size())
            {
                path.resize(n - 1);
                break;
            }
            path.resize(n);
        }
        if (path.find(L'\\') == std::wstring::npos)
        {
            const DWORD need = ::GetCurrentDirectoryW(0, nullptr);
            if (need != 0)
            {
                std::wstring cwd(need, L'\0');
                const DWORD n = ::GetCurrentDirectoryW(need, cwd.data());
                if (n != 0 && n < need)
                {
                    cwd.resize(n);
                    path = cwd + L"\\" + path;
                }
            }
        }
        return path;
    }

    [[nodiscard]] inline int GetInt(const std::wstring& path, const wchar_t* name, int def)
    {
        return static_cast<int>(::GetPrivateProfileIntW(kSection, name, def, path.c_str()));
    }

    inline void PutInt(const std::wstring& path, const wchar_t* name, int value)
    {
        wchar_t buf[16] = {};
        _itow_s(value, buf, 10);
        ::WritePrivateProfileStringW(kSection, name, buf, path.c_str());
    }

    [[nodiscard]] inline std::wstring GetStr(const std::wstring& path, const wchar_t* name,
                                             const wchar_t* def = L"")
    {
        return detail::ReadValue(path, name, def, 4096);
    }

    inline void PutStr(const std::wstring& path, const wchar_t* name, const std::wstring& value)
    {
        ::WritePrivateProfileStringW(kSection, name, value.c_str(), path.c_str());
    }

    enum class BlobEnd
    {
        TrailingSpace,  // "AB CD " as "%2.2X " per byte
        NoTrailingSpace // "AB CD", the last space cut
    };

    inline void PutBlob(const std::wstring& path, const wchar_t* name, const void* data, size_t bytes,
                        BlobEnd end = BlobEnd::TrailingSpace)
    {
        const uint8_t* p = static_cast<const uint8_t*>(data);
        std::wstring hex;
        hex.reserve(bytes * 3);
        wchar_t cell[8] = {};
        for (size_t i = 0; i < bytes; ++i)
        {
            swprintf(cell, std::size(cell), L"%2.2X ", p[i]);
            hex += cell;
        }
        if (end == BlobEnd::NoTrailingSpace && !hex.empty())
        {
            hex.pop_back();
        }
        ::WritePrivateProfileStringW(kSection, name, hex.c_str(), path.c_str());
    }

    [[nodiscard]] inline std::vector<uint8_t> GetBlob(const std::wstring& path, const wchar_t* name)
    {
        const std::wstring buf = detail::ReadValue(path, name, L"", 8200);
        std::vector<uint8_t> out;
        wchar_t pair[3] = {};
        int have = 0;
        for (const wchar_t c : buf)
        {
            if (c == L' ')
            {
                continue;
            }
            pair[have++] = c;
            if (have == 2)
            {
                out.push_back(static_cast<uint8_t>(wcstoul(pair, nullptr, 16)));
                have = 0;
            }
        }
        return out;
    }
}
