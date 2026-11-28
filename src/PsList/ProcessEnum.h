// PsList process and thread enumeration: the NtQuerySystemInformation layout and
// the one-shot snapshot collection. See analysis/PsList.md for the data-source notes.
#pragma once

#include "../common/NtDefs.h"
#include "../common/PsTools.h"

#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace pslist
{
    // The NT layouts come from common\NtDefs.h, which asserts their size and field
    // offsets for both architectures (A-M8).
    using SystemThreadInfo = rews::nt::SystemThreadInformation;
    using SystemProcessInfo = rews::nt::SystemProcessInformation;

    struct Process
    {
        DWORD pid = 0;
        DWORD parentPid = 0;
        std::string name;
        LONG basePriority = 0;
        ULONG threadCount = 0;
        ULONG handleCount = 0;
        LONGLONG kernelTime = 0;
        LONGLONG userTime = 0;
        LONGLONG createTime = 0;
        ULONGLONG virtualSize = 0;
        ULONGLONG workingSet = 0;
        ULONGLONG pagefile = 0;
        ULONGLONG peakPagefile = 0;
        ULONGLONG nonPagedPool = 0;
        ULONGLONG pagedPool = 0;
        ULONG pageFaults = 0;
        const SystemThreadInfo* threads = nullptr;
    };

    // Base name the original shows: ANSI, without the .exe extension. Idle carries no image name.
    [[nodiscard]] inline std::string ProcessName(const SystemProcessInfo* info)
    {
        const DWORD pid = static_cast<DWORD>(reinterpret_cast<ULONG_PTR>(info->UniqueProcessId));
        if (pid == 0)
        {
            return "Idle";
        }
        if (info->ImageName.Buffer == nullptr || info->ImageName.Length == 0)
        {
            return {};
        }
        const int wideChars = info->ImageName.Length / static_cast<int>(sizeof(WCHAR));
        const int needed =
            ::WideCharToMultiByte(CP_ACP, 0, info->ImageName.Buffer, wideChars, nullptr, 0, nullptr, nullptr);
        std::string name(static_cast<size_t>(needed), '\0');
        ::WideCharToMultiByte(CP_ACP, 0, info->ImageName.Buffer, wideChars, name.data(), needed, nullptr, nullptr);
        if (name.size() >= 4 && ::_stricmp(name.c_str() + name.size() - 4, ".exe") == 0)
        {
            name.resize(name.size() - 4);
        }
        return name;
    }

    // One process snapshot. The size the last snapshot needed is the first guess
    // for the next, so a -s task-manager refresh makes one call per tick instead of
    // two (C-L6). An error gives an empty buffer, as before.
    [[nodiscard]] inline std::vector<BYTE> QueryProcesses()
    {
        static ULONG lastSize = 0x20000;
        std::vector<BYTE> buffer;
        if (!rews::nt::NtSuccess(rews::nt::QuerySystem(rews::nt::kSystemProcessInformation, buffer, lastSize)))
        {
            return {};
        }
        lastSize = std::max<ULONG>(lastSize, static_cast<ULONG>(buffer.size()) + 0x10000);
        return buffer;
    }
    [[nodiscard]] inline std::vector<Process> CollectProcesses(const std::vector<BYTE>& raw)
    {
        std::vector<Process> result;
        size_t offset = 0;
        while (offset + sizeof(SystemProcessInfo) <= raw.size())
        {
            const auto* info = reinterpret_cast<const SystemProcessInfo*>(raw.data() + offset);
            Process p;
            p.pid = static_cast<DWORD>(reinterpret_cast<ULONG_PTR>(info->UniqueProcessId));
            p.parentPid = static_cast<DWORD>(reinterpret_cast<ULONG_PTR>(info->InheritedFromUniqueProcessId));
            p.name = ProcessName(info);
            p.basePriority = info->BasePriority;
            p.threadCount = info->NumberOfThreads;
            p.handleCount = info->HandleCount;
            p.kernelTime = info->KernelTime.QuadPart;
            p.userTime = info->UserTime.QuadPart;
            p.createTime = info->CreateTime.QuadPart;
            p.virtualSize = info->VirtualSize;
            p.workingSet = info->WorkingSetSize;
            p.pagefile = info->PagefileUsage;
            p.peakPagefile = info->PeakPagefileUsage;
            p.nonPagedPool = info->QuotaNonPagedPoolUsage;
            p.pagedPool = info->QuotaPagedPoolUsage;
            p.pageFaults = info->PageFaultCount;
            p.threads = reinterpret_cast<const SystemThreadInfo*>(reinterpret_cast<const BYTE*>(info) +
                                                                  sizeof(SystemProcessInfo));
            result.push_back(std::move(p));
            if (info->NextEntryOffset == 0)
            {
                break;
            }
            offset += info->NextEntryOffset;
        }
        return result;
    }
} // namespace pslist
