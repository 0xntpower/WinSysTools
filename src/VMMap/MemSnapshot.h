// MemSnapshot.h -- the core snapshot engine for the VMMap recreation.
//
// Captures one process's virtual address space by walking it with
// VirtualQueryEx, reads physical-memory (working set) attributes per page with
// QueryWorkingSetEx, classifies each region into the same categories the
// original uses (Image, Mapped File, Shareable, Heap, Managed Heap, Stack,
// Private Data, Page Table, Unusable, Free), and aggregates per-category
// totals. Thread stacks come from each thread's TEB, heaps from the PEB heap
// list. This is the snapshot path only. The original's launch-and-trace
// timeline feature is out of scope.
//
// One capture builds the drive-letter map once and names each mapped or image
// allocation once (V-M1), and reads the working set with one QueryWorkingSet
// call plus one QueryWorkingSetEx call over the resident pages, bucketed into
// the regions afterwards (V-L1).
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winternl.h>
#include <tlhelp32.h>
#include <psapi.h>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
#include <array>
#include <algorithm>
#include "../common/NtDefs.h"
#include "../common/UniqueHandle.h"

#pragma comment(lib, "psapi.lib")
#pragma comment(lib, "advapi32.lib")

namespace vm
{
    enum class Category : int
    {
        Total = 0,
        Image,
        MappedFile,
        Shareable,
        Heap,
        ManagedHeap,
        Stack,
        PrivateData,
        PageTable,
        Unusable,
        Free,
        Count
    };

    constexpr int kCategoryCount = static_cast<int>(Category::Count);

    [[nodiscard]] inline const wchar_t* CategoryName(Category c)
    {
        switch (c)
        {
        case Category::Total:
            return L"Total";
        case Category::Image:
            return L"Image";
        case Category::MappedFile:
            return L"Mapped File";
        case Category::Shareable:
            return L"Shareable";
        case Category::Heap:
            return L"Heap";
        case Category::ManagedHeap:
            return L"Managed Heap";
        case Category::Stack:
            return L"Stack";
        case Category::PrivateData:
            return L"Private Data";
        case Category::PageTable:
            return L"Page Table";
        case Category::Unusable:
            return L"Unusable";
        case Category::Free:
            return L"Free";
        default:
            return L"";
        }
    }

    struct Region
    {
        uint64_t base = 0;
        uint64_t size = 0;
        uint64_t committed = 0;
        uint64_t privateBytes = 0;
        uint64_t totalWs = 0;
        uint64_t privateWs = 0;
        uint64_t shareableWs = 0;
        uint64_t sharedWs = 0;
        uint64_t lockedWs = 0;
        Category category = Category::Free;
        DWORD protect = 0;
        DWORD state = 0;
        DWORD type = 0;
        std::wstring details;
    };

    struct CategoryTotal
    {
        uint64_t size = 0;
        uint64_t committed = 0;
        uint64_t privateBytes = 0;
        uint64_t totalWs = 0;
        uint64_t privateWs = 0;
        uint64_t shareableWs = 0;
        uint64_t sharedWs = 0;
        uint64_t lockedWs = 0;
        uint64_t largest = 0;
        uint32_t blocks = 0;
    };

    struct Snapshot
    {
        DWORD pid = 0;
        std::wstring processName;
        uint64_t committedTotal = 0;
        uint64_t privateTotal = 0;
        uint64_t workingSetTotal = 0;
        std::vector<Region> regions;
        std::array<CategoryTotal, kCategoryCount> totals{};
        bool ok = false;
        std::wstring error;
    };

    // Process, thread and token handles are null when empty, Toolhelp snapshot
    // and file handles INVALID_HANDLE_VALUE (B-L3).
    using Handle = rews::UniqueHandle;
    using FileHandle = rews::UniqueFile;

    namespace detail
    {
        using NtQIPFn = NTSTATUS(NTAPI*)(HANDLE, PROCESSINFOCLASS, PVOID, ULONG, PULONG);
        using NtQITFn = NTSTATUS(NTAPI*)(HANDLE, int, PVOID, ULONG, PULONG);

        // THREAD_BASIC_INFORMATION, which winternl.h does not declare (A-M8).
        struct ThreadBasicInformation
        {
            NTSTATUS ExitStatus;
            PVOID TebBaseAddress;
            rews::nt::ClientId ClientId;
            ULONG_PTR AffinityMask;
            LONG Priority;
            LONG BasePriority;
        };
#if defined(_WIN64)
        static_assert(sizeof(ThreadBasicInformation) == 48);
#elif defined(_M_IX86)
        static_assert(sizeof(ThreadBasicInformation) == 28);
#endif
        static_assert(sizeof(PROCESS_BASIC_INFORMATION) == sizeof(rews::nt::ProcessBasicInformation));

        [[nodiscard]] inline NtQIPFn NtQIP()
        {
            static NtQIPFn fn = reinterpret_cast<NtQIPFn>(
                ::GetProcAddress(::GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationProcess"));
            return fn;
        }
        [[nodiscard]] inline NtQITFn NtQIT()
        {
            static NtQITFn fn = reinterpret_cast<NtQITFn>(
                ::GetProcAddress(::GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationThread"));
            return fn;
        }

        // Best-effort SeDebugPrivilege so more processes are readable without
        // an elevation prompt. A plain failure is fine for same-user targets.
        inline void EnableDebugPrivilege()
        {
            Handle token;
            if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES, token.put()))
            {
                return;
            }
            TOKEN_PRIVILEGES tp{};
            tp.PrivilegeCount = 1;
            if (::LookupPrivilegeValueW(nullptr, SE_DEBUG_NAME, &tp.Privileges[0].Luid))
            {
                tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
                // Without the privilege only same-user processes open, as before.
                static_cast<void>(::AdjustTokenPrivileges(token.get(), FALSE, &tp, 0, nullptr, nullptr));
            }
        }

        // Kernel device names and their drive letters, read once per capture (V-M1).
        using DeviceMap = std::vector<std::pair<std::wstring, std::wstring>>;

        [[nodiscard]] inline DeviceMap BuildDeviceMap()
        {
            DeviceMap map;
            wchar_t drives[256] = {};
            const DWORD len = ::GetLogicalDriveStringsW(static_cast<DWORD>(std::size(drives)) - 1, drives);
            if (len == 0 || len >= std::size(drives))
            {
                return map;
            }
            for (const wchar_t* d = drives; d < drives + len && *d; d += wcslen(d) + 1)
            {
                const wchar_t letter[3] = {d[0], L':', 0};
                wchar_t target[MAX_PATH] = {};
                if (::QueryDosDeviceW(letter, target, static_cast<DWORD>(std::size(target))) != 0)
                {
                    map.emplace_back(target, letter);
                }
            }
            return map;
        }

        // Map a kernel device path (\Device\HarddiskVolumeN\...) to a drive
        // letter path for display.
        [[nodiscard]] inline std::wstring DeviceToDrive(const std::wstring& devicePath, const DeviceMap& map)
        {
            for (const auto& [target, letter] : map)
            {
                const size_t tl = target.size();
                if (devicePath.size() > tl && _wcsnicmp(devicePath.c_str(), target.c_str(), tl) == 0 &&
                    devicePath[tl] == L'\\')
                {
                    return letter + devicePath.substr(tl);
                }
            }
            return devicePath;
        }

        [[nodiscard]] inline std::wstring DeviceToDrive(const std::wstring& devicePath)
        {
            return DeviceToDrive(devicePath, BuildDeviceMap());
        }

        // The file mapped at an allocation, named once per allocation base (V-M1).
        class MappedNames
        {
          public:
            explicit MappedNames(HANDLE proc)
                : proc_(proc)
                , devices_(BuildDeviceMap())
            {
            }

            [[nodiscard]] const std::wstring& Get(LPVOID allocBase)
            {
                auto [it, fresh] = names_.try_emplace(reinterpret_cast<uint64_t>(allocBase));
                if (fresh)
                {
                    wchar_t buf[MAX_PATH] = {};
                    if (::GetMappedFileNameW(proc_, allocBase, buf, static_cast<DWORD>(std::size(buf))) != 0)
                    {
                        it->second = DeviceToDrive(buf, devices_);
                    }
                }
                return it->second;
            }

          private:
            HANDLE proc_;
            DeviceMap devices_;
            std::unordered_map<uint64_t, std::wstring> names_;
        };

        // Thread-stack allocation bases, keyed so a region's AllocationBase
        // marks the whole stack reservation (guard pages included) as Stack.
        // Thread Environment Block bases are collected too, to label them.
        inline void CollectStacks(HANDLE proc, DWORD pid, std::vector<uint64_t>& stackBases,
                                  std::vector<uint64_t>& tebBases)
        {
            NtQITFn q = NtQIT();
            if (!q)
            {
                return;
            }
            FileHandle snap(::CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0));
            if (!snap.valid())
            {
                return;
            }
            THREADENTRY32 te{};
            te.dwSize = sizeof(te);
            for (BOOL more = ::Thread32First(snap.get(), &te); more; more = ::Thread32Next(snap.get(), &te))
            {
                if (te.th32OwnerProcessID != pid)
                {
                    continue;
                }
                Handle th(::OpenThread(THREAD_QUERY_INFORMATION, FALSE, te.th32ThreadID));
                if (!th.valid())
                {
                    continue;
                }
                ThreadBasicInformation tbi{};
                if (q(th.get(), 0 /*ThreadBasicInformation*/, &tbi, sizeof(tbi), nullptr) != 0 || !tbi.TebBaseAddress)
                {
                    continue;
                }
                tebBases.push_back(reinterpret_cast<uint64_t>(tbi.TebBaseAddress));
                // NT_TIB.StackBase sits at offset 8 of the TEB.
                uint64_t stackBase = 0;
                SIZE_T got = 0;
                if (::ReadProcessMemory(proc, static_cast<char*>(tbi.TebBaseAddress) + 8, &stackBase, sizeof(stackBase),
                                        &got) &&
                    got == sizeof(stackBase) && stackBase != 0)
                {
                    MEMORY_BASIC_INFORMATION mbi{};
                    if (::VirtualQueryEx(proc, reinterpret_cast<LPCVOID>(stackBase - 1), &mbi, sizeof(mbi)) ==
                        sizeof(mbi))
                    {
                        stackBases.push_back(reinterpret_cast<uint64_t>(mbi.AllocationBase));
                    }
                }
            }
            std::sort(stackBases.begin(), stackBases.end());
            stackBases.erase(std::unique(stackBases.begin(), stackBases.end()), stackBases.end());
            std::sort(tebBases.begin(), tebBases.end());
            tebBases.erase(std::unique(tebBases.begin(), tebBases.end()), tebBases.end());
        }

        // Heap base addresses from the PEB heap list. Regions whose
        // AllocationBase matches a heap base are classified as Heap. Additional
        // heap segments beyond the primary base are not followed here and show
        // as Private Data.
        inline void CollectHeaps(HANDLE proc, std::vector<uint64_t>& heapBases, uint64_t& pebBase)
        {
            NtQIPFn q = NtQIP();
            if (!q)
            {
                return;
            }
            rews::nt::ProcessBasicInformation pbi{};
            if (q(proc, ProcessBasicInformation, &pbi, sizeof(pbi), nullptr) != 0 || !pbi.PebBaseAddress)
            {
                return;
            }
            pebBase = reinterpret_cast<uint64_t>(pbi.PebBaseAddress);
            // 64-bit PEB: NumberOfHeaps at 0xE8, ProcessHeaps pointer at 0xF0.
            auto* peb = reinterpret_cast<char*>(pbi.PebBaseAddress);
            DWORD count = 0;
            uint64_t heapsPtr = 0;
            SIZE_T got = 0;
            if (!::ReadProcessMemory(proc, peb + 0xE8, &count, sizeof(count), &got) || got != sizeof(count))
            {
                return;
            }
            if (!::ReadProcessMemory(proc, peb + 0xF0, &heapsPtr, sizeof(heapsPtr), &got) || got != sizeof(heapsPtr))
            {
                return;
            }
            if (count == 0 || count > 4096 || heapsPtr == 0)
            {
                return;
            }
            std::vector<uint64_t> arr(count, 0);
            if (::ReadProcessMemory(proc, reinterpret_cast<LPCVOID>(heapsPtr), arr.data(), count * sizeof(uint64_t),
                                    &got))
            {
                for (uint64_t b : arr)
                {
                    if (b != 0)
                    {
                        heapBases.push_back(b);
                    }
                }
            }
            std::sort(heapBases.begin(), heapBases.end());
            heapBases.erase(std::unique(heapBases.begin(), heapBases.end()), heapBases.end());
        }

        // One resident page of the working set.
        struct ResidentPage
        {
            uint64_t va = 0;
            bool shared = false;
            unsigned shareCount = 0;
            bool locked = false;
        };

        // Every resident page, from one QueryWorkingSet call for the list and one
        // QueryWorkingSetEx call over just those pages for the Locked bit, which
        // QueryWorkingSet does not report (V-L1). Sorted by address.
        [[nodiscard]] inline std::vector<ResidentPage> ResidentPages(HANDLE proc, DWORD pageSize)
        {
            std::vector<ResidentPage> pages;
            std::vector<ULONG_PTR> buf(4096);
            bool ok = false;
            for (int attempt = 0; attempt < 8 && !ok; ++attempt)
            {
                ok = ::QueryWorkingSet(proc, buf.data(), static_cast<DWORD>(buf.size() * sizeof(ULONG_PTR))) != FALSE;
                if (!ok)
                {
                    if (::GetLastError() != ERROR_BAD_LENGTH)
                    {
                        return pages;
                    }
                    // The first entry holds the count, plus headroom for pages added meanwhile.
                    buf.resize(static_cast<size_t>(buf[0]) + buf[0] / 8 + 64);
                }
            }
            if (!ok)
            {
                return pages;
            }
            const size_t count = std::min(static_cast<size_t>(buf[0]), buf.size() - 1);
            const auto* blocks = reinterpret_cast<const PSAPI_WORKING_SET_BLOCK*>(buf.data() + 1);
            pages.reserve(count);
            for (size_t i = 0; i < count; ++i)
            {
                ResidentPage p;
                p.va = static_cast<uint64_t>(blocks[i].VirtualPage) * pageSize;
                p.shared = blocks[i].Shared != 0;
                p.shareCount = static_cast<unsigned>(blocks[i].ShareCount);
                pages.push_back(p);
            }
            std::sort(pages.begin(), pages.end(),
                      [](const ResidentPage& a, const ResidentPage& b) { return a.va < b.va; });

            std::vector<PSAPI_WORKING_SET_EX_INFORMATION> ex(pages.size());
            for (size_t i = 0; i < pages.size(); ++i)
            {
                ex[i].VirtualAddress = reinterpret_cast<PVOID>(pages[i].va);
            }
            if (!ex.empty() && ::QueryWorkingSetEx(proc, ex.data(), static_cast<DWORD>(ex.size() * sizeof(ex[0]))))
            {
                for (size_t i = 0; i < pages.size(); ++i)
                {
                    pages[i].locked = ex[i].VirtualAttributes.Valid && ex[i].VirtualAttributes.Locked;
                }
            }
            return pages;
        }

        // Add the resident pages to the committed regions that hold them. The
        // regions are in address order, as VirtualQueryEx returns them.
        inline void BucketWorkingSet(const std::vector<ResidentPage>& pages, std::vector<Region>& regions,
                                     DWORD pageSize)
        {
            for (const ResidentPage& p : pages)
            {
                auto it = std::upper_bound(regions.begin(), regions.end(), p.va,
                                           [](uint64_t va, const Region& r) { return va < r.base; });
                if (it == regions.begin())
                {
                    continue;
                }
                Region& r = *(it - 1);
                if (p.va >= r.base + r.size || r.state != MEM_COMMIT)
                {
                    continue;
                }
                r.totalWs += pageSize;
                if (p.shared)
                {
                    r.shareableWs += pageSize;
                    if (p.shareCount > 1)
                    {
                        r.sharedWs += pageSize;
                    }
                }
                else
                {
                    r.privateWs += pageSize;
                }
                if (p.locked)
                {
                    r.lockedWs += pageSize;
                }
            }
        }
    } // namespace detail

    [[nodiscard]] inline std::wstring ProtectionText(const Region& r)
    {
        if (r.state == MEM_FREE)
        {
            return L"Free";
        }
        if (r.state == MEM_RESERVE)
        {
            return L"Reserved";
        }
        const DWORD base = r.protect & 0xFF;
        std::wstring s;
        switch (base)
        {
        case PAGE_NOACCESS:
            s = L"No access";
            break;
        case PAGE_READONLY:
            s = L"Read";
            break;
        case PAGE_READWRITE:
            s = L"Read/Write";
            break;
        case PAGE_WRITECOPY:
            s = L"Copy on Write";
            break;
        case PAGE_EXECUTE:
            s = L"Execute";
            break;
        case PAGE_EXECUTE_READ:
            s = L"Execute/Read";
            break;
        case PAGE_EXECUTE_READWRITE:
            s = L"Execute/Read/Write";
            break;
        case PAGE_EXECUTE_WRITECOPY:
            s = L"Execute/Copy on Write";
            break;
        default:
            s = L"Read/Write";
            break;
        }
        if (r.protect & PAGE_GUARD)
        {
            s += L"/Guard";
        }
        if (r.protect & PAGE_NOCACHE)
        {
            s += L"/No cache";
        }
        if (r.protect & PAGE_WRITECOMBINE)
        {
            s += L"/Write combine";
        }
        return s;
    }

    // Capture a snapshot of the process's address space.
    [[nodiscard]] inline Snapshot Capture(DWORD pid, const std::wstring& name)
    {
        Snapshot snap;
        snap.pid = pid;
        snap.processName = name;

        detail::EnableDebugPrivilege();

        Handle proc(::OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, pid));
        if (!proc.valid())
        {
            proc.reset(::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
        }
        if (!proc.valid())
        {
            snap.error = L"Unable to open the process. It may require higher privileges.";
            return snap;
        }
        detail::MappedNames mapped(proc.get());

        SYSTEM_INFO si{};
        ::GetSystemInfo(&si);
        const DWORD pageSize = si.dwPageSize ? si.dwPageSize : 4096;
        const uint64_t granularity = si.dwAllocationGranularity ? si.dwAllocationGranularity : 0x10000;
        const uint64_t maxAddr = reinterpret_cast<uint64_t>(si.lpMaximumApplicationAddress);

        std::vector<uint64_t> stackBases;
        std::vector<uint64_t> tebBases;
        std::vector<uint64_t> heapBases;
        uint64_t pebBase = 0;
        detail::CollectStacks(proc.get(), pid, stackBases, tebBases);
        detail::CollectHeaps(proc.get(), heapBases, pebBase);

        auto isStack = [&](uint64_t allocBase)
        {
            return std::binary_search(stackBases.begin(), stackBases.end(), allocBase);
        };
        auto heapIndex = [&](uint64_t allocBase) -> int
        {
            auto it = std::lower_bound(heapBases.begin(), heapBases.end(), allocBase);
            if (it != heapBases.end() && *it == allocBase)
            {
                return static_cast<int>(it - heapBases.begin());
            }
            return -1;
        };

        uint64_t addr = 0;
        MEMORY_BASIC_INFORMATION mbi{};
        while (addr <= maxAddr &&
               ::VirtualQueryEx(proc.get(), reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi)) == sizeof(mbi))
        {
            Region r;
            r.base = reinterpret_cast<uint64_t>(mbi.BaseAddress);
            r.size = mbi.RegionSize;
            r.state = mbi.State;
            r.protect = (mbi.State == MEM_COMMIT) ? mbi.Protect : mbi.AllocationProtect;
            r.type = mbi.Type;
            const uint64_t allocBase = reinterpret_cast<uint64_t>(mbi.AllocationBase);

            if (mbi.State == MEM_COMMIT)
            {
                r.committed = r.size;
            }

            if (mbi.State == MEM_FREE)
            {
                r.category = Category::Free;
            }
            else if (mbi.Type == MEM_IMAGE)
            {
                r.category = Category::Image;
                r.details = mapped.Get(mbi.AllocationBase);
            }
            else if (mbi.Type == MEM_MAPPED)
            {
                r.category = Category::MappedFile;
                r.details = mapped.Get(mbi.AllocationBase);
                if (r.details.empty())
                {
                    r.category = Category::Shareable;
                }
            }
            else // MEM_PRIVATE
            {
                const int heapIdx = heapIndex(allocBase);
                if (isStack(allocBase))
                {
                    r.category = Category::Stack;
                    r.details = L"Thread Stack";
                }
                else if (heapIdx >= 0)
                {
                    r.category = Category::Heap;
                    wchar_t buf[32] = {};
                    swprintf_s(buf, L"Heap ID %d", heapIdx);
                    r.details = buf;
                }
                else
                {
                    r.category = Category::PrivateData;
                    if (pebBase && r.base == pebBase)
                    {
                        r.details = L"Process Environment Block";
                    }
                    else if (std::binary_search(tebBases.begin(), tebBases.end(), r.base))
                    {
                        r.details = L"Thread Environment Block";
                    }
                }
            }

            if (r.type == MEM_PRIVATE && r.state == MEM_COMMIT)
            {
                r.privateBytes = r.committed;
            }

            const uint64_t next = r.base + r.size;
            snap.regions.push_back(std::move(r));
            if (next <= addr)
            {
                break;
            }
            addr = next;
        }

        detail::BucketWorkingSet(detail::ResidentPages(proc.get(), pageSize), snap.regions, pageSize);

        // Aggregate into per-category totals. Free address space is split into a
        // usable Free part and a granularity-locked Unusable part.
        auto add = [&](Category c, const CategoryTotal& v)
        {
            CategoryTotal& t = snap.totals[static_cast<int>(c)];
            t.size += v.size;
            t.committed += v.committed;
            t.privateBytes += v.privateBytes;
            t.totalWs += v.totalWs;
            t.privateWs += v.privateWs;
            t.shareableWs += v.shareableWs;
            t.sharedWs += v.sharedWs;
            t.lockedWs += v.lockedWs;
            t.largest = std::max(t.largest, v.largest);
            t.blocks += v.blocks;
        };

        for (const Region& r : snap.regions)
        {
            if (r.category == Category::Free)
            {
                const uint64_t aligned = (r.base + granularity - 1) & ~(granularity - 1);
                uint64_t unusable = 0;
                if (aligned >= r.base + r.size)
                {
                    unusable = r.size;
                }
                else
                {
                    unusable = aligned - r.base;
                }
                CategoryTotal fu{};
                fu.size = (r.size > unusable) ? (r.size - unusable) : 0;
                fu.blocks = fu.size ? 1 : 0;
                fu.largest = fu.size;
                add(Category::Free, fu);
                if (unusable)
                {
                    CategoryTotal uu{};
                    uu.size = unusable;
                    uu.blocks = 1;
                    uu.largest = unusable;
                    add(Category::Unusable, uu);
                }
                continue;
            }

            CategoryTotal v{};
            v.size = r.size;
            v.committed = r.committed;
            v.privateBytes = r.privateBytes;
            v.totalWs = r.totalWs;
            v.privateWs = r.privateWs;
            v.shareableWs = r.shareableWs;
            v.sharedWs = r.sharedWs;
            v.lockedWs = r.lockedWs;
            v.largest = r.size;
            v.blocks = 1;
            add(r.category, v);
        }

        // The Total row sums the memory-type categories, excluding Free and
        // Unusable address space.
        for (int c = static_cast<int>(Category::Image); c <= static_cast<int>(Category::PageTable); ++c)
        {
            add(Category::Total, snap.totals[c]);
        }

        // Header figures come from the process memory counters for accuracy.
        PROCESS_MEMORY_COUNTERS_EX pmc{};
        pmc.cb = sizeof(pmc);
        if (::GetProcessMemoryInfo(proc.get(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc)))
        {
            snap.privateTotal = pmc.PrivateUsage;
            snap.workingSetTotal = pmc.WorkingSetSize;
        }
        else
        {
            snap.privateTotal = snap.totals[static_cast<int>(Category::Total)].privateBytes;
            snap.workingSetTotal = snap.totals[static_cast<int>(Category::Total)].totalWs;
        }
        snap.committedTotal = snap.totals[static_cast<int>(Category::Total)].committed;

        snap.ok = true;
        return snap;
    }
} // namespace vm
