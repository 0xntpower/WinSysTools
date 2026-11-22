// NtDefs.h -- native API structures and the system-information query (A-M8,
// 1A-L18, D-M14).
//
// The ntdll layouts copied into ProcessExplorer (NtApi.h), PsList
// (ProcessEnum.h), PsKill (ProcessSnapshot.h), WinObj (NtObjMgr.cpp), RamMap and
// Coreinfo, declared once. They are pure OS ABI and carry no fidelity content.
// Every structure has a size check for both x86 and x64, and the key offsets
// are checked too, so a layout that would read the wrong field fails the build
// on the platform where it is wrong. PsKill's copy holds only the x64 layout,
// which is why its Win32 build fails today (build-matrix known failure).
//
// The names follow winternl.h without the leading underscore and in PascalCase
// (UnicodeString, SystemProcessInformation), inside rews::nt, so including this
// next to winternl.h does not collide.
//
//   QuerySystem(infoClass, out)   NtQuerySystemInformation into a byte vector,
//                                 growing to the size the call reports as needed.
//                                 Returns the final NTSTATUS. On success out
//                                 holds exactly the bytes returned.
#pragma once

#include <windows.h>

#include <cstddef>
#include <vector>

namespace rews::nt
{
    using NTSTATUS = LONG;

    inline constexpr NTSTATUS kStatusSuccess = 0;
    inline constexpr NTSTATUS kStatusInfoLengthMismatch = static_cast<NTSTATUS>(0xC0000004L);
    inline constexpr NTSTATUS kStatusBufferTooSmall = static_cast<NTSTATUS>(0xC0000023L);
    inline constexpr NTSTATUS kStatusBufferOverflow = static_cast<NTSTATUS>(0x80000005L);
    inline constexpr NTSTATUS kStatusNoMemory = static_cast<NTSTATUS>(0xC0000017L);
    inline constexpr NTSTATUS kStatusProcedureNotFound = static_cast<NTSTATUS>(0xC000007AL);

    [[nodiscard]] constexpr bool NtSuccess(NTSTATUS st) noexcept
    {
        return st >= 0;
    }

    // SYSTEM_INFORMATION_CLASS values used in the tree.
    inline constexpr ULONG kSystemProcessInformation = 5;
    inline constexpr ULONG kSystemExtendedHandleInformation = 64;

    // OBJECT_INFORMATION_CLASS and PROCESSINFOCLASS values used in the tree.
    inline constexpr ULONG kObjectBasicInformation = 0;
    inline constexpr ULONG kObjectNameInformation = 1;
    inline constexpr ULONG kObjectTypeInformation = 2;
    inline constexpr ULONG kProcessBasicInformation = 0;
    inline constexpr ULONG kProcessCommandLineInformation = 60;

    struct UnicodeString
    {
        USHORT Length;
        USHORT MaximumLength;
        PWSTR Buffer;
    };

    struct ClientId
    {
        HANDLE UniqueProcess;
        HANDLE UniqueThread;
    };

    struct ObjectAttributes
    {
        ULONG Length;
        HANDLE RootDirectory;
        UnicodeString* ObjectName;
        ULONG Attributes;
        PVOID SecurityDescriptor;
        PVOID SecurityQualityOfService;
    };

    struct SystemThreadInformation
    {
        LARGE_INTEGER KernelTime;
        LARGE_INTEGER UserTime;
        LARGE_INTEGER CreateTime;
        ULONG WaitTime;
        PVOID StartAddress;
        ClientId Cid;
        LONG Priority;
        LONG BasePriority;
        ULONG ContextSwitches;
        ULONG ThreadState;
        ULONG WaitReason;
    };

    // SYSTEM_PROCESS_INFORMATION. NumberOfThreads SystemThreadInformation
    // entries follow each record, and NextEntryOffset chains to the next one
    // (zero on the last).
    struct SystemProcessInformation
    {
        ULONG NextEntryOffset;
        ULONG NumberOfThreads;
        LARGE_INTEGER WorkingSetPrivateSize;
        ULONG HardFaultCount;
        ULONG NumberOfThreadsHighWatermark;
        ULONGLONG CycleTime;
        LARGE_INTEGER CreateTime;
        LARGE_INTEGER UserTime;
        LARGE_INTEGER KernelTime;
        UnicodeString ImageName;
        LONG BasePriority;
        HANDLE UniqueProcessId;
        HANDLE InheritedFromUniqueProcessId;
        ULONG HandleCount;
        ULONG SessionId;
        ULONG_PTR UniqueProcessKey;
        SIZE_T PeakVirtualSize;
        SIZE_T VirtualSize;
        ULONG PageFaultCount;
        SIZE_T PeakWorkingSetSize;
        SIZE_T WorkingSetSize;
        SIZE_T QuotaPeakPagedPoolUsage;
        SIZE_T QuotaPagedPoolUsage;
        SIZE_T QuotaPeakNonPagedPoolUsage;
        SIZE_T QuotaNonPagedPoolUsage;
        SIZE_T PagefileUsage;
        SIZE_T PeakPagefileUsage;
        SIZE_T PrivatePageCount;
        LARGE_INTEGER ReadOperationCount;
        LARGE_INTEGER WriteOperationCount;
        LARGE_INTEGER OtherOperationCount;
        LARGE_INTEGER ReadTransferCount;
        LARGE_INTEGER WriteTransferCount;
        LARGE_INTEGER OtherTransferCount;
    };

    struct SystemHandleTableEntryInfoEx
    {
        PVOID Object;
        ULONG_PTR UniqueProcessId;
        ULONG_PTR HandleValue;
        ULONG GrantedAccess;
        USHORT CreatorBackTraceIndex;
        USHORT ObjectTypeIndex;
        ULONG HandleAttributes;
        ULONG Reserved;
    };

    // SYSTEM_HANDLE_INFORMATION_EX. NumberOfHandles entries start at Handles.
    struct SystemHandleInformationEx
    {
        ULONG_PTR NumberOfHandles;
        ULONG_PTR Reserved;
        SystemHandleTableEntryInfoEx Handles[1];
    };

    struct ProcessBasicInformation
    {
        NTSTATUS ExitStatus;
        PVOID PebBaseAddress;
        ULONG_PTR AffinityMask;
        LONG BasePriority;
        ULONG_PTR UniqueProcessId;
        ULONG_PTR InheritedFromUniqueProcessId;
    };

    struct ObjectBasicInformation
    {
        ULONG Attributes;
        ACCESS_MASK GrantedAccess;
        ULONG HandleCount;
        ULONG PointerCount;
        ULONG PagedPoolCharge;
        ULONG NonPagedPoolCharge;
        ULONG Reserved[3];
        ULONG NameInfoSize;
        ULONG TypeInfoSize;
        ULONG SecurityDescriptorSize;
        LARGE_INTEGER CreationTime;
    };

    struct ObjectDirectoryInformation
    {
        UnicodeString Name;
        UnicodeString TypeName;
    };

#if defined(_WIN64)
    static_assert(sizeof(UnicodeString) == 16);
    static_assert(sizeof(ClientId) == 16);
    static_assert(sizeof(ObjectAttributes) == 48);
    static_assert(sizeof(SystemThreadInformation) == 80);
    static_assert(sizeof(SystemProcessInformation) == 256);
    static_assert(offsetof(SystemProcessInformation, CreateTime) == 0x20);
    static_assert(offsetof(SystemProcessInformation, ImageName) == 0x38);
    static_assert(offsetof(SystemProcessInformation, UniqueProcessId) == 0x50);
    static_assert(offsetof(SystemProcessInformation, InheritedFromUniqueProcessId) == 0x58);
    static_assert(offsetof(SystemProcessInformation, HandleCount) == 0x60);
    static_assert(offsetof(SystemProcessInformation, PrivatePageCount) == 0xC8);
    static_assert(sizeof(SystemHandleTableEntryInfoEx) == 40);
    static_assert(offsetof(SystemHandleInformationEx, Handles) == 16);
    static_assert(sizeof(ProcessBasicInformation) == 48);
    static_assert(sizeof(ObjectBasicInformation) == 56);
    static_assert(sizeof(ObjectDirectoryInformation) == 32);
#elif defined(_M_IX86)
    static_assert(sizeof(UnicodeString) == 8);
    static_assert(sizeof(ClientId) == 8);
    static_assert(sizeof(ObjectAttributes) == 24);
    static_assert(sizeof(SystemThreadInformation) == 64);
    static_assert(sizeof(SystemProcessInformation) == 184);
    static_assert(offsetof(SystemProcessInformation, CreateTime) == 0x20);
    static_assert(offsetof(SystemProcessInformation, ImageName) == 0x38);
    static_assert(offsetof(SystemProcessInformation, UniqueProcessId) == 0x44);
    static_assert(offsetof(SystemProcessInformation, InheritedFromUniqueProcessId) == 0x48);
    static_assert(offsetof(SystemProcessInformation, HandleCount) == 0x4C);
    static_assert(offsetof(SystemProcessInformation, PrivatePageCount) == 0x84);
    static_assert(sizeof(SystemHandleTableEntryInfoEx) == 28);
    static_assert(offsetof(SystemHandleInformationEx, Handles) == 8);
    static_assert(sizeof(ProcessBasicInformation) == 24);
    static_assert(sizeof(ObjectBasicInformation) == 56);
    static_assert(sizeof(ObjectDirectoryInformation) == 16);
#endif

    using NtQuerySystemInformationFn = NTSTATUS(NTAPI*)(ULONG, PVOID, ULONG, PULONG);

    // ntdll is always loaded, so GetModuleHandle is enough and loads nothing.
    [[nodiscard]] inline NtQuerySystemInformationFn QuerySystemInformationEntry() noexcept
    {
        static const NtQuerySystemInformationFn fn = []() noexcept
        {
            const HMODULE ntdll = ::GetModuleHandleW(L"ntdll.dll");
            return ntdll == nullptr ? nullptr
                                    : reinterpret_cast<NtQuerySystemInformationFn>(
                                          reinterpret_cast<void*>(::GetProcAddress(ntdll, "NtQuerySystemInformation")));
        }();
        return fn;
    }

    // Query a variably sized information class. The buffer starts at firstGuess
    // and grows to what the call reports as needed, plus slack for records added
    // between calls (processes and handles come and go). A class that reports no
    // size grows by doubling. Gives up after a bounded number of tries or past
    // maxBytes, returning the last status.
    [[nodiscard]] inline NTSTATUS QuerySystem(ULONG infoClass, std::vector<BYTE>& out, ULONG firstGuess = 0x10000,
                                              ULONG maxBytes = 0x40000000)
    {
        out.clear();
        const NtQuerySystemInformationFn query = QuerySystemInformationEntry();
        if (query == nullptr)
        {
            return kStatusProcedureNotFound;
        }
        constexpr ULONG kSlack = 0x10000;
        constexpr int kMaxAttempts = 16;
        ULONG size = firstGuess == 0 ? 0x1000 : firstGuess;
        NTSTATUS st = kStatusInfoLengthMismatch;
        for (int attempt = 0; attempt < kMaxAttempts; ++attempt)
        {
            out.resize(size);
            ULONG needed = 0;
            st = query(infoClass, out.data(), size, &needed);
            if (NtSuccess(st))
            {
                out.resize(needed != 0 && needed <= size ? needed : size);
                return st;
            }
            if (st != kStatusInfoLengthMismatch && st != kStatusBufferTooSmall && st != kStatusBufferOverflow)
            {
                break;
            }
            ULONG next = 0;
            if (needed > size && needed <= maxBytes - kSlack)
            {
                next = needed + kSlack;
            }
            else if (size <= maxBytes / 2)
            {
                next = size * 2;
            }
            else
            {
                st = kStatusNoMemory;
                break;
            }
            size = next;
        }
        out.clear();
        return st;
    }
}
