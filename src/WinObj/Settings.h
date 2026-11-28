// Settings.h -- the WinObj settings file, where and how the original keeps it (A-M2).
//
// The original (Winobj64.exe 3.14) does not use the registry for its settings.
// sub_1400310B0 builds %LOCALAPPDATA%\Sysinternals\WinObj.ini (CSIDL 28, the
// Sysinternals folder created first), sub_14003B980 reads it and sub_14003BBA0
// writes it, all in section [General]:
//
//   AlwaysOnTop      "%d", 0 or 1, default 0
//   UpdateInterval   "%d" milliseconds, default 2000
//   Font             LOGFONTW (92 bytes) through WritePrivateProfileStruct, all
//                    zero when no font was chosen
//   WindowPlacement  WINDOWPLACEMENT (44 bytes) through WritePrivateProfileStruct
//   Theme            a string, empty by default
//
// The read gives up when the file does not exist (GetFileAttributes), so every
// value keeps its default. The write stops when the first value cannot be
// written. The recreation has no theme, so it writes Theme back as it read it,
// which keeps a theme chosen in the original.
#pragma once

#include <windows.h>
#include <knownfolders.h>
#include <shlobj.h>

#include <memory>
#include <string>

namespace winobj
{
    inline constexpr wchar_t kSection[] = L"General";
    inline constexpr UINT kDefaultIntervalMs = 2000;
    inline constexpr DWORD kThemeChars = 256;

    struct Settings
    {
        bool alwaysOnTop = false;
        UINT intervalMs = kDefaultIntervalMs;
        LOGFONTW font{}; // all zero when no font was chosen
        bool havePlacement = false;
        WINDOWPLACEMENT placement{};
        std::wstring theme;
    };

    // True when a font was chosen, that is when the stored LOGFONT is not the
    // all-zero one the original writes by default.
    [[nodiscard]] inline bool HasFont(const LOGFONTW& lf) noexcept
    {
        return lf.lfFaceName[0] != L'\0' || lf.lfHeight != 0;
    }

    // %LOCALAPPDATA%\Sysinternals\WinObj.ini, creating the Sysinternals folder as
    // the original does. Empty when the folder cannot be found or made.
    [[nodiscard]] inline std::wstring SettingsPath()
    {
        PWSTR raw = nullptr;
        const HRESULT hr = ::SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DEFAULT, nullptr, &raw);
        const std::unique_ptr<wchar_t, decltype(&::CoTaskMemFree)> base(raw, &::CoTaskMemFree);
        if (FAILED(hr) || !base)
        {
            return {};
        }
        const std::wstring dir = std::wstring(base.get()) + L"\\Sysinternals";
        if (!::CreateDirectoryW(dir.c_str(), nullptr) && ::GetLastError() != ERROR_ALREADY_EXISTS)
        {
            return {};
        }
        return dir + L"\\WinObj.ini";
    }

    // Reads ini into s. Returns false, leaving s as it was, when the file does
    // not exist. A value that is missing or malformed keeps its default.
    [[nodiscard]] inline bool LoadSettings(const std::wstring& ini, Settings& s)
    {
        if (ini.empty() || ::GetFileAttributesW(ini.c_str()) == INVALID_FILE_ATTRIBUTES)
        {
            return false;
        }
        const wchar_t* f = ini.c_str();
        s.alwaysOnTop = ::GetPrivateProfileIntW(kSection, L"AlwaysOnTop", 0, f) != 0;
        s.intervalMs = ::GetPrivateProfileIntW(kSection, L"UpdateInterval", static_cast<INT>(kDefaultIntervalMs), f);

        LOGFONTW lf{};
        if (::GetPrivateProfileStructW(kSection, L"Font", &lf, sizeof(lf), f))
        {
            lf.lfFaceName[LF_FACESIZE - 1] = L'\0';
            s.font = lf;
        }

        WINDOWPLACEMENT wp{};
        if (::GetPrivateProfileStructW(kSection, L"WindowPlacement", &wp, sizeof(wp), f) && wp.length == sizeof(wp))
        {
            s.placement = wp;
            s.havePlacement = true;
        }

        std::wstring theme(kThemeChars, L'\0');
        const DWORD n =
            ::GetPrivateProfileStringW(kSection, L"Theme", L"", theme.data(), static_cast<DWORD>(theme.size()), f);
        theme.resize(n);
        s.theme = theme;
        return true;
    }

    // Writes s to ini in the original's order. Returns false when any value
    // could not be written.
    [[nodiscard]] inline bool SaveSettings(const std::wstring& ini, const Settings& s)
    {
        if (ini.empty())
        {
            return false;
        }
        const wchar_t* f = ini.c_str();
        auto writeInt = [f](const wchar_t* name, long long v)
        {
            const std::wstring text = std::to_wstring(v);
            return ::WritePrivateProfileStringW(kSection, name, text.c_str(), f) != FALSE;
        };
        if (!writeInt(L"AlwaysOnTop", s.alwaysOnTop ? 1 : 0))
        {
            return false;
        }
        bool ok = writeInt(L"UpdateInterval", static_cast<int>(s.intervalMs));
        LOGFONTW font = s.font;
        ok = ::WritePrivateProfileStructW(kSection, L"Font", &font, sizeof(font), f) != FALSE && ok;
        if (s.havePlacement)
        {
            WINDOWPLACEMENT wp = s.placement;
            ok = ::WritePrivateProfileStructW(kSection, L"WindowPlacement", &wp, sizeof(wp), f) != FALSE && ok;
        }
        ok = ::WritePrivateProfileStringW(kSection, L"Theme", s.theme.c_str(), f) != FALSE && ok;
        return ok;
    }
}
