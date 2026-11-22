// PsKill shared helpers: the console-line eraser and the privilege enabler. See
// analysis/PsKill.md for the sub_ map. The shared PsTools front end (banner, EULA
// gate, alternate credentials, error reporting, local identity, hidden password
// prompt) lives in ../common/PsTools.h, and handles are owned through
// ../common/UniqueHandle.h.
#pragma once

#include "../common/PsTools.h"
#include "../common/UniqueHandle.h"

#include <windows.h>

#include <cstdio>

namespace pskill
{
    // Erase the current console line on stderr, mirroring sub_140003100. Progress
    // output for the remote path is written with a leading carriage return, so on a
    // redirected stdout this leaves the tool's own output clean. The caller's last
    // error is kept, because every caller prints GetLastError() right after this
    // and the console query fails with ERROR_INVALID_HANDLE when stdout is not a
    // console.
    inline void ClearLine()
    {
        const DWORD saved = ::GetLastError();
        CONSOLE_SCREEN_BUFFER_INFO info = {};
        const int width = ::GetConsoleScreenBufferInfo(::GetStdHandle(STD_OUTPUT_HANDLE), &info) ? info.dwSize.X : 0;
        std::fprintf(stderr, "\r%*s\r", width > 1 ? width - 1 : 0, "");
        ::SetLastError(saved);
    }

    // Enable a named privilege on the current process token. Mirrors sub_140003180.
    inline bool EnablePrivilege(const char* name)
    {
        rews::UniqueHandle token;
        if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, token.put()))
        {
            return false;
        }
        LUID luid = {};
        if (!::LookupPrivilegeValueA(nullptr, name, &luid))
        {
            return false;
        }
        TOKEN_PRIVILEGES privileges = {};
        privileges.PrivilegeCount = 1;
        privileges.Privileges[0].Luid = luid;
        privileges.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        return ::AdjustTokenPrivileges(token.get(), FALSE, &privileges, sizeof(privileges), nullptr, nullptr) != 0 &&
               ::GetLastError() == ERROR_SUCCESS;
    }
} // namespace pskill
