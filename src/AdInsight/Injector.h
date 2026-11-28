// Injector.h -- drops the embedded hook DLL and places it into a process.
//
// This mirrors the original's structure: the GUI carries ADInsightDll.dll as a
// BINRES resource, writes it to the temp directory, schedules it for delete on
// reboot, and loads it. The original then installs a system-wide
// SetWindowsHookEx to auto-load the DLL into every process. That all-process
// path is out of scope (see analysis/AdInsight.md). This core uses targeted
// CreateRemoteThread injection, exercised only against a benign test process.
//
// Unlike the original, the file is kept locked and its bytes are checked against
// the resource before any load, so a same-user process cannot plant or swap the
// DLL that an elevated AdInsight loads.
#pragma once

#include <windows.h>
#include <psapi.h>
#include <algorithm>
#include <cstring>
#include <memory>
#include <string>
#include <vector>
#include "resource.h"
#include "TraceProtocol.h"
#include "../common/UniqueHandle.h"

namespace adin
{
    // Resolved exports from the loaded hook DLL, matching the original names.
    struct HookDll
    {
        HMODULE module = nullptr;
        using InitFn = int(__cdecl*)(void*, void*, void*, int);
        using VoidFn = void(__cdecl*)();
        InitFn traceInit = nullptr;
        VoidFn monitorStart = nullptr;
        VoidFn monitorStop = nullptr;
        VoidFn pingDll = nullptr;
        using SetServerFn = DWORD(WINAPI*)(LPVOID);
        SetServerFn setServer = nullptr;

        [[nodiscard]] bool Resolve()
        {
            if (module == nullptr)
            {
                return false;
            }
            traceInit = reinterpret_cast<InitFn>(::GetProcAddress(module, kExportTraceInit));
            monitorStart = reinterpret_cast<VoidFn>(::GetProcAddress(module, kExportMonitorStart));
            monitorStop = reinterpret_cast<VoidFn>(::GetProcAddress(module, kExportMonitorStop));
            pingDll = reinterpret_cast<VoidFn>(::GetProcAddress(module, kExportPingDll));
            setServer = reinterpret_cast<SetServerFn>(::GetProcAddress(module, kExportSetServer));
            return traceInit != nullptr;
        }
    };

    using UniqueHandle = rews::UniqueHandle;

    // The extracted hook DLL. The file stays open with write and delete sharing
    // denied for as long as this object lives, so its bytes cannot change between
    // the content check and any later load or injection. The loader opens images
    // with read sharing, which this handle allows.
    struct HookFile
    {
        UniqueHandle lock;
        std::wstring path; // final path of the locked file, links resolved

        [[nodiscard]] bool valid() const
        {
            return lock.valid() && !path.empty();
        }
    };

    namespace detail
    {
        // Open path read-only with write and delete sharing denied, and keep it only
        // when it holds exactly the embedded bytes.
        [[nodiscard]] inline UniqueHandle LockIfIdentical(const std::wstring& path, const BYTE* data, DWORD size)
        {
            HANDLE raw = ::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                       FILE_ATTRIBUTE_NORMAL, nullptr);
            if (raw == INVALID_HANDLE_VALUE)
            {
                return UniqueHandle();
            }
            UniqueHandle h(raw);
            LARGE_INTEGER len = {};
            if (!::GetFileSizeEx(h.get(), &len) || len.QuadPart != static_cast<LONGLONG>(size))
            {
                return UniqueHandle();
            }
            std::vector<BYTE> onDisk(size);
            DWORD got = 0;
            if (!::ReadFile(h.get(), onDisk.data(), size, &got, nullptr) || got != size ||
                std::memcmp(onDisk.data(), data, size) != 0)
            {
                return UniqueHandle();
            }
            return h;
        }

        // The path the open handle really refers to, with any symlink or junction
        // in the original path resolved, in plain drive-letter form.
        [[nodiscard]] inline std::wstring FinalPath(HANDLE h)
        {
            constexpr DWORD kFlags = FILE_NAME_NORMALIZED | VOLUME_NAME_DOS;
            const DWORD need = ::GetFinalPathNameByHandleW(h, nullptr, 0, kFlags);
            if (need == 0)
            {
                return std::wstring();
            }
            std::wstring s(need, L'\0');
            const DWORD n = ::GetFinalPathNameByHandleW(h, s.data(), need, kFlags);
            if (n == 0 || n >= need)
            {
                return std::wstring();
            }
            s.resize(n);
            if (s.rfind(L"\\\\?\\", 0) == 0 && s.size() > 6 && s[5] == L':')
            {
                s.erase(0, 4);
            }
            return s;
        }
    } // namespace detail

    // Extract the embedded hook DLL to <temp>\ADInsightDll.dll and lock it.
    // Returns an invalid HookFile on failure.
    [[nodiscard]] inline HookFile ExtractHookDll()
    {
        wchar_t temp[MAX_PATH] = {};
        if (::GetTempPathW(MAX_PATH, temp) == 0)
        {
            return HookFile();
        }
        std::wstring path = temp;
        path += kHookDllName;

        HRSRC res = ::FindResourceW(nullptr, MAKEINTRESOURCEW(kHookDllResId), kResTypeBinres);
        if (res == nullptr)
        {
            return HookFile();
        }
        HGLOBAL loaded = ::LoadResource(nullptr, res);
        if (loaded == nullptr)
        {
            return HookFile();
        }
        const DWORD size = ::SizeofResource(nullptr, res);
        const auto* data = static_cast<const BYTE*>(::LockResource(loaded));
        if (data == nullptr || size == 0)
        {
            return HookFile();
        }

        // A prior run (for example another AdInsight that has the DLL loaded, which
        // blocks a rewrite) may have left a copy. Reuse it only when its bytes match.
        HookFile out;
        out.lock = detail::LockIfIdentical(path, data, size);
        if (!out.lock)
        {
            ::DeleteFileW(path.c_str());
            HANDLE raw =
                ::CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (raw == INVALID_HANDLE_VALUE)
            {
                return HookFile();
            }
            {
                const UniqueHandle f(raw);
                DWORD written = 0;
                if (!::WriteFile(f.get(), data, size, &written, nullptr) || written != size)
                {
                    return HookFile();
                }
            }
            // Re-read under the lock. This catches a swap between the write and here.
            out.lock = detail::LockIfIdentical(path, data, size);
            if (!out.lock)
            {
                return HookFile();
            }
            // Clean up on reboot, matching the original's MoveFileEx call.
            ::MoveFileExW(path.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
        }
        out.path = detail::FinalPath(out.lock.get());
        if (out.path.empty())
        {
            return HookFile();
        }
        return out;
    }

    // Load the hook DLL into the GUI's own process and resolve its exports,
    // matching the original's LoadLibrary plus GetProcAddress sequence.
    inline bool LoadSelf(const std::wstring& dllPath, HookDll& out)
    {
        out.module = ::LoadLibraryW(dllPath.c_str());
        return out.Resolve();
    }

    namespace detail
    {
        // The base address of the module loaded from path in proc, or nullptr.
        [[nodiscard]] inline HMODULE FindRemoteModule(HANDLE proc, const std::wstring& path)
        {
            std::vector<HMODULE> mods(256);
            DWORD needed = 0;
            for (int attempt = 0; attempt < 4; ++attempt)
            {
                const DWORD bytes = static_cast<DWORD>(mods.size() * sizeof(HMODULE));
                if (!::EnumProcessModulesEx(proc, mods.data(), bytes, &needed, LIST_MODULES_ALL))
                {
                    return nullptr;
                }
                if (needed <= bytes)
                {
                    break;
                }
                mods.resize(needed / sizeof(HMODULE) + 16);
            }
            const size_t count = std::min<size_t>(needed / sizeof(HMODULE), mods.size());
            for (size_t i = 0; i < count; ++i)
            {
                wchar_t name[MAX_PATH * 2] = {};
                const DWORD n = ::GetModuleFileNameExW(proc, mods[i], name, static_cast<DWORD>(std::size(name)));
                if (n != 0 && _wcsicmp(name, path.c_str()) == 0)
                {
                    return mods[i];
                }
            }
            return nullptr;
        }

        // Run fn(arg) in proc and wait for it. Returns false when the thread cannot
        // start or does not end within the wait. A thread still running is left
        // alone, with whatever memory it uses (S-M26).
        [[nodiscard]] inline bool RunRemote(HANDLE proc, LPTHREAD_START_ROUTINE fn, LPVOID arg, DWORD& exitCode)
        {
            constexpr DWORD kWaitMs = 5000;
            const UniqueHandle thread(::CreateRemoteThread(proc, nullptr, 0, fn, arg, 0, nullptr));
            if (!thread)
            {
                return false;
            }
            if (::WaitForSingleObject(thread.get(), kWaitMs) != WAIT_OBJECT_0)
            {
                return false;
            }
            return ::GetExitCodeThread(thread.get(), &exitCode) != FALSE && exitCode != STILL_ACTIVE;
        }
    } // namespace detail

    // Place the hook DLL into a target process by its PID via
    // CreateRemoteThread(LoadLibraryW), then arm it with the pid of the process
    // that serves the capture pipe, through its AdmonSetServer export. The load
    // is confirmed by finding the module in the target, never from the remote
    // thread's exit code, which holds only the low 32 bits of the module handle.
    // Used only against a benign test process.
    [[nodiscard]] inline bool InjectIntoPid(DWORD pid, const std::wstring& dllPath, DWORD serverPid)
    {
        const UniqueHandle proc(::OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION | PROCESS_VM_OPERATION |
                                                  PROCESS_VM_WRITE | PROCESS_VM_READ,
                                              FALSE, pid));
        if (!proc)
        {
            return false;
        }

        const SIZE_T bytes = (dllPath.size() + 1) * sizeof(wchar_t);
        void* remote = ::VirtualAllocEx(proc.get(), nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (remote == nullptr)
        {
            return false;
        }
        SIZE_T wrote = 0;
        bool loaded = false;
        bool finished = true;
        if (::WriteProcessMemory(proc.get(), remote, dllPath.c_str(), bytes, &wrote) && wrote == bytes)
        {
            const HMODULE kernel32 = ::GetModuleHandleW(L"kernel32.dll");
            auto loadLib = kernel32 == nullptr ? nullptr
                                               : reinterpret_cast<LPTHREAD_START_ROUTINE>(reinterpret_cast<void*>(
                                                     ::GetProcAddress(kernel32, "LoadLibraryW")));
            DWORD code = 0;
            finished = loadLib != nullptr && detail::RunRemote(proc.get(), loadLib, remote, code);
            loaded = finished && detail::FindRemoteModule(proc.get(), dllPath) != nullptr;
        }
        if (finished)
        {
            // A load thread that is still running may read the path later, so its
            // memory is only freed once the thread has ended.
            static_cast<void>(::VirtualFreeEx(proc.get(), remote, 0, MEM_RELEASE));
        }
        if (!loaded)
        {
            return false;
        }

        // The export's address in the target is the target's module base plus the
        // export's offset, read from a copy mapped here without running its code.
        const HMODULE remoteBase = detail::FindRemoteModule(proc.get(), dllPath);
        HMODULE local = ::GetModuleHandleW(dllPath.c_str());
        HMODULE mapped = nullptr;
        if (local == nullptr)
        {
            mapped = ::LoadLibraryExW(dllPath.c_str(), nullptr, DONT_RESOLVE_DLL_REFERENCES);
            local = mapped;
        }
        bool armed = false;
        if (local != nullptr && remoteBase != nullptr)
        {
            const auto* exportAddr = reinterpret_cast<const BYTE*>(::GetProcAddress(local, kExportSetServer));
            if (exportAddr != nullptr)
            {
                const auto offset = static_cast<size_t>(exportAddr - reinterpret_cast<const BYTE*>(local));
                auto fn = reinterpret_cast<LPTHREAD_START_ROUTINE>(reinterpret_cast<BYTE*>(remoteBase) + offset);
                DWORD code = 0;
                armed = detail::RunRemote(proc.get(), fn, reinterpret_cast<LPVOID>(static_cast<ULONG_PTR>(serverPid)),
                                          code);
            }
        }
        if (mapped != nullptr)
        {
            static_cast<void>(::FreeLibrary(mapped));
        }
        return armed;
    }
} // namespace adin
