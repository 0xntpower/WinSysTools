// Modules.h -- the DLL list for one process.
//
// The lower pane's DLL view enumerates the selected process's loaded modules
// with Toolhelp Module32, then reads each module's description and company
// from its version info. This mirrors the original's DLL pane columns.
#pragma once

#include "ProcessData.h"
#include "../common/ScanResult.h"
#include "../common/UniqueHandle.h"
#include <tlhelp32.h>
#include <string>
#include <unordered_map>
#include <vector>

namespace pe
{
    struct ModuleRow
    {
        std::wstring name;
        std::wstring description;
        std::wstring company;
        std::wstring version;
        std::wstring path;
        uint64_t base = 0;
        uint64_t size = 0;
    };

    // Version info read once per module path (P-H1). Owned by one thread.
    // ponytail: never pruned, bounded by the number of distinct module paths on the machine.
    using VersionCache = std::unordered_map<std::wstring, Meta>;

    // versions is null for Find, which shows only the path and would otherwise
    // read version resources from every module of every process. PID 0 has no
    // modules: a Toolhelp snapshot of PID 0 means the calling process.
    [[nodiscard]] inline rews::ScanResult<ModuleRow> EnumModules(DWORD pid, VersionCache* versions)
    {
        rews::ScanResult<ModuleRow> result;
        if (pid == 0)
        {
            return result;
        }
        const rews::UniqueFile snap(::CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid));
        if (!snap)
        {
            result.FailWin32(::GetLastError(), L"CreateToolhelp32Snapshot");
            return result;
        }
        MODULEENTRY32W me{};
        me.dwSize = sizeof(me);
        if (::Module32FirstW(snap.get(), &me))
        {
            do
            {
                ModuleRow m;
                m.name = me.szModule;
                m.path = me.szExePath;
                m.base = reinterpret_cast<uint64_t>(me.modBaseAddr);
                m.size = me.modBaseSize;
                if (versions)
                {
                    auto [it, fresh] = versions->try_emplace(m.path);
                    if (fresh)
                    {
                        ReadVersionInfo(m.path, it->second);
                    }
                    m.description = it->second.description;
                    m.company = it->second.company;
                    m.version = it->second.version;
                }
                result.items.push_back(std::move(m));
            } while (::Module32NextW(snap.get(), &me));
        }
        return result;
    }
} // namespace pe
