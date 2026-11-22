// SafeName.h -- the attachment file name a save may use (S-H2, T-H3).
//
// The attachment name comes from the sender. SafeLeaf reduces it to one file
// name inside the chosen folder: no path part, no drive or stream colon, no
// characters Windows rejects, no trailing dots or spaces, and no bare device
// name. CreateUnique creates that file in the folder without ever replacing an
// existing one, adding " (2)", " (3)" and so on before the extension.
#pragma once
#include <windows.h>
#include <cwchar>
#include <cwctype>
#include <string>

namespace oav
{
    // How many " (n)" variants to try before giving up on one attachment.
    inline constexpr int kMaxNameTries = 1000;

    [[nodiscard]] inline std::wstring SafeLeaf(std::wstring name)
    {
        const size_t cut = name.find_last_of(L"\\/");
        if (cut != std::wstring::npos) name.erase(0, cut + 1);
        for (wchar_t& c : name)
        {
            if (c < 32 || std::wcschr(L"<>:\"|?*", c)) c = L'_';
        }
        while (!name.empty() && (name.back() == L'.' || name.back() == L' ')) name.pop_back();
        if (name.empty()) return L"attachment";

        std::wstring stem = name.substr(0, name.find(L'.'));
        while (!stem.empty() && stem.back() == L' ') stem.pop_back();
        for (wchar_t& c : stem) c = static_cast<wchar_t>(::towupper(c));
        static const wchar_t* const kDevices[] = {
            L"CON", L"PRN", L"AUX", L"NUL", L"COM1", L"COM2", L"COM3", L"COM4", L"COM5", L"COM6", L"COM7",
            L"COM8", L"COM9", L"LPT1", L"LPT2", L"LPT3", L"LPT4", L"LPT5", L"LPT6", L"LPT7", L"LPT8", L"LPT9",
        };
        for (const wchar_t* d : kDevices)
        {
            if (stem == d) return L"_" + name;
        }
        return name;
    }

    // Returns INVALID_HANDLE_VALUE when no name could be created. The handle is
    // open for writing and the caller closes it.
    [[nodiscard]] inline HANDLE CreateUnique(const std::wstring& folder, const std::wstring& name, std::wstring& pathOut)
    {
        std::wstring base = folder;
        if (!base.empty() && base.back() != L'\\') base += L'\\';
        const std::wstring leaf = SafeLeaf(name);
        const size_t dot = leaf.find_last_of(L'.');
        const bool hasExt = dot != std::wstring::npos && dot != 0;
        const std::wstring stem = hasExt ? leaf.substr(0, dot) : leaf;
        const std::wstring ext = hasExt ? leaf.substr(dot) : std::wstring();
        for (int n = 1; n <= kMaxNameTries; ++n)
        {
            pathOut = base + (n == 1 ? leaf : stem + L" (" + std::to_wstring(n) + L")" + ext);
            HANDLE h = ::CreateFileW(pathOut.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                     FILE_ATTRIBUTE_NORMAL, nullptr);
            if (h != INVALID_HANDLE_VALUE) return h;
            if (::GetLastError() != ERROR_FILE_EXISTS) break;
        }
        return INVALID_HANDLE_VALUE;
    }
}
