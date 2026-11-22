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
// worker with a timeout, so a stuck pipe cannot freeze the caller. Each walk owns
// its worker, so the lower pane on the UI thread and Find on its own thread never
// share one.
//
// Tests count handle snapshots by defining PE_HANDLE_SNAPSHOT(buf) before this
// header is included (T-H6). The shipped build uses the default below.
#pragma once

#include "NtApi.h"
#include "../common/ScanResult.h"
#include "../common/UniqueHandle.h"
#include <atomic>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#ifndef PE_HANDLE_SNAPSHOT
#define PE_HANDLE_SNAPSHOT(buf) rews::nt::QuerySystem(ntx::kSystemExtendedHandleInformation, (buf), 0x100000)
#endif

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

    // Workers abandoned so far in this process, across every caller.
    inline std::atomic<int> g_abandonedNameWorkers{0};

    struct HandleRow
    {
        std::wstring type;
        std::wstring name;
        uint64_t handle = 0;
        ULONG access = 0;
    };

    // Resolve a duplicated handle's object type name.
    [[nodiscard]] inline std::wstring QueryHandleType(HANDLE h)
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
        const auto* ti = reinterpret_cast<const ntx::ObjectTypeInformation*>(buf);
        if (!ti->TypeName.Buffer || !ti->TypeName.Length)
        {
            return std::wstring();
        }
        return std::wstring(ti->TypeName.Buffer, ti->TypeName.Length / sizeof(wchar_t));
    }

    // Resolve a duplicated handle's object name. Skipped for the sync pipe
    // access mask to avoid the known NtQueryObject hang.
    [[nodiscard]] inline std::wstring QueryHandleName(HANDLE h, ULONG grantedAccess)
    {
        const ntx::Api& api = ntx::Nt();
        if (!api.QueryObject || grantedAccess == kSyncPipeAccess)
        {
            return std::wstring();
        }
        BYTE stackBuf[sizeof(ntx::ObjectNameInformation) + 1024] = {};
        ULONG len = 0;
        const ntx::NTSTATUS st = api.QueryObject(h, ntx::kObjectNameInformation, stackBuf, sizeof(stackBuf), &len);
        if (st == ntx::kStatusSuccess)
        {
            const auto* ni = reinterpret_cast<const ntx::ObjectNameInformation*>(stackBuf);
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
                const auto* ni = reinterpret_cast<const ntx::ObjectNameInformation*>(heap.data());
                if (ni->Name.Buffer && ni->Name.Length)
                {
                    return std::wstring(ni->Name.Buffer, ni->Name.Length / sizeof(wchar_t));
                }
            }
        }
        return std::wstring();
    }

    // One reusable thread that runs QueryHandleName on request. A worker that
    // timed out is leaked on purpose (its thread still uses the state). An idle
    // one is stopped and joined when its NameQuery goes out of scope.
    struct NameQueryWorker
    {
        rews::UniqueHandle start;
        rews::UniqueHandle done;
        rews::UniqueHandle thread;
        HANDLE target = nullptr;
        ULONG access = 0;
        bool quit = false;
        std::wstring name;

        NameQueryWorker() = default;
        NameQueryWorker(const NameQueryWorker&) = delete;
        NameQueryWorker& operator=(const NameQueryWorker&) = delete;

        ~NameQueryWorker()
        {
            if (thread)
            {
                quit = true;
                if (::SetEvent(start.get()))
                {
                    static_cast<void>(::WaitForSingleObject(thread.get(), INFINITE));
                }
            }
        }

        static DWORD WINAPI Run(LPVOID param)
        {
            auto* self = static_cast<NameQueryWorker*>(param);
            while (::WaitForSingleObject(self->start.get(), INFINITE) == WAIT_OBJECT_0 && !self->quit)
            {
                self->name = QueryHandleName(self->target, self->access);
                if (!::SetEvent(self->done.get()))
                {
                    break;
                }
            }
            return 0;
        }
    };

    // The File name watchdog for one walk. Not shared between threads.
    class NameQuery
    {
      public:
        // Resolve a File handle's name on the worker, waiting at most kNameQueryTimeoutMs.
        [[nodiscard]] std::wstring FileName(HANDLE h, ULONG grantedAccess)
        {
            if (g_abandonedNameWorkers.load() >= kMaxAbandonedWorkers)
            {
                return std::wstring();
            }
            if (!m_worker && !Start())
            {
                return std::wstring();
            }
            m_worker->target = h;
            m_worker->access = grantedAccess;
            if (::SetEvent(m_worker->start.get()) &&
                ::WaitForSingleObject(m_worker->done.get(), kNameQueryTimeoutMs) == WAIT_OBJECT_0)
            {
                return std::move(m_worker->name);
            }
            // ponytail: the stuck thread still uses its state, so the worker is leaked,
            // not freed. kMaxAbandonedWorkers caps the leak per process lifetime.
            static_cast<void>(m_worker.release());
            ++g_abandonedNameWorkers;
            return std::wstring();
        }

        // Name lookup that cannot freeze the caller. File objects are the type whose
        // name query can block, so only they pay the worker round trip.
        [[nodiscard]] std::wstring Name(HANDLE h, ULONG grantedAccess, const std::wstring& type)
        {
            return type == L"File" ? FileName(h, grantedAccess) : QueryHandleName(h, grantedAccess);
        }

      private:
        std::unique_ptr<NameQueryWorker> m_worker;

        [[nodiscard]] bool Start()
        {
            auto w = std::make_unique<NameQueryWorker>();
            w->start.reset(::CreateEventW(nullptr, FALSE, FALSE, nullptr));
            w->done.reset(::CreateEventW(nullptr, FALSE, FALSE, nullptr));
            if (!w->start || !w->done)
            {
                return false;
            }
            w->thread.reset(::CreateThread(nullptr, 0, &NameQueryWorker::Run, w.get(), 0, nullptr));
            if (!w->thread)
            {
                return false;
            }
            m_worker = std::move(w);
            return true;
        }
    };

    // What a walk could not read: the snapshot status and the first owner that
    // could not be opened.
    struct WalkStatus
    {
        ntx::NTSTATUS snapshot = ntx::kStatusSuccess;
        DWORD openError = ERROR_SUCCESS;
    };

    // Walk one handle snapshot. For each handle whose owner passes wantPid, call
    // fn(pid, entry, dup), where dup is the handle duplicated into this process or
    // null when the duplicate fails. An owner is opened once, and owners that cannot
    // be opened for PROCESS_DUP_HANDLE are skipped and the first error kept.
    template <class WantPid, class Fn> [[nodiscard]] inline WalkStatus ForEachHandle(WantPid&& wantPid, Fn&& fn)
    {
        WalkStatus status;
        std::vector<BYTE> buf;
        status.snapshot = PE_HANDLE_SNAPSHOT(buf);
        if (!rews::nt::NtSuccess(status.snapshot) || buf.size() < sizeof(ntx::SystemHandleInformationEx))
        {
            return status;
        }
        const auto* info = reinterpret_cast<const ntx::SystemHandleInformationEx*>(buf.data());
        const size_t room = (buf.size() - offsetof(ntx::SystemHandleInformationEx, Handles)) /
                            sizeof(ntx::SystemHandleTableEntryInfoEx);
        const size_t count = info->NumberOfHandles < room ? info->NumberOfHandles : room;
        const HANDLE self = ::GetCurrentProcess();
        std::unordered_map<ULONG_PTR, rews::UniqueHandle> owners;
        for (size_t i = 0; i < count; ++i)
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
                if (!it->second && status.openError == ERROR_SUCCESS)
                {
                    status.openError = ::GetLastError();
                }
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
            const rews::UniqueHandle dup(raw);
            fn(pid, e, dup.get());
        }
        return status;
    }

    // The handles of one process, with the reason when none could be read.
    [[nodiscard]] inline rews::ScanResult<HandleRow> EnumHandles(DWORD pid)
    {
        rews::ScanResult<HandleRow> result;
        NameQuery names;
        const WalkStatus st = ForEachHandle([pid](DWORD owner) { return owner == pid; },
                                            [&](DWORD, const ntx::SystemHandleTableEntryInfoEx& e, HANDLE dup)
                                            {
                                                HandleRow row;
                                                row.handle = e.HandleValue;
                                                row.access = e.GrantedAccess;
                                                if (dup)
                                                {
                                                    row.type = QueryHandleType(dup);
                                                    row.name = names.Name(dup, e.GrantedAccess, row.type);
                                                }
                                                result.items.push_back(std::move(row));
                                            });
        if (!rews::nt::NtSuccess(st.snapshot))
        {
            result.Fail(HRESULT_FROM_NT(st.snapshot), L"NtQuerySystemInformation");
        }
        else if (st.openError != ERROR_SUCCESS)
        {
            result.FailWin32(st.openError, L"OpenProcess");
        }
        return result;
    }
} // namespace pe
