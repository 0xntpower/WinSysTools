// Settings.h -- where the original keeps its window settings (A-M2).
//
// ADExplorer64.exe 1.52 creates HKCU\Software\MSDART\Active Directory Explorer in
// WinMain (0x140022540) and keeps the handle for the run. The main dialog proc
// (sub_14001B780) reads and writes two values there:
//
//   ExplorerPos    REG_BINARY, the 44-byte WINDOWPLACEMENT from GetWindowPlacement,
//                  read back with a 44-byte buffer and no type check
//   ExplorerSplit  REG_DWORD, the tree and list splitter position, read back as
//                  4 bytes with no type check
//
// The recreation stores its placement and tree width there too, so the two share
// one set of settings. The key also holds the original's PersistantConnections,
// which the recreation neither reads nor writes.
#pragma once

#include <windows.h>

#include <cstring>
#include <optional>
#include <vector>

#include "../common/RegKey.h"

namespace adexplorer
{
    inline constexpr wchar_t kSettingsKey[] = L"Software\\MSDART\\Active Directory Explorer";
    inline constexpr wchar_t kPosValue[] = L"ExplorerPos";
    inline constexpr wchar_t kSplitValue[] = L"ExplorerSplit";

    struct Settings
    {
        bool havePlacement = false;
        WINDOWPLACEMENT placement{};
        bool haveSplit = false;
        int split = 0;
    };

    // Reads whatever is present. A missing key or value leaves that part unset.
    // A placement is taken only when it is exactly one WINDOWPLACEMENT whose
    // length field agrees.
    [[nodiscard]] inline Settings LoadSettings(HKEY root, const wchar_t* sub)
    {
        Settings s;
        rews::RegKey key;
        if (!key.open(root, sub, KEY_QUERY_VALUE))
        {
            return s;
        }
        if (const std::optional<std::vector<BYTE>> pos = key.queryBinary(kPosValue);
            pos && pos->size() == sizeof(WINDOWPLACEMENT))
        {
            WINDOWPLACEMENT wp{};
            std::memcpy(&wp, pos->data(), sizeof(wp));
            if (wp.length == sizeof(wp))
            {
                s.placement = wp;
                s.havePlacement = true;
            }
        }
        if (const std::optional<DWORD> split = key.queryFlags(kSplitValue))
        {
            s.split = static_cast<int>(*split);
            s.haveSplit = true;
        }
        return s;
    }

    // Writes the placement (when present) and the split. Returns false when the
    // key cannot be opened or a value cannot be written.
    [[nodiscard]] inline bool SaveSettings(HKEY root, const wchar_t* sub, const Settings& s)
    {
        rews::RegKey key;
        if (!key.create(root, sub, KEY_SET_VALUE))
        {
            return false;
        }
        bool ok = true;
        if (s.havePlacement)
        {
            ok = key.setBinary(kPosValue, &s.placement, sizeof(s.placement));
        }
        if (s.haveSplit)
        {
            ok = key.setDword(kSplitValue, static_cast<DWORD>(s.split)) && ok;
        }
        return ok;
    }
}
