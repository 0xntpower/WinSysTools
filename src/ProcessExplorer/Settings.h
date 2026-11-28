// Settings.h -- the Process Explorer settings under
// HKCU\Software\Sysinternals\Process Explorer (A-M1).
//
// The value names and types are the ones the tool has always written:
// RefreshRate, ShowLowerPane, LowerPaneView and HighlightDuration as REG_DWORD,
// WindowPlacement and Font as REG_BINARY. A DWORD is read from any value of up
// to four bytes, as before. Every write is checked and Save reports whether all
// of them landed.
#pragma once

#include "../common/RegKey.h"
#include <windows.h>
#include <optional>
#include <vector>

namespace pe
{
    inline constexpr wchar_t kSettingsKey[] = L"Software\\Sysinternals\\Process Explorer";

    struct Settings
    {
        UINT intervalMs = 1000;
        bool showLower = true;
        bool lowerHandles = false;
        DWORD highlightMs = 1000;
        std::optional<WINDOWPLACEMENT> placement;
        std::optional<LOGFONTW> font;
    };

    [[nodiscard]] inline Settings LoadSettings()
    {
        Settings s;
        rews::RegKey k;
        if (!k.open(HKEY_CURRENT_USER, kSettingsKey, KEY_QUERY_VALUE))
        {
            return s;
        }
        if (const auto v = k.queryFlags(L"RefreshRate"))
        {
            s.intervalMs = *v ? *v : 1000;
        }
        if (const auto v = k.queryFlags(L"ShowLowerPane"))
        {
            s.showLower = *v != 0;
        }
        if (const auto v = k.queryFlags(L"LowerPaneView"))
        {
            s.lowerHandles = *v != 0;
        }
        if (const auto v = k.queryFlags(L"HighlightDuration"))
        {
            s.highlightMs = *v ? *v : 1000;
        }
        if (const auto b = k.queryBinary(L"WindowPlacement"); b && b->size() == sizeof(WINDOWPLACEMENT))
        {
            WINDOWPLACEMENT wp{};
            memcpy(&wp, b->data(), sizeof(wp));
            if (wp.length == sizeof(wp))
            {
                s.placement = wp;
            }
        }
        if (const auto b = k.queryBinary(L"Font"); b && b->size() == sizeof(LOGFONTW))
        {
            LOGFONTW lf{};
            memcpy(&lf, b->data(), sizeof(lf));
            lf.lfFaceName[LF_FACESIZE - 1] = L'\0'; // a stored face name may lack its terminator (B-L4)
            if (lf.lfFaceName[0])
            {
                s.font = lf;
            }
        }
        return s;
    }

    // The placement the original starts from before it reads the registry
    // (sub_14007D220 at 0x14007D283): length 44, showCmd 1, everything else zero,
    // and the normal rect 100, 50, 900, 650 scaled from 96 DPI by the screen's
    // LOGPIXELSX and LOGPIXELSY (read at 0x140001626). With no saved value it is
    // applied as is, which is 800 by 600 at 100, 50 at 96 DPI (G1-1).
    inline constexpr int kBaseDpi = 96;

    [[nodiscard]] inline WINDOWPLACEMENT DefaultPlacement(int dpiX, int dpiY)
    {
        WINDOWPLACEMENT wp{};
        wp.length = sizeof(wp);
        wp.showCmd = SW_SHOWNORMAL;
        wp.rcNormalPosition = {::MulDiv(100, dpiX, kBaseDpi), ::MulDiv(50, dpiY, kBaseDpi),
                               ::MulDiv(900, dpiX, kBaseDpi), ::MulDiv(650, dpiY, kBaseDpi)};
        return wp;
    }

    // Returns whether the key opened and every value was written.
    [[nodiscard]] inline bool SaveSettings(const Settings& s)
    {
        rews::RegKey k;
        if (!k.create(HKEY_CURRENT_USER, kSettingsKey, KEY_SET_VALUE))
        {
            return false;
        }
        bool ok = k.setDword(L"RefreshRate", s.intervalMs);
        ok = k.setDword(L"ShowLowerPane", s.showLower ? 1 : 0) && ok;
        ok = k.setDword(L"LowerPaneView", s.lowerHandles ? 1 : 0) && ok;
        ok = k.setDword(L"HighlightDuration", s.highlightMs) && ok;
        if (s.placement)
        {
            ok = k.setBinary(L"WindowPlacement", &*s.placement, sizeof(WINDOWPLACEMENT)) && ok;
        }
        if (s.font)
        {
            ok = k.setBinary(L"Font", &*s.font, sizeof(LOGFONTW)) && ok;
        }
        return ok;
    }
} // namespace pe
