// Settings.h -- the RamMap settings under HKCU\Software\Sysinternals\RamMap (A-M1).
//
// The one value the tool writes is WindowPlacement (REG_BINARY), the same as
// before. The write is checked and Save reports whether it landed.
#pragma once

#include "../common/RegKey.h"
#include <windows.h>
#include <cstring>
#include <optional>

namespace ram
{
    inline constexpr wchar_t kSettingsKey[] = L"Software\\Sysinternals\\RamMap";

    [[nodiscard]] inline std::optional<WINDOWPLACEMENT> LoadPlacement()
    {
        rews::RegKey k;
        if (!k.open(HKEY_CURRENT_USER, kSettingsKey, KEY_QUERY_VALUE))
        {
            return std::nullopt;
        }
        const auto b = k.queryBinary(L"WindowPlacement");
        if (!b || b->size() != sizeof(WINDOWPLACEMENT))
        {
            return std::nullopt;
        }
        WINDOWPLACEMENT wp{};
        std::memcpy(&wp, b->data(), sizeof(wp));
        if (wp.length != sizeof(wp))
        {
            return std::nullopt;
        }
        return wp;
    }

    // Returns whether the key opened and the value was written.
    [[nodiscard]] inline bool SavePlacement(const WINDOWPLACEMENT& wp)
    {
        rews::RegKey k;
        return k.create(HKEY_CURRENT_USER, kSettingsKey, KEY_SET_VALUE) &&
               k.setBinary(L"WindowPlacement", &wp, sizeof(wp));
    }
}
