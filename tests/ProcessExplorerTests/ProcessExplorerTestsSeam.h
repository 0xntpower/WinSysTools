// ProcessExplorerTestsSeam.h -- forced into every file of ProcessExplorerTests
// (T-H6). It replaces the handle snapshot that Handles.h takes with one that
// counts its calls, so a test can prove Find takes one snapshot per search and
// a refresh tick takes none. The shipped tool never sees this file.
#pragma once

#include <windows.h>
#include <atomic>
#include <vector>
#include "common/NtDefs.h"

inline std::atomic<int> g_peHandleSnapshots{0};

[[nodiscard]] inline rews::nt::NTSTATUS PeCountedHandleSnapshot(std::vector<BYTE>& buf)
{
    ++g_peHandleSnapshots;
    return rews::nt::QuerySystem(rews::nt::kSystemExtendedHandleInformation, buf, 0x100000);
}

#define PE_HANDLE_SNAPSHOT(buf) PeCountedHandleSnapshot(buf)
