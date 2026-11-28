// ProcessList.h -- running-process enumeration for the Select Process picker.
//
// Lists processes with name, PID, owning user, private bytes, working set and
// architecture, matching the columns the original picker shows.
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>
#include <psapi.h>
#include <string>
#include <vector>
#include <algorithm>
#include "MemSnapshot.h"

namespace vm
{
    struct ProcInfo
    {
        DWORD pid = 0;
        std::wstring name;
        std::wstring user;
        std::wstring arch;
        uint64_t privateBytes = 0;
        uint64_t workingSet = 0;
    };

    namespace detail
    {
        // The token user's SID as bytes, empty when the token cannot be read.
        [[nodiscard]] inline std::string TokenSid(HANDLE proc)
        {
            Handle token;
            if (!::OpenProcessToken(proc, TOKEN_QUERY, token.put()))
            {
                return std::string();
            }
            DWORD len = 0;
            static_cast<void>(::GetTokenInformation(token.get(), TokenUser, nullptr, 0, &len));
            if (len == 0)
            {
                return std::string();
            }
            std::vector<BYTE> buf(len);
            if (!::GetTokenInformation(token.get(), TokenUser, buf.data(), len, &len))
            {
                return std::string();
            }
            const auto* tu = reinterpret_cast<const TOKEN_USER*>(buf.data());
            if (!::IsValidSid(tu->User.Sid))
            {
                return std::string();
            }
            const auto* p = static_cast<const char*>(tu->User.Sid);
            return std::string(p, p + ::GetLengthSid(tu->User.Sid));
        }

        // DOMAIN\account for a SID, empty when the lookup fails.
        [[nodiscard]] inline std::wstring SidName(const std::string& sid)
        {
            wchar_t account[256] = {};
            wchar_t domain[256] = {};
            DWORD accLen = static_cast<DWORD>(std::size(account));
            DWORD domLen = static_cast<DWORD>(std::size(domain));
            SID_NAME_USE use{};
            std::vector<BYTE> copy(sid.begin(), sid.end());
            if (!::LookupAccountSidW(nullptr, copy.data(), account, &accLen, domain, &domLen, &use))
            {
                return std::wstring();
            }
            std::wstring result;
            if (domain[0])
            {
                result = domain;
                result += L"\\";
            }
            result += account;
            return result;
        }

        [[nodiscard]] inline std::wstring ProcessArch(HANDLE proc)
        {
            BOOL wow64 = FALSE;
            if (::IsWow64Process(proc, &wow64) && wow64)
            {
                return L"32-bit";
            }
            return L"64-bit";
        }
    } // namespace detail

    // Enumerate processes. Names, private bytes and working sets come from one
    // SystemProcessInformation call, and each account name is looked up once
    // (V-L2). A process that cannot be opened is still listed, with blank
    // user and sizes, as before.
    [[nodiscard]] inline std::vector<ProcInfo> EnumProcesses()
    {
        detail::EnableDebugPrivilege();

        std::vector<ProcInfo> out;
        std::vector<BYTE> buf;
        if (!rews::nt::NtSuccess(rews::nt::QuerySystem(rews::nt::kSystemProcessInformation, buf)))
        {
            return out;
        }
        std::unordered_map<std::string, std::wstring> names;
        size_t offset = 0;
        while (offset + sizeof(rews::nt::SystemProcessInformation) <= buf.size())
        {
            const auto* spi = reinterpret_cast<const rews::nt::SystemProcessInformation*>(buf.data() + offset);
            ProcInfo p;
            p.pid = static_cast<DWORD>(reinterpret_cast<ULONG_PTR>(spi->UniqueProcessId));
            const auto* nameStart = reinterpret_cast<const BYTE*>(spi->ImageName.Buffer);
            if (nameStart >= buf.data() && nameStart + spi->ImageName.Length <= buf.data() + buf.size())
            {
                p.name.assign(spi->ImageName.Buffer, spi->ImageName.Length / sizeof(wchar_t));
            }
            if (p.pid != 0)
            {
                Handle proc(::OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, p.pid));
                if (!proc.valid())
                {
                    proc.reset(::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, p.pid));
                }
                if (proc.valid())
                {
                    const std::string sid = detail::TokenSid(proc.get());
                    if (!sid.empty())
                    {
                        auto [it, fresh] = names.try_emplace(sid);
                        if (fresh)
                        {
                            it->second = detail::SidName(sid);
                        }
                        p.user = it->second;
                    }
                    p.arch = detail::ProcessArch(proc.get());
                    p.privateBytes = spi->PrivatePageCount;
                    p.workingSet = spi->WorkingSetSize;
                }
                out.push_back(std::move(p));
            }
            if (spi->NextEntryOffset == 0)
            {
                break;
            }
            offset += spi->NextEntryOffset;
        }

        std::sort(out.begin(), out.end(),
                  [](const ProcInfo& a, const ProcInfo& b)
                  {
                      int c = _wcsicmp(a.name.c_str(), b.name.c_str());
                      return c < 0 || (c == 0 && a.pid < b.pid);
                  });
        return out;
    }
} // namespace vm
