// Settings.h -- the VMMap settings under HKCU\Software\Sysinternals\VMMap (A-M1).
//
// The value names and types are the ones the tool has always written:
// ShowFreeRegions as REG_DWORD (read from any value of up to four bytes, as
// before), WindowPlacement and Font as REG_BINARY. Every write is checked and
// Save reports whether all of them landed.
#pragma once

#include "../common/RegKey.h"
#include "../common/UniqueHandle.h"
#include <windows.h>
#include <cstring>
#include <optional>

namespace vm
{
    inline constexpr wchar_t kSettingsKey[] = L"Software\\Sysinternals\\VMMap";

    struct Settings
    {
        bool showFree = false;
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
        if (const std::optional<DWORD> v = k.queryFlags(L"ShowFreeRegions"))
        {
            s.showFree = *v != 0;
        }
        if (const auto b = k.queryBinary(L"WindowPlacement"); b && b->size() == sizeof(WINDOWPLACEMENT))
        {
            WINDOWPLACEMENT wp{};
            std::memcpy(&wp, b->data(), sizeof(wp));
            if (wp.length == sizeof(wp))
            {
                s.placement = wp;
            }
        }
        if (const auto b = k.queryBinary(L"Font"); b && b->size() == sizeof(LOGFONTW))
        {
            LOGFONTW lf{};
            std::memcpy(&lf, b->data(), sizeof(lf));
            lf.lfFaceName[LF_FACESIZE - 1] = L'\0'; // a stored face name may lack its terminator (B-L4)
            if (lf.lfFaceName[0])
            {
                s.font = lf;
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
        bool ok = k.setDword(L"ShowFreeRegions", s.showFree ? 1 : 0);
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

    // Trim a process's working set, the Empty Working Set command. Returns the
    // Win32 error, ERROR_SUCCESS when the trim went through.
    [[nodiscard]] inline DWORD EmptyWorkingSet(DWORD pid)
    {
        rews::UniqueHandle proc(::OpenProcess(PROCESS_SET_QUOTA | PROCESS_QUERY_INFORMATION, FALSE, pid));
        if (!proc)
        {
            return ::GetLastError();
        }
        if (!::SetProcessWorkingSetSize(proc.get(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1)))
        {
            return ::GetLastError();
        }
        return ERROR_SUCCESS;
    }
}
