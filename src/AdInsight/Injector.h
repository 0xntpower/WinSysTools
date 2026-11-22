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
#include <cstring>
#include <memory>
#include <string>
#include <vector>
#include "resource.h"
#include "TraceProtocol.h"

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
            return traceInit != nullptr;
        }
    };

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
            return lock != nullptr && !path.empty();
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

    // Place the hook DLL into a target process by its PID via
    // CreateRemoteThread(LoadLibraryW). Used only against a benign test process.
    [[nodiscard]] inline bool InjectIntoPid(DWORD pid, const std::wstring& dllPath)
    {
        HANDLE proc = ::OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION | PROCESS_VM_OPERATION |
                                        PROCESS_VM_WRITE | PROCESS_VM_READ,
                                    FALSE, pid);
        if (proc == nullptr)
        {
            return false;
        }

        bool ok = false;
        const SIZE_T bytes = (dllPath.size() + 1) * sizeof(wchar_t);
        void* remote = ::VirtualAllocEx(proc, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (remote != nullptr)
        {
            SIZE_T wrote = 0;
            if (::WriteProcessMemory(proc, remote, dllPath.c_str(), bytes, &wrote) && wrote == bytes)
            {
                auto loadLib = reinterpret_cast<LPTHREAD_START_ROUTINE>(
                    reinterpret_cast<void*>(::GetProcAddress(::GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW")));
                if (loadLib != nullptr)
                {
                    HANDLE thread = ::CreateRemoteThread(proc, nullptr, 0, loadLib, remote, 0, nullptr);
                    if (thread != nullptr)
                    {
                        ::WaitForSingleObject(thread, 5000);
                        DWORD code = 0;
                        ::GetExitCodeThread(thread, &code);
                        ok = code != 0; // LoadLibraryW returned a non-null HMODULE
                        ::CloseHandle(thread);
                    }
                }
            }
            ::VirtualFreeEx(proc, remote, 0, MEM_RELEASE);
        }
        ::CloseHandle(proc);
        return ok;
    }
} // namespace adin
