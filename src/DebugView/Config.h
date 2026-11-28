// Config.h -- the recreation's live options and their persistence.
//
// The original keeps a single opaque 400-byte "Settings" blob under
// HKCU\Software\Sysinternals\DbgView. This recreation keeps the same key but
// writes readable named values instead, which is a deliberate change noted in
// analysis/DebugView.md. The Sysinternals EULA flag is handled separately, by
// common\Eula.h under HKCU\Software\Sysinternals\DebugView. The key is read and
// written through the shared rews::RegKey, REG_EXPAND_SZ kept as stored and
// only REG_DWORD read as a number, as the tool's own copy did.
#pragma once
#include <windows.h>
#include <cstring>
#include <string>
#include "../common/RegKey.h"
#include "Filter.h"
#include "Columns.h"

struct Config
{
    // capture sources
    bool captureEvents = true;  // master capture toggle
    bool captureWin32 = true;   // user-mode DBWIN source
    bool captureKernel = false; // kernel source, driver out of scope

    // view options
    bool clockTime = false; // false shows elapsed seconds, true wall clock
    bool showMs = false;    // milliseconds in clock-time mode
    bool win32Pids = true;  // show the PID column
    bool autoScroll = true; // keep the newest line in view
    bool hideToolbar = false;
    bool alwaysOnTop = false;
    bool forceCR = true;  // one list line per captured record
    int historyDepth = 0; // 0 means keep everything

    Filter filter;

    int colWidth[kColumnCount] = {52, 95, 56, 760};

    bool havePlacement = false;
    WINDOWPLACEMENT placement{};

    static constexpr const wchar_t* kKey = L"Software\\Sysinternals\\DbgView";

    void load()
    {
        rews::RegKey k;
        if (!k.open(HKEY_CURRENT_USER, kKey, KEY_READ))
        {
            return;
        }
        auto gb = [&](const wchar_t* n, bool def)
        {
            auto v = k.queryDword(n, rews::DwordFrom::Dword);
            return v ? (*v != 0) : def;
        };
        auto gi = [&](const wchar_t* n, int def)
        {
            auto v = k.queryDword(n, rews::DwordFrom::Dword);
            return v ? static_cast<int>(*v) : def;
        };
        auto gs = [&](const wchar_t* n, const std::wstring& def)
        {
            auto v = k.queryString(n, rews::ExpandSz::Keep);
            return v ? *v : def;
        };

        captureEvents = gb(L"CaptureEvents", captureEvents);
        captureWin32 = gb(L"CaptureWin32", captureWin32);
        clockTime = gb(L"ClockTime", clockTime);
        showMs = gb(L"ShowMilliseconds", showMs);
        win32Pids = gb(L"Win32Pids", win32Pids);
        autoScroll = gb(L"AutoScroll", autoScroll);
        hideToolbar = gb(L"HideToolbar", hideToolbar);
        alwaysOnTop = gb(L"AlwaysOnTop", alwaysOnTop);
        forceCR = gb(L"ForceCR", forceCR);
        historyDepth = gi(L"HistoryDepth", historyDepth);

        filter.include = gs(L"Include", filter.include);
        filter.exclude = gs(L"Exclude", filter.exclude);
        filter.highlight = gs(L"Highlight", filter.highlight);

        for (int i = 0; i < kColumnCount; ++i)
        {
            const std::wstring name = L"Col" + std::to_wstring(i);
            colWidth[i] = gi(name.c_str(), colWidth[i]);
        }

        if (auto blob = k.queryBinary(L"WinPos"); blob && blob->size() >= sizeof(WINDOWPLACEMENT))
        {
            std::memcpy(&placement, blob->data(), sizeof(placement));
            placement.length = sizeof(placement);
            havePlacement = true;
        }
    }

    // Returns false when the key cannot be created or any value cannot be written.
    [[nodiscard]] bool save() const
    {
        rews::RegKey k;
        if (!k.create(HKEY_CURRENT_USER, kKey, KEY_READ | KEY_WRITE))
        {
            return false;
        }
        bool ok = true;
        auto sd = [&](const wchar_t* name, DWORD v)
        {
            ok = k.setDword(name, v) && ok;
        };
        sd(L"CaptureEvents", captureEvents);
        sd(L"CaptureWin32", captureWin32);
        sd(L"ClockTime", clockTime);
        sd(L"ShowMilliseconds", showMs);
        sd(L"Win32Pids", win32Pids);
        sd(L"AutoScroll", autoScroll);
        sd(L"HideToolbar", hideToolbar);
        sd(L"AlwaysOnTop", alwaysOnTop);
        sd(L"ForceCR", forceCR);
        sd(L"HistoryDepth", static_cast<DWORD>(historyDepth));
        ok = k.setString(L"Include", filter.include) && ok;
        ok = k.setString(L"Exclude", filter.exclude) && ok;
        ok = k.setString(L"Highlight", filter.highlight) && ok;
        for (int i = 0; i < kColumnCount; ++i)
        {
            const std::wstring name = L"Col" + std::to_wstring(i);
            sd(name.c_str(), static_cast<DWORD>(colWidth[i]));
        }
        if (havePlacement)
        {
            ok = k.setBinary(L"WinPos", &placement, sizeof(placement)) && ok;
        }
        return ok;
    }
};
