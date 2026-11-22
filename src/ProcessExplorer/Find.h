// Find.h -- the search behind Find Handle or DLL.
//
// Every listed process's module paths and handle names are matched against a
// lower-case substring. All handles come from one snapshot (P-C1), and module
// version info is never read, since Find shows only the path. The search runs on
// a worker thread (Q-M18), so it reads its own copy of the process list and
// checks the stop token between steps.
#pragma once

#include "Handles.h"
#include "Modules.h"
#include <algorithm>
#include <cwctype>
#include <stop_token>
#include <string>
#include <unordered_map>
#include <vector>

namespace pe
{
    struct FindTarget
    {
        DWORD pid = 0;
        std::wstring name;
    };

    struct FindHit
    {
        DWORD pid = 0;
        std::wstring process;
        std::wstring type;
        std::wstring name;
    };

    [[nodiscard]] inline std::wstring LowerText(std::wstring s)
    {
        std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
        return s;
    }

    // Hits in the original's order: per process, DLLs first and then handles.
    // want must already be lower case. A stop request ends the search early with
    // the hits found so far.
    [[nodiscard]] inline std::vector<FindHit> FindHandlesAndDlls(const std::vector<FindTarget>& procs,
                                                                const std::wstring& want, std::stop_token stop)
    {
        std::vector<FindHit> hits;
        if (want.empty())
        {
            return hits;
        }
        std::unordered_map<DWORD, size_t> slot;
        for (size_t i = 0; i < procs.size(); ++i)
        {
            slot.emplace(procs[i].pid, i);
        }
        std::vector<std::vector<HandleRow>> handleHits(procs.size());
        NameQuery names;
        static_cast<void>(ForEachHandle([&](DWORD pid) { return !stop.stop_requested() && slot.count(pid) != 0; },
                                        [&](DWORD pid, const ntx::SystemHandleTableEntryInfoEx& e, HANDLE dup)
                                        {
                                            if (!dup)
                                            {
                                                return;
                                            }
                                            HandleRow h;
                                            h.type = QueryHandleType(dup);
                                            h.name = names.Name(dup, e.GrantedAccess, h.type);
                                            if (!h.name.empty() && LowerText(h.name).find(want) != std::wstring::npos)
                                            {
                                                handleHits[slot.at(pid)].push_back(std::move(h));
                                            }
                                        }));
        for (size_t i = 0; i < procs.size() && !stop.stop_requested(); ++i)
        {
            const FindTarget& p = procs[i];
            for (const ModuleRow& mod : EnumModules(p.pid, nullptr).items)
            {
                if (LowerText(mod.path).find(want) != std::wstring::npos)
                {
                    hits.push_back({p.pid, p.name, L"DLL", mod.path});
                }
            }
            for (HandleRow& h : handleHits[i])
            {
                hits.push_back({p.pid, p.name, std::move(h.type), std::move(h.name)});
            }
        }
        return hits;
    }
} // namespace pe
