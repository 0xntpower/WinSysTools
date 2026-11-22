// Debugger.cpp -- the WaitForDebugEvent loop and per-event column formatting.
//
// Field-to-column mapping and formatting were recovered from the original binary
// and confirmed by running it against a controlled target:
//  Event Time      elapsed HH:MM:SS.mmm since the session start baseline
//  Event Type      the name of the debug event (Exception, Load DLL and so on)
//  Thread ID       dwThreadId in decimal
//  Memory Address  exception address, thread start, or DLL base as hi`lo hex,
//                  empty for the process and debug-string events
//  Filename        the module path for Load DLL and Unload Dll, empty otherwise
//  More Information the debug string, the exception code, or the exit code
#include "Debugger.h"
#include "DebugEvent.h"
#include "Columns.h"
#include "resource.h"
#include <psapi.h>
#include <iterator>
#include <map>
#include <optional>
#include <vector>

namespace
{
    long long filetimeToLL(const FILETIME& ft)
    {
        ULARGE_INTEGER u;
        u.LowPart = ft.dwLowDateTime;
        u.HighPart = ft.dwHighDateTime;
        return static_cast<long long>(u.QuadPart);
    }

    long long nowLL()
    {
        FILETIME ft;
        ::GetSystemTimeAsFileTime(&ft);
        return filetimeToLL(ft);
    }

    // The original prints the elapsed time as hours:minutes:seconds.milliseconds,
    // computed from the 100ns delta via the same floating-point split.
    std::wstring fmtElapsed(long long delta100ns)
    {
        double v = static_cast<double>(static_cast<int>(delta100ns)) / 10000000.0;
        int h = static_cast<int>(v / 3600.0);
        v -= 3600.0 * h;
        int m = static_cast<int>(v / 60.0);
        v -= 60.0 * m;
        int s = static_cast<int>(v);
        int ms = static_cast<int>((v - s) * 1000.0);
        wchar_t buf[64];
        swprintf(buf, 64, L"%.2d:%.2d:%2.2d.%.3d", h, m, s, ms);
        return buf;
    }

    // The original prints a native target's addresses in the windbg hi`lo form and
    // a WOW64 target's as 0x%8.8x (sub_1400024CC, the flag set in sub_140012C54).
    // A zero address renders as an empty cell.
    std::wstring fmtAddr(ULONGLONG addr, bool longForm)
    {
        if (addr == 0) return std::wstring();
        wchar_t buf[32];
        if (longForm)
            swprintf(buf, 32, L"%8.8x`%8.8x",
                     static_cast<unsigned>(addr >> 32), static_cast<unsigned>(addr & 0xFFFFFFFF));
        else
            swprintf(buf, 32, L"0x%8.8x", static_cast<unsigned>(addr & 0xFFFFFFFF));
        return buf;
    }

    // sub_140012C54: the long form is used when the target could be opened and
    // IsWow64Process did not report WOW64. A failed call counts as native there.
    bool isNativeTarget(HANDLE hProc)
    {
        if (!hProc) return false;
        BOOL wow64 = FALSE;
        if (!::IsWow64Process(hProc, &wow64)) wow64 = FALSE;
        return !wow64;
    }

    std::wstring hex8(DWORD v)
    {
        wchar_t buf[16];
        swprintf(buf, 16, L"0x%8.8x", v);
        return buf;
    }

    std::wstring stripDevicePrefix(std::wstring p)
    {
        if (p.rfind(L"\\\\?\\UNC\\", 0) == 0) return L"\\\\" + p.substr(8);
        if (p.rfind(L"\\\\?\\", 0) == 0) return p.substr(4);
        return p;
    }

    // Resolve a module path. The loader list read by GetModuleFileNameEx carries
    // the case the loader recorded, matching the original, but it is only
    // queryable once the loader has settled, so this runs after ContinueDebugEvent.
    // The file handle from the debug event is the reliable fallback for the very
    // early load notifications where the loader list is not ready yet.
    std::wstring resolveModule(HANDLE hProc, DWORD pid, LPVOID base, HANDLE hFile)
    {
        wchar_t buf[1024] = {};
        constexpr DWORD kChars = static_cast<DWORD>(std::size(buf));
        if (base)
        {
            if (hProc)
            {
                const DWORD n = ::GetModuleFileNameExW(hProc, static_cast<HMODULE>(base), buf, kChars);
                if (n != 0 && n < kChars) return std::wstring(buf, n);
            }
            if (HANDLE h = ::OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, pid))
            {
                const DWORD n = ::GetModuleFileNameExW(h, static_cast<HMODULE>(base), buf, kChars);
                ::CloseHandle(h);
                if (n != 0 && n < kChars) return std::wstring(buf, n);
            }
        }
        if (hFile && hFile != INVALID_HANDLE_VALUE)
        {
            const DWORD n = ::GetFinalPathNameByHandleW(hFile, buf, kChars, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
            if (n != 0 && n < kChars) return stripDevicePrefix(std::wstring(buf, n));
        }
        return std::wstring();
    }

    std::wstring readDebugString(HANDLE hProc, const OUTPUT_DEBUG_STRING_INFO& info)
    {
        if (!hProc || !info.lpDebugStringData || info.nDebugStringLength == 0)
            return std::wstring();
        const WORD len = info.nDebugStringLength;
        if (info.fUnicode)
        {
            std::vector<wchar_t> wbuf(len + 1, L'\0');
            SIZE_T got = 0;
            if (!::ReadProcessMemory(hProc, info.lpDebugStringData, wbuf.data(),
                                     static_cast<SIZE_T>(len) * sizeof(wchar_t), &got))
                return std::wstring();
            std::wstring s(wbuf.data(), wcsnlen(wbuf.data(), len));
            while (!s.empty() && s.back() == L'\0') s.pop_back();
            return s;
        }
        std::vector<char> abuf(len + 1, '\0');
        SIZE_T got = 0;
        if (!::ReadProcessMemory(hProc, info.lpDebugStringData, abuf.data(), len, &got))
            return std::wstring();
        size_t alen = strnlen(abuf.data(), len);
        int wn = ::MultiByteToWideChar(CP_ACP, 0, abuf.data(), static_cast<int>(alen), nullptr, 0);
        std::wstring s(wn, L'\0');
        ::MultiByteToWideChar(CP_ACP, 0, abuf.data(), static_cast<int>(alen), s.data(), wn);
        while (!s.empty() && s.back() == L'\0') s.pop_back();
        return s;
    }
}

LaunchCommand BuildLaunchCommand(const std::wstring& path, const std::wstring& params)
{
    std::wstring exe = path;
    if (exe.find(L'%') != std::wstring::npos)
    {
        // The result is used only when it fits, terminator included (S-L17).
        wchar_t expanded[1024] = {};
        const DWORD n = ::ExpandEnvironmentStringsW(exe.c_str(), expanded, static_cast<DWORD>(std::size(expanded)));
        if (n != 0 && n <= std::size(expanded))
            exe = expanded;
    }
    // The original passes "%s" %s with parameters and the bare path without, so a
    // path with a space was split by CreateProcessW. Quoting it always (S-M5).
    LaunchCommand c;
    c.commandLine = L"\"" + exe + L"\"";
    if (!params.empty())
        c.commandLine += L" " + params;
    if (exe.find_first_of(L"\\/") != std::wstring::npos)
        c.application = exe;
    return c;
}

void Debugger::start(const LaunchSpec& spec, HWND notify, rews::PostBatch<DbgRow>* rows)
{
    stop();
    m_notify = notify;
    m_rows = rows;
    m_thread = std::jthread([this, spec](std::stop_token token) { run(token, spec); });
}

void Debugger::stop()
{
    if (m_thread.joinable())
    {
        m_thread.request_stop();
        m_thread.join();
    }
    m_active = false;
}

void Debugger::run(std::stop_token stop, LaunchSpec spec)
{
    DWORD mainPid = 0;
    bool longAddr = false;

    if (spec.attach)
    {
        if (HANDLE h = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, spec.pid))
        {
            longAddr = isNativeTarget(h);
            ::CloseHandle(h);
        }
        if (!::DebugActiveProcess(spec.pid))
        {
            ::PostMessageW(m_notify, WM_SPD_STATUS, static_cast<WPARAM>(SpdStatus::SPD_ERROR), static_cast<LPARAM>(::GetLastError()));
            return;
        }
        mainPid = spec.pid;
    }
    else
    {
        LaunchCommand lc = BuildLaunchCommand(spec.path, spec.params);
        std::vector<wchar_t> cmdbuf(lc.commandLine.begin(), lc.commandLine.end());
        cmdbuf.push_back(L'\0');

        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        LPCWSTR cwd = spec.startFolder.empty() ? nullptr : spec.startFolder.c_str();
        // DEBUG_PROCESS so child processes are debugged too, and handles are
        // inherited, as the original does (sub_140012C54).
        if (!::CreateProcessW(lc.application.empty() ? nullptr : lc.application.c_str(), cmdbuf.data(),
                              nullptr, nullptr, TRUE, DEBUG_PROCESS, nullptr, cwd, &si, &pi))
        {
            ::PostMessageW(m_notify, WM_SPD_STATUS, static_cast<WPARAM>(SpdStatus::SPD_ERROR), static_cast<LPARAM>(::GetLastError()));
            return;
        }
        mainPid = pi.dwProcessId;
        longAddr = isNativeTarget(pi.hProcess);
        ::CloseHandle(pi.hThread);
        ::CloseHandle(pi.hProcess);
    }

    m_pid = mainPid;
    m_active = true;
    ::PostMessageW(m_notify, WM_SPD_STATUS, static_cast<WPARAM>(SpdStatus::SPD_STARTED), static_cast<LPARAM>(mainPid));

    const long long base = nowLL();
    std::map<DWORD, HANDLE> procHandles;         // process id -> hProcess from CREATE_PROCESS
    std::map<ULONGLONG, std::wstring> moduleNames; // dll base -> path, for Unload lookup

    DEBUG_EVENT de{};
    for (;;)
    {
        if (stop.stop_requested())
            break;
        if (!::WaitForDebugEvent(&de, 10))
            continue;

        if (de.dwDebugEventCode == CREATE_PROCESS_DEBUG_EVENT)
        {
            procHandles[de.dwProcessId] = de.u.CreateProcessInfo.hProcess;
            if (de.u.CreateProcessInfo.hFile)
                ::CloseHandle(de.u.CreateProcessInfo.hFile);
        }

        const bool isBreakpoint =
            de.dwDebugEventCode == EXCEPTION_DEBUG_EVENT &&
            de.u.Exception.ExceptionRecord.ExceptionCode == EXCEPTION_BREAKPOINT;

        HANDLE hProc = procHandles.count(de.dwProcessId) ? procHandles[de.dwProcessId] : nullptr;
        std::optional<DbgRow> row;
        ULONGLONG loadBase = 0;
        HANDLE loadFile = nullptr;

        if (!isBreakpoint && de.dwDebugEventCode >= 1 && de.dwDebugEventCode <= 8)
        {
            row.emplace();
            long long t = nowLL();
            row->timeKey = t;
            row->tid = de.dwThreadId;
            row->cells[0] = fmtElapsed(t - base);
            row->cells[1] = kEventTypeNames[de.dwDebugEventCode];
            row->cells[2] = std::to_wstring(de.dwThreadId);

            ULONGLONG addr = 0;
            switch (de.dwDebugEventCode)
            {
            case EXCEPTION_DEBUG_EVENT:
                addr = reinterpret_cast<ULONGLONG>(de.u.Exception.ExceptionRecord.ExceptionAddress);
            {
                // sub_1400024CC: "Exception Code: <code>", then with parameters
                // ", Parameters: " and ", 0x%8.8x" per parameter (low 32 bits).
                const EXCEPTION_RECORD& rec = de.u.Exception.ExceptionRecord;
                row->cells[5] = L"Exception Code: " + hex8(rec.ExceptionCode);
                if (rec.NumberParameters != 0)
                {
                    row->cells[5] += L", Parameters: ";
                    for (DWORD i = 0; i < rec.NumberParameters && i < EXCEPTION_MAXIMUM_PARAMETERS; ++i)
                        row->cells[5] += L", " + hex8(static_cast<DWORD>(rec.ExceptionInformation[i]));
                }
            }
                break;
            case CREATE_THREAD_DEBUG_EVENT:
                addr = reinterpret_cast<ULONGLONG>(de.u.CreateThread.lpStartAddress);
                break;
            case LOAD_DLL_DEBUG_EVENT:
                // Resolve the module path after the loader settles, below.
                addr = reinterpret_cast<ULONGLONG>(de.u.LoadDll.lpBaseOfDll);
                loadBase = addr;
                loadFile = de.u.LoadDll.hFile;
                break;
            case UNLOAD_DLL_DEBUG_EVENT:
            {
                addr = reinterpret_cast<ULONGLONG>(de.u.UnloadDll.lpBaseOfDll);
                auto it = moduleNames.find(addr);
                if (it != moduleNames.end())
                    row->cells[4] = it->second;
                break;
            }
            case EXIT_THREAD_DEBUG_EVENT:
                row->cells[5] = L"Exit Code: " + hex8(de.u.ExitThread.dwExitCode);
                break;
            case EXIT_PROCESS_DEBUG_EVENT:
                row->cells[5] = L"Exit Code: " + hex8(de.u.ExitProcess.dwExitCode);
                break;
            case OUTPUT_DEBUG_STRING_EVENT:
                row->cells[5] = readDebugString(hProc, de.u.DebugString);
                break;
            default:
                break;
            }
            row->cells[3] = fmtAddr(addr, longAddr);
        }
        else if (de.dwDebugEventCode == LOAD_DLL_DEBUG_EVENT && de.u.LoadDll.hFile)
        {
            ::CloseHandle(de.u.LoadDll.hFile);
        }

        const DWORD cont = isBreakpoint ? DBG_CONTINUE : DBG_EXCEPTION_NOT_HANDLED;
        ::ContinueDebugEvent(de.dwProcessId, de.dwThreadId, cont);

        if (row)
        {
            if (de.dwDebugEventCode == LOAD_DLL_DEBUG_EVENT)
            {
                std::wstring path = resolveModule(hProc, de.dwProcessId, reinterpret_cast<LPVOID>(loadBase), loadFile);
                if (!path.empty())
                    moduleNames[loadBase] = path;
                row->cells[4] = path;
                if (loadFile)
                    ::CloseHandle(loadFile);
            }
            m_rows->Push(std::move(*row));
        }

        if (de.dwDebugEventCode == EXIT_PROCESS_DEBUG_EVENT)
        {
            procHandles.erase(de.dwProcessId);
            if (de.dwProcessId == mainPid)
                break;
        }
    }

    ::DebugSetProcessKillOnExit(FALSE);
    ::DebugActiveProcessStop(mainPid);
    m_active = false;
    ::PostMessageW(m_notify, WM_SPD_STATUS, static_cast<WPARAM>(SpdStatus::SPD_ENDED), 0);
}
