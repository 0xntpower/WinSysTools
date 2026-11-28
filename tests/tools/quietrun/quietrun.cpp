// quietrun -- run a program where it cannot interrupt the person at the desktop, and
// report every message box it raises.
//
//   quietrun run [--timeout SEC] [--desktop NAME] [--json FILE] [--cwd DIR] [--all]
//                -- program [args...]
//     Starts the program on a separate, never-shown desktop with no console window,
//     inside a job object (killed on timeout or when quietrun exits, crash dialogs
//     suppressed). While it runs, every message box any job process opens is read,
//     dismissed, and printed to stderr as "[quietrun] dialog: ..." lines. stdin is
//     NUL, stdout and stderr are inherited. Exit code is the program's, or 258 on a
//     timeout. --all waits for every job process, not only the first one.
//
//   quietrun watch --log FILE [--roots LIST] [--dismiss] [--interval MS]
//     Watches the visible desktop and logs every message box, crash dialog, and newly
//     opened console window that belongs to a process under one of the roots (and
//     every WerFault window). LIST holds folders separated as in PATH. With --dismiss
//     it also closes message boxes of those processes when it can.
//
// Built as quietrun.exe (console) and quietrunw.exe (no console, for a scheduled task).
#include <windows.h>
#include <cstdio>
#include <cwchar>
#include <set>
#include <string>
#include <vector>

namespace
{
    constexpr DWORD kExitTimeout = 258;
    constexpr int kMsgBoxTextId = 0xFFFF; // the static control that holds a MessageBox's text

    struct Dialog
    {
        DWORD pid = 0;
        std::wstring title;
        std::wstring text;
        std::wstring action;
    };

    std::string Utf8(const std::wstring& w)
    {
        if (w.empty())
        {
            return std::string();
        }
        const int n = ::WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
        std::string s(static_cast<size_t>(n), '\0');
        ::WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
        return s;
    }

    void Err(const std::wstring& line)
    {
        const std::string s = Utf8(line + L"\n");
        DWORD w = 0;
        ::WriteFile(::GetStdHandle(STD_ERROR_HANDLE), s.data(), static_cast<DWORD>(s.size()), &w, nullptr);
    }

    std::wstring JsonEscape(const std::wstring& s)
    {
        std::wstring o;
        for (const wchar_t c : s)
        {
            switch (c)
            {
            case L'"': o += L"\\\""; break;
            case L'\\': o += L"\\\\"; break;
            case L'\n': o += L"\\n"; break;
            case L'\r': o += L"\\r"; break;
            case L'\t': o += L"\\t"; break;
            default:
                if (c < 0x20)
                {
                    wchar_t b[8] = {};
                    swprintf_s(b, L"\\u%04x", static_cast<unsigned>(c));
                    o += b;
                }
                else
                {
                    o += c;
                }
            }
        }
        return o;
    }

    std::wstring ClassOf(HWND h)
    {
        wchar_t c[256] = {};
        ::GetClassNameW(h, c, 256);
        return c;
    }

    std::wstring TextOf(HWND h)
    {
        wchar_t buf[4096] = {};
        DWORD_PTR got = 0;
        if (::SendMessageTimeoutW(h, WM_GETTEXT, std::size(buf), reinterpret_cast<LPARAM>(buf), SMTO_ABORTIFHUNG, 500,
                                  &got) &&
            got > 0)
        {
            return std::wstring(buf, static_cast<size_t>(got));
        }
        const int n = ::GetWindowTextW(h, buf, static_cast<int>(std::size(buf)));
        return std::wstring(buf, n > 0 ? static_cast<size_t>(n) : 0);
    }

    std::wstring ImagePath(DWORD pid)
    {
        HANDLE p = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!p)
        {
            return std::wstring();
        }
        wchar_t buf[MAX_PATH * 2] = {};
        DWORD n = static_cast<DWORD>(std::size(buf));
        const bool ok = ::QueryFullProcessImageNameW(p, 0, buf, &n) != FALSE;
        ::CloseHandle(p);
        return ok ? std::wstring(buf, n) : std::wstring();
    }

    // Button preference when dismissing: Abort ends a CRT assertion box, then Cancel, No, OK.
    constexpr int kButtonOrder[] = {IDABORT, IDCANCEL, IDNO, IDOK};

    int Rank(int id)
    {
        for (int i = 0; i < 4; ++i)
        {
            if (kButtonOrder[i] == id) return i;
        }
        return 99;
    }

    struct Buttons
    {
        bool isMessageBox = false;
        std::wstring text;
        int pick = 0; // button id to press, 0 for none found
    };

    BOOL CALLBACK OnChild(HWND c, LPARAM lp)
    {
        auto* b = reinterpret_cast<Buttons*>(lp);
        const int id = ::GetDlgCtrlID(c);
        if (id == kMsgBoxTextId)
        {
            b->isMessageBox = true;
        }
        const std::wstring cls = ClassOf(c);
        if (cls == L"Static" || cls == L"Edit" || cls == L"DirectUIHWND")
        {
            const std::wstring t = TextOf(c);
            if (!t.empty())
            {
                b->text += (b->text.empty() ? L"" : L" | ") + t;
            }
        }
        if (cls == L"Button" && Rank(id) < Rank(b->pick))
        {
            b->pick = id;
        }
        return TRUE;
    }

    Dialog ReadDialog(HWND h, DWORD pid, bool dismiss, bool& isMessageBox)
    {
        Dialog d;
        d.pid = pid;
        d.title = TextOf(h);
        Buttons b;
        ::EnumChildWindows(h, OnChild, reinterpret_cast<LPARAM>(&b));
        d.text = b.text;
        isMessageBox = b.isMessageBox;
        d.action = L"left open";
        if (dismiss && isMessageBox)
        {
            if (b.pick != 0)
            {
                const BOOL ok = ::PostMessageW(h, WM_COMMAND, MAKEWPARAM(b.pick, BN_CLICKED), 0);
                d.action = !ok                   ? L"could not dismiss"
                           : b.pick == IDABORT  ? L"pressed Abort"
                           : b.pick == IDCANCEL ? L"pressed Cancel"
                           : b.pick == IDNO     ? L"pressed No"
                                                : L"pressed OK";
            }
            else
            {
                d.action = ::PostMessageW(h, WM_CLOSE, 0, 0) ? L"closed" : L"could not dismiss";
            }
        }
        return d;
    }

    std::wstring Quote(const std::wstring& a)
    {
        if (!a.empty() && a.find_first_of(L" \t\"") == std::wstring::npos)
        {
            return a;
        }
        std::wstring o = L"\"";
        size_t slashes = 0;
        for (const wchar_t c : a)
        {
            if (c == L'\\')
            {
                ++slashes;
                continue;
            }
            o.append(c == L'"' ? slashes * 2 + 1 : slashes, L'\\');
            slashes = 0;
            o += c;
        }
        o.append(slashes * 2, L'\\');
        o += L'"';
        return o;
    }

    // ---- run -------------------------------------------------------------------

    struct RunState
    {
        HANDLE job = nullptr;
        std::set<HWND> seen;
        std::vector<Dialog> dialogs;
    };

    std::set<DWORD> JobPids(HANDLE job)
    {
        std::set<DWORD> out;
        std::vector<BYTE> buf(sizeof(JOBOBJECT_BASIC_PROCESS_ID_LIST) + 1024 * sizeof(ULONG_PTR));
        auto* list = reinterpret_cast<JOBOBJECT_BASIC_PROCESS_ID_LIST*>(buf.data());
        if (::QueryInformationJobObject(job, JobObjectBasicProcessIdList, list, static_cast<DWORD>(buf.size()), nullptr) ||
            ::GetLastError() == ERROR_MORE_DATA)
        {
            for (DWORD i = 0; i < list->NumberOfProcessIdsInList; ++i)
            {
                out.insert(static_cast<DWORD>(list->ProcessIdList[i]));
            }
        }
        return out;
    }

    struct EnumCtx
    {
        RunState* st;
        std::set<DWORD> pids;
    };

    BOOL CALLBACK OnDesktopWindow(HWND h, LPARAM lp)
    {
        auto* ctx = reinterpret_cast<EnumCtx*>(lp);
        DWORD pid = 0;
        ::GetWindowThreadProcessId(h, &pid);
        if (!ctx->pids.count(pid) || ctx->st->seen.count(h) || ClassOf(h) != L"#32770")
        {
            return TRUE;
        }
        bool isMsgBox = false;
        Dialog d = ReadDialog(h, pid, true, isMsgBox);
        if (isMsgBox)
        {
            ctx->st->seen.insert(h);
            Err(L"[quietrun] dialog: \"" + d.title + L"\" :: " + d.text + L" (" + d.action + L")");
            ctx->st->dialogs.push_back(std::move(d));
        }
        return TRUE;
    }

    DWORD ActiveProcesses(HANDLE job)
    {
        JOBOBJECT_BASIC_ACCOUNTING_INFORMATION ai = {};
        if (!::QueryInformationJobObject(job, JobObjectBasicAccountingInformation, &ai, sizeof(ai), nullptr))
        {
            return 0;
        }
        return ai.ActiveProcesses;
    }

    int Run(int argc, wchar_t** argv)
    {
        DWORD timeoutSec = 300;
        std::wstring deskName = L"rews-quiet";
        std::wstring jsonPath;
        std::wstring cwd;
        bool waitAll = false;
        int i = 2;
        for (; i < argc; ++i)
        {
            const std::wstring a = argv[i];
            if (a == L"--") { ++i; break; }
            if (a == L"--timeout" && i + 1 < argc) timeoutSec = static_cast<DWORD>(_wtoi(argv[++i]));
            else if (a == L"--desktop" && i + 1 < argc) deskName = argv[++i];
            else if (a == L"--json" && i + 1 < argc) jsonPath = argv[++i];
            else if (a == L"--cwd" && i + 1 < argc) cwd = argv[++i];
            else if (a == L"--all") waitAll = true;
            else { Err(L"[quietrun] unknown option " + a); return 2; }
        }
        if (i >= argc)
        {
            Err(L"[quietrun] usage: quietrun run [options] -- program [args...]");
            return 2;
        }
        std::wstring cmd;
        for (int k = i; k < argc; ++k)
        {
            cmd += (cmd.empty() ? L"" : L" ") + Quote(argv[k]);
        }

        wchar_t wsName[256] = {};
        ::GetUserObjectInformationW(::GetProcessWindowStation(), UOI_NAME, wsName, sizeof(wsName), nullptr);
        HDESK desk = ::CreateDesktopW(deskName.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
        if (!desk)
        {
            Err(L"[quietrun] cannot create the hidden desktop, error " + std::to_wstring(::GetLastError()));
            return 2;
        }
        std::wstring deskPath = std::wstring(wsName) + L"\\" + deskName;

        // Inherited by the child: no critical-error, crash or missing-file boxes.
        ::SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);

        RunState st;
        st.job = ::CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION li = {};
        li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION;
        ::SetInformationJobObject(st.job, JobObjectExtendedLimitInformation, &li, sizeof(li));

        SECURITY_ATTRIBUTES sa = {sizeof(sa), nullptr, TRUE};
        HANDLE nul = ::CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
        HANDLE out = nullptr;
        HANDLE err = nullptr;
        ::DuplicateHandle(::GetCurrentProcess(), ::GetStdHandle(STD_OUTPUT_HANDLE), ::GetCurrentProcess(), &out, 0, TRUE,
                          DUPLICATE_SAME_ACCESS);
        ::DuplicateHandle(::GetCurrentProcess(), ::GetStdHandle(STD_ERROR_HANDLE), ::GetCurrentProcess(), &err, 0, TRUE,
                          DUPLICATE_SAME_ACCESS);

        STARTUPINFOW si = {};
        si.cb = sizeof(si);
        si.lpDesktop = deskPath.data();
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput = nul;
        si.hStdOutput = out;
        si.hStdError = err;
        PROCESS_INFORMATION pi = {};
        std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
        cmdBuf.push_back(L'\0');
        if (!::CreateProcessW(nullptr, cmdBuf.data(), nullptr, nullptr, TRUE,
                              CREATE_SUSPENDED | CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT, nullptr,
                              cwd.empty() ? nullptr : cwd.c_str(), &si, &pi))
        {
            Err(L"[quietrun] cannot start " + cmd + L", error " + std::to_wstring(::GetLastError()));
            return 2;
        }
        ::AssignProcessToJobObject(st.job, pi.hProcess);
        ::ResumeThread(pi.hThread);

        const ULONGLONG deadline = ::GetTickCount64() + static_cast<ULONGLONG>(timeoutSec) * 1000;
        bool timedOut = false;
        for (;;)
        {
            const DWORD w = ::WaitForSingleObject(pi.hProcess, 200);
            EnumCtx ctx{&st, JobPids(st.job)};
            ::EnumDesktopWindows(desk, OnDesktopWindow, reinterpret_cast<LPARAM>(&ctx));
            const bool primaryDone = w == WAIT_OBJECT_0;
            if (primaryDone && (!waitAll || ActiveProcesses(st.job) == 0))
            {
                break;
            }
            if (::GetTickCount64() > deadline)
            {
                timedOut = true;
                ::TerminateJobObject(st.job, kExitTimeout);
                ::WaitForSingleObject(pi.hProcess, 5000);
                break;
            }
        }
        DWORD code = 0;
        ::GetExitCodeProcess(pi.hProcess, &code);
        if (timedOut)
        {
            code = kExitTimeout;
        }
        // The hidden console host leaves the job a moment after its client, so give
        // the job a second to drain before counting what is really left behind.
        for (int k = 0; k < 10 && ActiveProcesses(st.job) != 0; ++k)
        {
            ::Sleep(100);
        }
        const DWORD leftover = ActiveProcesses(st.job);

        Err(L"[quietrun] exit=" + std::to_wstring(code) + L" timeout=" + (timedOut ? L"yes" : L"no") + L" dialogs=" +
            std::to_wstring(st.dialogs.size()) + (leftover ? L" killed-leftover=" + std::to_wstring(leftover) : L""));

        if (!jsonPath.empty())
        {
            std::wstring j = L"{\"command\":\"" + JsonEscape(cmd) + L"\",\"exit\":" + std::to_wstring(code) +
                             L",\"timeout\":" + (timedOut ? L"true" : L"false") + L",\"dialogs\":[";
            for (size_t k = 0; k < st.dialogs.size(); ++k)
            {
                const Dialog& d = st.dialogs[k];
                j += (k ? L"," : L"") + std::wstring(L"{\"pid\":") + std::to_wstring(d.pid) + L",\"title\":\"" +
                     JsonEscape(d.title) + L"\",\"text\":\"" + JsonEscape(d.text) + L"\",\"action\":\"" +
                     JsonEscape(d.action) + L"\"}";
            }
            j += L"]}\n";
            HANDLE f = ::CreateFileW(jsonPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
            if (f != INVALID_HANDLE_VALUE)
            {
                const std::string s = Utf8(j);
                DWORD w = 0;
                ::WriteFile(f, s.data(), static_cast<DWORD>(s.size()), &w, nullptr);
                ::CloseHandle(f);
            }
        }
        ::CloseHandle(pi.hThread);
        ::CloseHandle(pi.hProcess);
        ::CloseHandle(st.job); // kills anything still running in the job
        ::CloseDesktop(desk);
        return static_cast<int>(code);
    }

    // ---- watch -----------------------------------------------------------------

    struct WatchCtx
    {
        std::vector<std::wstring> roots;
        bool dismiss = false;
        std::set<HWND>* seen = nullptr;
        HANDLE log = nullptr;
    };

    bool UnderRoots(const std::wstring& path, const std::vector<std::wstring>& roots)
    {
        for (const std::wstring& r : roots)
        {
            if (path.size() >= r.size() && ::CompareStringOrdinal(path.c_str(), static_cast<int>(r.size()), r.c_str(),
                                                                   static_cast<int>(r.size()), TRUE) == CSTR_EQUAL)
            {
                return true;
            }
        }
        return false;
    }

    void LogLine(HANDLE log, const std::wstring& line)
    {
        SYSTEMTIME t = {};
        ::GetLocalTime(&t);
        wchar_t stamp[32] = {};
        swprintf_s(stamp, L"%04u-%02u-%02u %02u:%02u:%02u ", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
        const std::string s = Utf8(stamp + line + L"\r\n");
        DWORD w = 0;
        ::WriteFile(log, s.data(), static_cast<DWORD>(s.size()), &w, nullptr);
    }

    BOOL CALLBACK OnTopWindow(HWND h, LPARAM lp)
    {
        auto* ctx = reinterpret_cast<WatchCtx*>(lp);
        if (!::IsWindowVisible(h) || ctx->seen->count(h))
        {
            return TRUE;
        }
        DWORD pid = 0;
        ::GetWindowThreadProcessId(h, &pid);
        const std::wstring cls = ClassOf(h);
        const bool isConsole = cls == L"ConsoleWindowClass" || cls == L"CASCADIA_HOSTING_WINDOW_CLASS";
        const bool isDialog = cls == L"#32770";
        if (!isConsole && !isDialog)
        {
            return TRUE;
        }
        const std::wstring path = ImagePath(pid);
        const bool ours = UnderRoots(path, ctx->roots);
        const bool wer = path.size() >= 12 && _wcsicmp(path.c_str() + path.size() - 12, L"WerFault.exe") == 0;
        if (isConsole)
        {
            ctx->seen->insert(h);
            LogLine(ctx->log, L"console-window pid=" + std::to_wstring(pid) + L" image=" + path + L" title=\"" +
                                  TextOf(h) + L"\"");
            return TRUE;
        }
        if (!ours && !wer)
        {
            return TRUE;
        }
        ctx->seen->insert(h);
        bool isMsgBox = false;
        const Dialog d = ReadDialog(h, pid, ctx->dismiss && ours, isMsgBox);
        LogLine(ctx->log, std::wstring(isMsgBox ? L"message-box" : wer ? L"crash-dialog" : L"dialog") + L" pid=" +
                              std::to_wstring(pid) + L" image=" + path + L" title=\"" + d.title + L"\" text=\"" + d.text +
                              L"\" action=" + d.action);
        return TRUE;
    }

    int Watch(int argc, wchar_t** argv)
    {
        std::wstring logPath;
        std::wstring rootsArg;
        bool dismiss = false;
        DWORD interval = 500;
        for (int i = 2; i < argc; ++i)
        {
            const std::wstring a = argv[i];
            if (a == L"--log" && i + 1 < argc) logPath = argv[++i];
            else if (a == L"--roots" && i + 1 < argc) rootsArg = argv[++i];
            else if (a == L"--dismiss") dismiss = true;
            else if (a == L"--interval" && i + 1 < argc) interval = static_cast<DWORD>(_wtoi(argv[++i]));
        }
        if (logPath.empty())
        {
            Err(L"[quietrun] usage: quietrun watch --log FILE [--roots LIST] [--dismiss] [--interval MS]");
            return 2;
        }
        WatchCtx ctx;
        ctx.dismiss = dismiss;
        size_t start = 0;
        while (start < rootsArg.size())
        {
            size_t end = rootsArg.find(L';', start);
            if (end == std::wstring::npos) end = rootsArg.size();
            if (end > start) ctx.roots.push_back(rootsArg.substr(start, end - start));
            start = end + 1;
        }
        ctx.log = ::CreateFileW(logPath.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
        if (ctx.log == INVALID_HANDLE_VALUE)
        {
            Err(L"[quietrun] cannot open the log");
            return 2;
        }
        LogLine(ctx.log, L"watch started");
        std::set<HWND> seen;
        ctx.seen = &seen;
        // Windows already open belong to the person at the desk. Only new ones count.
        ::EnumWindows(
            [](HWND h, LPARAM lp) -> BOOL {
                reinterpret_cast<std::set<HWND>*>(lp)->insert(h);
                return TRUE;
            },
            reinterpret_cast<LPARAM>(&seen));
        for (;;)
        {
            ::EnumWindows(OnTopWindow, reinterpret_cast<LPARAM>(&ctx));
            for (auto it = seen.begin(); it != seen.end();)
            {
                it = ::IsWindow(*it) ? std::next(it) : seen.erase(it);
            }
            ::Sleep(interval);
        }
    }
} // namespace

int wmain(int argc, wchar_t** argv)
{
    if (argc >= 2 && std::wstring(argv[1]) == L"run")
    {
        return Run(argc, argv);
    }
    if (argc >= 2 && std::wstring(argv[1]) == L"watch")
    {
        return Watch(argc, argv);
    }
    Err(L"[quietrun] usage: quietrun run [--timeout SEC] [--json FILE] [--cwd DIR] [--all] -- program [args...]");
    Err(L"           quietrun watch --log FILE [--roots LIST] [--dismiss]");
    return 2;
}
