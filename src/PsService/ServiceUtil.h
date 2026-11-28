// PsService shared helpers: the SC_HANDLE owner, the service-access masks, the
// console line eraser, and the SCM enumerate and open routines. The wide front
// end (flag strip, computer name, password prompt, IPC$ session) is the
// wchar_t half of ../common/PsTools.h. See analysis/PsService.md for the sub_ map.
#pragma once

#include "../common/PsTools.h"
#include "../common/UniqueHandle.h"

#include <windows.h>
#include <winsvc.h>
#include <sddl.h>
#include <lm.h>

#include <algorithm>
#include <conio.h>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>

namespace psservice
{
    // Empty on the local path until wmain sets it to L"\\COMPUTERNAME".
    inline std::wstring g_machine;

    // Bound dynamically from advapi32 for the description, delayed-autostart,
    // and failure-action config that QueryServiceConfig cannot return.
    using QueryServiceConfig2WFn = BOOL(__stdcall*)(SC_HANDLE, DWORD, LPBYTE, DWORD, LPDWORD);
    inline QueryServiceConfig2WFn g_queryServiceConfig2W = nullptr;

    constexpr DWORD kQueryStatusAccess = SERVICE_QUERY_CONFIG | SERVICE_QUERY_STATUS | SERVICE_INTERROGATE;
    constexpr DWORD kConfigAccess = SERVICE_QUERY_CONFIG | SERVICE_QUERY_STATUS;
    constexpr DWORD kSecurityAccess = READ_CONTROL | SERVICE_QUERY_CONFIG;
    constexpr DWORD kScmAccess = MAXIMUM_ALLOWED | SC_MANAGER_CONNECT;
    constexpr DWORD kScmFindAccess = SC_MANAGER_CONNECT | SC_MANAGER_ENUMERATE_SERVICE;

    constexpr DWORD kServiceWin32 = SERVICE_WIN32;
    constexpr DWORD kServiceDriverAndWin32 = SERVICE_DRIVER | SERVICE_WIN32;

    [[nodiscard]] inline bool IEq(const wchar_t* a, const wchar_t* b)
    {
        return ::_wcsicmp(a, b) == 0;
    }

    [[nodiscard]] inline bool IEq(const std::wstring& a, const wchar_t* b)
    {
        return ::_wcsicmp(a.c_str(), b) == 0;
    }

    [[nodiscard]] inline const wchar_t* BaseName(const wchar_t* path)
    {
        const wchar_t* slash = ::wcsrchr(path, L'\\');
        return slash != nullptr ? slash + 1 : path;
    }

    // A Service Control Manager or service handle, closed with CloseServiceHandle (B-L3).
    struct ScHandleTraits
    {
        using Handle = SC_HANDLE;
        [[nodiscard]] static Handle Empty() noexcept
        {
            return nullptr;
        }
        static void Close(Handle h) noexcept
        {
            ::CloseServiceHandle(h);
        }
    };
    using ScHandle = rews::UniqueResource<ScHandleTraits>;

    // How long restart waits for a service that makes no progress while it stops,
    // when its own wait hint is shorter (S-L37).
    constexpr ULONGLONG kStopWaitMs = 30000;
    // Erase the current console line on stderr. On a redirected stream the width
    // stays zero and this writes a bare CR, leaving the diffed stdout untouched.
    inline void ClearLine()
    {
        static CONSOLE_SCREEN_BUFFER_INFO info = {};
        if (info.dwSize.X == 0)
        {
            ::GetConsoleScreenBufferInfo(::GetStdHandle(STD_OUTPUT_HANDLE), &info);
        }
        // One write instead of one per column (C-L8). Same bytes: CR, width-1 spaces, CR.
        if (info.dwSize.X > 1)
        {
            std::fwprintf(stderr, L"\r%*s\r", info.dwSize.X - 1, L"");
        }
        else
        {
            std::fputws(L"\r\r", stderr);
        }
    }

    [[nodiscard]] inline bool EnumServices(SC_HANDLE scm, DWORD type, DWORD state, std::vector<BYTE>& buffer,
                                           DWORD& returned)
    {
        DWORD needed = 0;
        DWORD resume = 0;
        returned = 0;
        // The size probe succeeds only when nothing matches.
        if (::EnumServicesStatusExW(scm, SC_ENUM_PROCESS_INFO, type, state, nullptr, 0, &needed, &returned, &resume,
                                    nullptr))
        {
            buffer.clear();
            returned = 0;
            return true;
        }
        if (::GetLastError() != ERROR_MORE_DATA)
        {
            std::wprintf(L"Error querying services on %s:\n", g_machine.c_str());
            pstools::PrintSystemError(::GetLastError());
            return false;
        }
        buffer.resize(needed);
        if (!::EnumServicesStatusExW(scm, SC_ENUM_PROCESS_INFO, type, state, buffer.data(), needed, &needed, &returned,
                                     &resume, nullptr))
        {
            std::wprintf(L"Error querying services on %s:\n", g_machine.c_str());
            pstools::PrintSystemError(::GetLastError());
            return false;
        }
        return true;
    }

    [[nodiscard]] inline ENUM_SERVICE_STATUS_PROCESSW* Services(std::vector<BYTE>& buffer)
    {
        return reinterpret_cast<ENUM_SERVICE_STATUS_PROCESSW*>(buffer.data());
    }

    // Open by key name, falling back to a display-name match (mirrors sub_1400054D0, a1 = 0).
    [[nodiscard]] inline SC_HANDLE OpenServiceByNameOrDisplay(SC_HANDLE scm, const wchar_t* name, DWORD access)
    {
        SC_HANDLE direct = ::OpenServiceW(scm, name, access);
        if (direct != nullptr)
        {
            return direct;
        }
        const DWORD saved = ::GetLastError();
        std::vector<BYTE> buffer;
        DWORD count = 0;
        if (!EnumServices(scm, kServiceWin32, SERVICE_STATE_ALL, buffer, count))
        {
            ::SetLastError(saved);
            return nullptr;
        }
        SC_HANDLE found = nullptr;
        ENUM_SERVICE_STATUS_PROCESSW* list = Services(buffer);
        for (DWORD i = 0; i < count; ++i)
        {
            if (IEq(name, list[i].lpDisplayName))
            {
                found = ::OpenServiceW(scm, list[i].lpServiceName, access);
                break;
            }
        }
        if (found == nullptr)
        {
            ::SetLastError(saved);
        }
        return found;
    }
} // namespace psservice
