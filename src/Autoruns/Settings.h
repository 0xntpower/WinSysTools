// Settings.h -- the Autoruns settings under HKCU\Software\Sysinternals\Autoruns
// (A-M1).
//
// The value names are the original's: HideWindowsEntries, HideMicrosoftEntries,
// HideEmptyEntries and AlwaysOnTop as REG_DWORD (read from any value of up to
// four bytes, as before), and WindowPlacement as REG_BINARY. Every write is
// checked and Save reports whether all of them landed.
#pragma once

#include "../common/RegKey.h"
#include <windows.h>
#include <cstring>
#include <optional>
#include <string>

namespace ar
{
    inline constexpr wchar_t kSettingsKey[] = L"Software\\Sysinternals\\Autoruns";

    struct Settings
    {
        bool hideWindows = false;
        bool hideMicrosoft = false;
        bool hideEmpty = false;
        bool alwaysOnTop = false;
        std::optional<WINDOWPLACEMENT> placement;
    };

    [[nodiscard]] inline Settings LoadSettings()
    {
        Settings s;
        rews::RegKey k;
        if (!k.open(HKEY_CURRENT_USER, kSettingsKey, KEY_QUERY_VALUE))
        {
            return s;
        }
        auto flag = [&k](const wchar_t* name, bool& out)
        {
            if (const std::optional<DWORD> v = k.queryFlags(name))
            {
                out = *v != 0;
            }
        };
        flag(L"HideWindowsEntries", s.hideWindows);
        flag(L"HideMicrosoftEntries", s.hideMicrosoft);
        flag(L"HideEmptyEntries", s.hideEmpty);
        flag(L"AlwaysOnTop", s.alwaysOnTop);
        if (const auto b = k.queryBinary(L"WindowPlacement"); b && b->size() == sizeof(WINDOWPLACEMENT))
        {
            WINDOWPLACEMENT wp{};
            std::memcpy(&wp, b->data(), sizeof(wp));
            if (wp.length == sizeof(wp))
            {
                s.placement = wp;
            }
        }
        return s;
    }

    // Returns whether the key opened and every value was written.
    [[nodiscard]] inline bool SaveSettings(const Settings& s)
    {
        rews::RegKey k;
        if (!k.create(HKEY_CURRENT_USER, kSettingsKey, KEY_SET_VALUE))
        {
            return false;
        }
        bool ok = k.setDword(L"HideWindowsEntries", s.hideWindows ? 1 : 0);
        ok = k.setDword(L"HideMicrosoftEntries", s.hideMicrosoft ? 1 : 0) && ok;
        ok = k.setDword(L"HideEmptyEntries", s.hideEmpty ? 1 : 0) && ok;
        ok = k.setDword(L"AlwaysOnTop", s.alwaysOnTop ? 1 : 0) && ok;
        if (s.placement)
        {
            ok = k.setBinary(L"WindowPlacement", &*s.placement, sizeof(WINDOWPLACEMENT)) && ok;
        }
        return ok;
    }

    // Point regedit at a key through its LastKey preference, the documented way
    // to open it there. Returns whether the value was written.
    [[nodiscard]] inline bool SetRegeditLastKey(const std::wstring& path)
    {
        rews::RegKey k;
        return k.create(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Applets\\Regedit",
                        KEY_SET_VALUE) &&
               k.setString(L"LastKey", path);
    }
}
