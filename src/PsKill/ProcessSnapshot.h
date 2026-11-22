// PsKill process snapshot and tree walk: the enumeration (sub_1400045F0), the
// name match, and the ancestry walk used by the tree kill (sub_1400046A0). See
// analysis/PsKill.md for the sub_ map. The SYSTEM_PROCESS_INFORMATION layout and
// the growing query come from common/NtDefs.h, which checks the layout on x86
// and x64 alike.
#pragma once

#include "PsKillCommon.h"
#include "../common/ByteReader.h"
#include "../common/NtDefs.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace pskill
{
    // One row of the process snapshot in the form the tool actually uses.
    struct ProcessRecord
    {
        DWORD pid = 0;
        DWORD parentPid = 0;
        long long createTime = 0;
        std::string name;
    };

    // The image name of one record. The UNICODE_STRING points back into the
    // snapshot buffer, so it is read only when it lies wholly inside it.
    [[nodiscard]] inline std::string ImageNameOf(std::span<const BYTE> bytes, const rews::nt::UnicodeString& image)
    {
        if (image.Buffer == nullptr || image.Length == 0 || bytes.empty())
        {
            return {};
        }
        const auto base = reinterpret_cast<std::uintptr_t>(bytes.data());
        const auto at = reinterpret_cast<std::uintptr_t>(image.Buffer);
        if (at < base || at - base > bytes.size() || bytes.size() - (at - base) < image.Length)
        {
            return {};
        }
        std::wstring wide(image.Length / sizeof(wchar_t), L'\0');
        std::memcpy(wide.data(), bytes.data() + (at - base), wide.size() * sizeof(wchar_t));
        const int chars = static_cast<int>(wide.size());
        const int need = ::WideCharToMultiByte(CP_ACP, 0, wide.data(), chars, nullptr, 0, nullptr, nullptr);
        if (need <= 0)
        {
            return {};
        }
        std::string name(static_cast<size_t>(need), '\0');
        if (::WideCharToMultiByte(CP_ACP, 0, wide.data(), chars, name.data(), need, nullptr, nullptr) != need)
        {
            return {};
        }
        return name;
    }

    // Walk the SystemProcessInformation records of a snapshot. Every record and
    // every name is checked against the buffer, so a short or hostile buffer
    // ends the walk instead of reading past it.
    [[nodiscard]] inline std::vector<ProcessRecord> ParseProcessSnapshot(std::span<const BYTE> bytes)
    {
        std::vector<ProcessRecord> records;
        const rews::ByteReader reader(bytes.data(), bytes.size());
        size_t offset = 0;
        for (;;)
        {
            const auto entry = reader.At<rews::nt::SystemProcessInformation>(offset);
            if (!entry)
            {
                break;
            }
            ProcessRecord record;
            record.pid = static_cast<DWORD>(reinterpret_cast<ULONG_PTR>(entry->UniqueProcessId));
            record.parentPid = static_cast<DWORD>(reinterpret_cast<ULONG_PTR>(entry->InheritedFromUniqueProcessId));
            record.createTime = entry->CreateTime.QuadPart;
            record.name = ImageNameOf(bytes, entry->ImageName);
            records.push_back(std::move(record));

            if (entry->NextEntryOffset == 0)
            {
                break;
            }
            offset += entry->NextEntryOffset;
        }
        return records;
    }

    // Build the process snapshot through NtQuerySystemInformation. Mirrors
    // sub_1400045F0, which grows the buffer until the query fits. QuerySystem
    // grows to the size the call reports, so a run makes two or three calls.
    [[nodiscard]] inline std::vector<ProcessRecord> SnapshotProcesses()
    {
        std::vector<BYTE> buffer;
        if (!rews::nt::NtSuccess(rews::nt::QuerySystem(rews::nt::kSystemProcessInformation, buffer)))
        {
            return {};
        }
        return ParseProcessSnapshot(buffer);
    }

    // A process name matches the target when the target is a case-insensitive
    // prefix and the next character is a dot or the end of the name, so "notepad"
    // matches "notepad.exe". Mirrors the strnicmp plus trailing '.' or '\0' test.
    [[nodiscard]] inline bool NameMatches(const std::string& procName, const char* target)
    {
        const size_t len = std::strlen(target);
        if (::_strnicmp(procName.c_str(), target, len) != 0)
        {
            return false;
        }
        const char next = procName.c_str()[len];
        return next == '.' || next == '\0';
    }

    [[nodiscard]] inline const ProcessRecord* FindByPid(const std::vector<ProcessRecord>& procs, DWORD pid)
    {
        for (const auto& p : procs)
        {
            if (p.pid == pid)
            {
                return &p;
            }
        }
        return nullptr;
    }

    // Is candidate the root itself, or a descendant of it? The parent chain of
    // the candidate is climbed until it reaches the root (descendant) or runs out
    // (unrelated). Mirrors the ancestry walk in sub_1400046A0.
    [[nodiscard]] inline bool IsInTree(const std::vector<ProcessRecord>& procs, DWORD candidate, DWORD root)
    {
        DWORD current = candidate;
        for (size_t guard = 0; guard <= procs.size(); ++guard)
        {
            if (current == root)
            {
                return true;
            }
            const ProcessRecord* p = FindByPid(procs, current);
            if (p == nullptr || p->parentPid == 0)
            {
                return false;
            }
            current = p->parentPid;
        }
        return false;
    }

    // The kill set: each PID with the creation time the snapshot saw for it, so
    // the kill can check it still names the same process (S-L35).
    using KillSet = std::map<DWORD, long long>;

    // Collect the PIDs to terminate for a root, applying the creation-time guard
    // from the original: only a process created at or after the root can be part
    // of the root's tree. The root itself is always included.
    inline void CollectTree(const std::vector<ProcessRecord>& procs, DWORD rootPid, long long rootTime, KillSet& out)
    {
        for (const auto& p : procs)
        {
            if (p.createTime >= rootTime && IsInTree(procs, p.pid, rootPid))
            {
                out.emplace(p.pid, p.createTime);
            }
        }
    }
} // namespace pskill
