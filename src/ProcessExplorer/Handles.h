// Handles.h -- handle enumeration for the lower pane and for Find.
//
// SystemExtendedHandleInformation returns every handle on the machine with its
// owning PID and object-type index in one call. ForEachHandle walks one such
// snapshot, opens each wanted owner once, and duplicates each handle into this
// process so NtQueryObject can resolve its type and name. The lower pane asks for
// one PID, Find asks for every PID from the same single snapshot.
//
// A File object's name query can block for as long as another thread holds a
// synchronous I/O on it. Like the original, File names are queried on a watchdog
// worker with a timeout, so a stuck pipe cannot freeze the window.
#pragma once

#include "NtApi.h"
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace pe
{
    // GrantedAccess value of a synchronous pipe/file handle whose name query
    // can block NtQueryObject indefinitely. Skipped outright, so the common case
    // never costs a worker timeout.
    inline constexpr ULONG kSyncPipeAccess = 0x0012019F;

    // How long one File name query may run before its worker is abandoned.
    inline constexpr DWORD kNameQueryTimeoutMs = 200;

    // After this many abandoned workers File names are no longer queried, so a
    // process full of stuck pipes cannot park an unbounded number of threads.
    inline constexpr int kMaxAbandonedWorkers = 8;

    struct HandleCloser
    {
        void operator()(HANDLE h) const noexcept
        {
            if (h)
            {
                ::CloseHandle(h);
            }
        }
    };
    using UniqueHandle = std::unique_ptr<void, HandleCloser>;

    struct HandleRow
    {
        std::wstring type;
        std::wstring name;
        uint64_t handle = 0;
        ULONG access = 0;
    };

    // Resolve a duplicated handle's object type name.
    inline std::wstring QueryHandleType(HANDLE h)
    {
        const ntx::Api& api = ntx::Nt();
        if (!api.QueryObject)
        {
            return std::wstring();
        }
        BYTE buf[sizeof(ntx::ObjectTypeInformation) + 256] = {};
        ULONG len = 0;
        if (api.QueryObject(h, ntx::kObjectTypeInformation, buf, sizeof(buf), &len) != ntx::kStatusSuccess)
        {
            return std::wstring();
        }
        auto* ti = reinterpret_cast<ntx::ObjectTypeInformation*>(buf);
        if (!ti->TypeName.Buffer || !ti->TypeName.Length)
        {
            return std::wstring();
        }
        return std::wstring(ti->TypeName.Buffer, ti->TypeName.Length / sizeof(wchar_t));
    }

    // Resolve a duplicated handle's object name. Skipped for the sync pipe
    // access mask to avoid the known NtQueryObject hang.
    inline std::wstring QueryHandleName(HANDLE h, ULONG grantedAccess)
    {
        const ntx::Api& api = ntx::Nt();
        if (!api.QueryObject || grantedAccess == kSyncPipeAccess)
        {
            return std::wstring();
        }
        BYTE stackBuf[sizeof(ntx::ObjectNameInformation) + 1024] = {};
        ULONG len = 0;
        ntx::NTSTATUS st = api.QueryObject(h, ntx::kObjectNameInformation, stackBuf, sizeof(stackBuf), &len);
        if (st == ntx::kStatusSuccess)
        {
            auto* ni = reinterpret_cast<ntx::ObjectNameInformation*>(stackBuf);
            if (ni->Name.Buffer && ni->Name.Length)
            {
                return std::wstring(ni->Name.Buffer, ni->Name.Length / sizeof(wchar_t));
            }
            return std::wstring();
        }
        if (len > sizeof(stackBuf))
        {
            std::vector<BYTE> heap(len);
            if (api.QueryObject(h, ntx::kObjectNameInformation, heap.data(), len, &len) == ntx::kStatusSuccess)
            {
                auto* ni = reinterpret_cast<ntx::ObjectNameInformation*>(heap.data());
                if (ni->Name.Buffer && ni->Name.Length)
                {
                    return std::wstring(ni->Name.Buffer, ni->Name.Length / sizeof(wchar_t));
                }
            }
        }
        return std::wstring();
    }

    // One reusable thread that runs QueryHandleName on request.
    struct NameQueryWorker
    {
        UniqueHandle start;
        UniqueHandle done;
        HANDLE target = nullptr;
        ULONG access = 0;
        std::wstring name;

        static DWORD WINAPI Run(LPVOID param)
        {
            auto* self = static_cast<NameQueryWorker*>(param);
            while (::WaitForSingleObject(self->start.get(), INFINITE) == WAIT_OBJECT_0)
            {
                self->name = QueryHandleName(self->target, self->access);
                ::SetEvent(self->done.get());
            }
            return 0;
        }
    };

    // Resolve a File handle's name on the worker, waiting at most kNameQueryTimeoutMs.
    // UI thread only, the worker state is not shared between callers.
    inline std::wstring QueryFileNameTimed(HANDLE h, ULONG grantedAccess)
    {
        static std::unique_ptr<NameQueryWorker> worker;
        static int abandoned = 0;
        if (abandoned >= kMaxAbandonedWorkers)
        {
            return std::wstring();
        }
        if (!worker)
        {
            auto w = std::make_unique<NameQueryWorker>();
            w->start.reset(::CreateEventW(nullptr, FALSE, FALSE, nullptr));
            w->done.reset(::CreateEventW(nullptr, FALSE, FALSE, nullptr));
            if (!w->start || !w->done)
            {
                return std::wstring();
            }
            UniqueHandle thread(::CreateThread(nullptr, 0, &NameQueryWorker::Run, w.get(), 0, nullptr));
            if (!thread)
            {
                return std::wstring();
            }
            worker = std::move(w);
        }
        worker->target = h;
        worker->access = grantedAccess;
        ::SetEvent(worker->start.get());
        if (::WaitForSingleObject(worker->done.get(), kNameQueryTimeoutMs) == WAIT_OBJECT_0)
        {
            return std::move(worker->name);
        }
        // ponytail: the stuck thread still uses its state, so the worker is leaked,
        // not freed. kMaxAbandonedWorkers caps the leak per process lifetime.
        static_cast<void>(worker.release());
        ++abandoned;
        return std::wstring();
    }

    // Name lookup that cannot freeze the caller. File objects are the type whose
    // name query can block, so only they pay the worker round trip.
    inline std::wstring QueryHandleNameSafe(HANDLE h, ULONG grantedAccess, const std::wstring& type)
    {
        return type == L"File" ? QueryFileNameTimed(h, grantedAccess) : QueryHandleName(h, grantedAccess);
    }

    // Walk one handle snapshot. For each handle whose owner passes wantPid, call
    // fn(pid, entry, dup), where dup is the handle duplicated into this process or
    // null when the duplicate fails. An owner is opened once, and owners that cannot
    // be opened for PROCESS_DUP_HANDLE are skipped.
    template <class WantPid, class Fn> inline void ForEachHandle(WantPid&& wantPid, Fn&& fn)
    {
        std::vector<BYTE> buf = ntx::QuerySystem(ntx::kSystemExtendedHandleInformation, 0x100000);
        if (buf.empty())
        {
            return;
        }
        const auto* info = reinterpret_cast<const ntx::SystemHandleInformationEx*>(buf.data());
        const HANDLE self = ::GetCurrentProcess();
        std::unordered_map<ULONG_PTR, UniqueHandle> owners;
        for (ULONG_PTR i = 0; i < info->NumberOfHandles; ++i)
        {
            const ntx::SystemHandleTableEntryInfoEx& e = info->Handles[i];
            const DWORD pid = static_cast<DWORD>(e.UniqueProcessId);
            if (!wantPid(pid))
            {
                continue;
            }
            auto [it, fresh] = owners.try_emplace(e.UniqueProcessId);
            if (fresh)
            {
                it->second.reset(::OpenProcess(PROCESS_DUP_HANDLE, FALSE, pid));
            }
            if (!it->second)
            {
                continue;
            }
            HANDLE raw = nullptr;
            if (!::DuplicateHandle(it->second.get(), reinterpret_cast<HANDLE>(e.HandleValue), self, &raw, 0, FALSE,
                                   DUPLICATE_SAME_ACCESS))
            {
                raw = nullptr;
            }
            const UniqueHandle dup(raw);
            fn(pid, e, dup.get());
        }
    }

    [[nodiscard]] inline std::vector<HandleRow> EnumHandles(DWORD pid)
    {
        std::vector<HandleRow> rows;
        ForEachHandle([pid](DWORD owner) { return owner == pid; },
                      [&rows](DWORD, const ntx::SystemHandleTableEntryInfoEx& e, HANDLE dup) {
                          HandleRow row;
                          row.handle = e.HandleValue;
                          row.access = e.GrantedAccess;
                          if (dup)
                          {
                              row.type = QueryHandleType(dup);
                              row.name = QueryHandleNameSafe(dup, e.GrantedAccess, row.type);
                          }
                          rows.push_back(std::move(row));
                      });
        return rows;
    }
} // namespace pe
