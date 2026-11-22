// NtApi.h -- the native-API surface the data engine needs from ntdll.
//
// Process Explorer gathers everything in one shot through
// NtQuerySystemInformation. The structure layouts and the growing system query
// come from the shared common\NtDefs.h, which checks every size for x86 and x64.
// This header keeps the two object-information records only this tool reads,
// with their own size checks, and lazily binds NtQueryObject and
// NtQueryInformationProcess by name.
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include "../common/NtDefs.h"

namespace ntx
{
    using rews::nt::NTSTATUS;
    using rews::nt::kStatusSuccess;
    using rews::nt::kStatusInfoLengthMismatch;
    using rews::nt::kSystemProcessInformation;
    using rews::nt::kSystemExtendedHandleInformation;
    using rews::nt::kObjectNameInformation;
    using rews::nt::kObjectTypeInformation;
    using rews::nt::kProcessBasicInformation;
    using rews::nt::kProcessCommandLineInformation;

    using ClientId = rews::nt::ClientId;
    using UnicodeString = rews::nt::UnicodeString;
    using SystemThreadInformation = rews::nt::SystemThreadInformation;
    using SystemProcessInformation = rews::nt::SystemProcessInformation;
    using SystemHandleTableEntryInfoEx = rews::nt::SystemHandleTableEntryInfoEx;
    using SystemHandleInformationEx = rews::nt::SystemHandleInformationEx;
    using ProcessBasicInformationBlock = rews::nt::ProcessBasicInformation;

    struct ObjectNameInformation
    {
        UnicodeString Name;
    };

    struct ObjectTypeInformation
    {
        UnicodeString TypeName;
        ULONG Reserved[22];
    };

#if defined(_WIN64)
    static_assert(sizeof(ObjectNameInformation) == 16);
    static_assert(sizeof(ObjectTypeInformation) == 104);
#elif defined(_M_IX86)
    static_assert(sizeof(ObjectNameInformation) == 8);
    static_assert(sizeof(ObjectTypeInformation) == 96);
#endif

    using NtQueryObjectFn = NTSTATUS(NTAPI*)(HANDLE, ULONG, PVOID, ULONG, PULONG);
    using NtQueryInformationProcessFn = NTSTATUS(NTAPI*)(HANDLE, ULONG, PVOID, ULONG, PULONG);

    // Lazily resolved ntdll entry points, bound once on first use.
    struct Api
    {
        NtQueryObjectFn QueryObject = nullptr;
        NtQueryInformationProcessFn QueryInformationProcess = nullptr;
    };

    [[nodiscard]] inline const Api& Nt()
    {
        static const Api api = []() noexcept
        {
            Api a{};
            if (HMODULE nt = ::GetModuleHandleW(L"ntdll.dll"))
            {
                a.QueryObject =
                    reinterpret_cast<NtQueryObjectFn>(reinterpret_cast<void*>(::GetProcAddress(nt, "NtQueryObject")));
                a.QueryInformationProcess = reinterpret_cast<NtQueryInformationProcessFn>(
                    reinterpret_cast<void*>(::GetProcAddress(nt, "NtQueryInformationProcess")));
            }
            return a;
        }();
        return api;
    }
} // namespace ntx
