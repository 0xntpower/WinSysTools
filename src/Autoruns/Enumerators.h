// Enumerators.h -- the autostart providers this recreation reads.
//
// EnumerateAll walks the in-scope providers (Logon, Services, Drivers,
// Scheduled Tasks and Winlogon) and returns their locations in the order the
// original lays the tabs out. Every call is strictly read-only. The returned
// entries carry no signature yet, the caller fills that on a background thread.
//
// It runs on the scan worker (Q-M18): progress reports each category as it
// starts, stop ends the scan between providers and between entries, and the
// result carries the first provider that failed, so the status bar can say why
// a list is empty (A-M5).
#pragma once

#include "AutorunEntry.h"
#include "../common/ScanResult.h"
#include <functional>
#include <stop_token>
#include <string>
#include <vector>

namespace ar
{
    using ScanProgress = std::function<void(Category)>;

    [[nodiscard]] rews::ScanResult<Location> EnumerateAll(std::stop_token stop = {}, const ScanProgress& progress = {});

    // Turn a configured command line into the full path of its image. A bare
    // name is looked up in System32, the Windows folder and App Paths only, the
    // way Windows starts it, never in the current folder or this tool's own
    // folder (S-L33). Exposed for the tests.
    [[nodiscard]] std::wstring ResolveImage(const std::wstring& raw);
}
