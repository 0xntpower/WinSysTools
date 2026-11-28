// uiprobe.cpp -- window geometry and toolbar colour of a GUI tool, as JSON (T-M7).
//
//   uiprobe.exe [--class NAME] [--wait MS] [--settle MS] -- <exe> [args...]
//
// Run it through quietrun. It starts the tool on the same hidden desktop, waits
// for the tool's top-level window (of class NAME when given, otherwise the
// largest visible window that is not a dialog), lets it settle, then measures:
//
//   w h x y show   GetWindowRect and the showCmd of GetWindowPlacement
//   toolbar        the first ToolbarWindow32 under the frame, captured with
//                  PrintWindow, and the pixel 4 from its right edge at half
//                  height, which is the empty area right of the last button
//                  when lastButtonRight is smaller than sampleX
//   appsLight      AppsUseLightTheme of the session (0 means dark mode)
//
// Then it terminates the tool, which it started itself, so the tool never
// writes its config on exit. Prints one JSON line. Exit 0 when the window was
// measured, 3 when no window showed within the wait, 2 on a start failure.
#include <windows.h>
#include <commctrl.h>
#include <cstdio>
#include <memory>
#include <string>
#include <type_traits>
#include <vector>

namespace
{
    constexpr DWORD kDefaultWaitMs = 15000;
    constexpr DWORD kDefaultSettleMs = 1500;
    constexpr DWORD kPollMs = 100;
    constexpr int kSampleInset = 4;

    struct HandleCloser
    {
        void operator()(HANDLE h) const noexcept
        {
            if (h != nullptr && h != INVALID_HANDLE_VALUE)
            {
                ::CloseHandle(h);
            }
        }
    };
    using UniqueHandle = std::unique_ptr<std::remove_pointer_t<HANDLE>, HandleCloser>;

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

    std::wstring Json(const std::wstring& s)
    {
        std::wstring o;
        for (const wchar_t c : s)
        {
            if (c == L'"' || c == L'\\')
            {
                o += L'\\';
                o += c;
            }
            else if (c < 0x20)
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
        return o;
    }

    std::wstring ClassOf(HWND h)
    {
        wchar_t c[256] = {};
        return ::GetClassNameW(h, c, 256) > 0 ? std::wstring(c) : std::wstring();
    }

    struct FindCtx
    {
        DWORD pid = 0;
        std::wstring cls;
        HWND best = nullptr;
        LONG bestArea = -1;
    };

    BOOL CALLBACK OnTop(HWND h, LPARAM lp)
    {
        auto* ctx = reinterpret_cast<FindCtx*>(lp);
        DWORD pid = 0;
        ::GetWindowThreadProcessId(h, &pid);
        if (pid != ctx->pid || !::IsWindowVisible(h))
        {
            return TRUE;
        }
        const std::wstring cls = ClassOf(h);
        if (!ctx->cls.empty() ? cls != ctx->cls : cls == L"#32770")
        {
            return TRUE;
        }
        RECT r{};
        if (!::GetWindowRect(h, &r))
        {
            return TRUE;
        }
        const LONG area = (r.right - r.left) * (r.bottom - r.top);
        if (area > ctx->bestArea)
        {
            ctx->best = h;
            ctx->bestArea = area;
        }
        return TRUE;
    }

    BOOL CALLBACK OnChild(HWND h, LPARAM lp)
    {
        auto* out = reinterpret_cast<HWND*>(lp);
        if (*out == nullptr && ClassOf(h) == TOOLBARCLASSNAMEW && ::IsWindowVisible(h))
        {
            *out = h;
            return FALSE;
        }
        return TRUE;
    }

    DWORD ReadAppsUseLightTheme()
    {
        DWORD v = 1;
        DWORD size = sizeof(v);
        if (::RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                           L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &v, &size) != ERROR_SUCCESS)
        {
            return 1;
        }
        return v;
    }

    // Captures the window into a top-down 32-bit DIB and returns the pixel at (x, y),
    // or false. flags is passed to PrintWindow.
    bool Capture(HWND h, int w, int ht, int x, int y, UINT flags, COLORREF& out)
    {
        const HDC screen = ::GetDC(nullptr);
        if (screen == nullptr)
        {
            return false;
        }
        const HDC mem = ::CreateCompatibleDC(screen);
        ::ReleaseDC(nullptr, screen);
        if (mem == nullptr)
        {
            return false;
        }
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
        bi.bmiHeader.biWidth = w;
        bi.bmiHeader.biHeight = -ht;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        const HBITMAP bmp = ::CreateDIBSection(mem, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        bool ok = false;
        if (bmp != nullptr && bits != nullptr)
        {
            const HGDIOBJ old = ::SelectObject(mem, bmp);
            if (::PrintWindow(h, mem, flags))
            {
                ::GdiFlush();
                const auto* px = static_cast<const DWORD*>(bits) + static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x);
                out = RGB((*px >> 16) & 0xFF, (*px >> 8) & 0xFF, *px & 0xFF);
                ok = true;
            }
            ::SelectObject(mem, old);
            ::DeleteObject(bmp);
        }
        ::DeleteDC(mem);
        return ok;
    }

    // TB_GETITEMRECT writes a RECT in the toolbar's own process, so the buffer must
    // live there. Returns right of the last button, or -1.
    LONG LastButtonRight(HANDLE process, HWND tb, LRESULT count)
    {
        if (count <= 0)
        {
            return -1;
        }
        void* remote = ::VirtualAllocEx(process, nullptr, sizeof(RECT), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (remote == nullptr)
        {
            return -1;
        }
        RECT r{};
        SIZE_T got = 0;
        DWORD_PTR res = 0;
        const bool ok = ::SendMessageTimeoutW(tb, TB_GETITEMRECT, static_cast<WPARAM>(count - 1), reinterpret_cast<LPARAM>(remote),
                                              SMTO_ABORTIFHUNG, 2000, &res) != 0 &&
                        res != 0 && ::ReadProcessMemory(process, remote, &r, sizeof(r), &got) && got == sizeof(r);
        ::VirtualFreeEx(process, remote, 0, MEM_RELEASE);
        return ok ? r.right : -1;
    }
}

int wmain(int argc, wchar_t** argv)
{
    std::wstring cls;
    DWORD waitMs = kDefaultWaitMs;
    DWORD settleMs = kDefaultSettleMs;
    int at = 0;
    for (int i = 1; i < argc; ++i)
    {
        const std::wstring a = argv[i];
        if (a == L"--")
        {
            at = i + 1;
            break;
        }
        if (a == L"--class" && i + 1 < argc)
        {
            cls = argv[++i];
        }
        else if (a == L"--wait" && i + 1 < argc)
        {
            waitMs = static_cast<DWORD>(std::wcstoul(argv[++i], nullptr, 10));
        }
        else if (a == L"--settle" && i + 1 < argc)
        {
            settleMs = static_cast<DWORD>(std::wcstoul(argv[++i], nullptr, 10));
        }
    }
    if (at == 0 || at >= argc)
    {
        std::fwprintf(stderr, L"usage: uiprobe.exe [--class NAME] [--wait MS] [--settle MS] -- <exe> [args...]\n");
        return 2;
    }
    std::wstring cmd;
    for (int k = at; k < argc; ++k)
    {
        cmd += (cmd.empty() ? L"" : L" ") + Quote(argv[k]);
    }
    std::vector<wchar_t> buf(cmd.begin(), cmd.end());
    buf.push_back(L'\0');
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!::CreateProcessW(nullptr, buf.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi))
    {
        std::wprintf(L"{\"error\":\"CreateProcess %lu\"}\n", ::GetLastError());
        return 2;
    }
    const UniqueHandle process(pi.hProcess);
    const UniqueHandle thread(pi.hThread);
    (void)::WaitForInputIdle(process.get(), waitMs);

    FindCtx ctx;
    ctx.pid = pi.dwProcessId;
    ctx.cls = cls;
    const ULONGLONG deadline = ::GetTickCount64() + waitMs;
    while (ctx.best == nullptr && ::GetTickCount64() < deadline && ::WaitForSingleObject(process.get(), kPollMs) == WAIT_TIMEOUT)
    {
        ::EnumWindows(OnTop, reinterpret_cast<LPARAM>(&ctx));
    }
    if (ctx.best == nullptr)
    {
        DWORD code = 0;
        const bool exited = ::GetExitCodeProcess(process.get(), &code) && code != STILL_ACTIVE;
        ::TerminateProcess(process.get(), 1);
        std::wprintf(L"{\"error\":\"no window\",\"exited\":%ls,\"exit\":%lu}\n", exited ? L"true" : L"false", code);
        return 3;
    }
    ::Sleep(settleMs);

    RECT r{};
    WINDOWPLACEMENT wp{};
    wp.length = sizeof(wp);
    const HWND frame = ctx.best;
    const bool rectOk = ::GetWindowRect(frame, &r) != FALSE;
    const bool placeOk = ::GetWindowPlacement(frame, &wp) != FALSE;

    std::wstring tbJson = L"{\"found\":false}";
    HWND tb = nullptr;
    ::EnumChildWindows(frame, OnChild, reinterpret_cast<LPARAM>(&tb));
    if (tb != nullptr)
    {
        RECT tr{};
        ::GetClientRect(tb, &tr);
        const int w = tr.right - tr.left;
        const int h = tr.bottom - tr.top;
        const LRESULT count = ::SendMessageW(tb, TB_BUTTONCOUNT, 0, 0);
        const int sx = w - kSampleInset;
        const int sy = h / 2;
        COLORREF px = 0;
        const wchar_t* method = L"none";
        if (w > kSampleInset && h > 0)
        {
            if (Capture(tb, w, h, sx, sy, PW_RENDERFULLCONTENT, px))
            {
                method = L"PW_RENDERFULLCONTENT";
            }
            else if (Capture(tb, w, h, sx, sy, 0, px))
            {
                method = L"PrintWindow";
            }
        }
        const LONG lastRight = LastButtonRight(process.get(), tb, count);
        wchar_t b[320] = {};
        swprintf_s(b,
                   L"{\"found\":true,\"w\":%d,\"h\":%d,\"buttons\":%lld,\"lastButtonRight\":%ld,\"sampleX\":%d,\"pixel\":[%u,%u,%u],\"method\":\"%ls\"}",
                   w, h, static_cast<long long>(count), lastRight, sx, GetRValue(px), GetGValue(px), GetBValue(px), method);
        tbJson = b;
    }

    const std::wstring frameClass = ClassOf(frame);
    ::TerminateProcess(process.get(), 0);
    ::WaitForSingleObject(process.get(), 5000);

    std::wprintf(L"{\"exe\":\"%ls\",\"class\":\"%ls\",\"x\":%ld,\"y\":%ld,\"w\":%ld,\"h\":%ld,\"show\":%u,\"rectOk\":%ls,\"placementOk\":%ls,\"screen\":[%d,%d],\"appsLight\":%lu,\"toolbar\":%ls}\n",
                 Json(argv[at]).c_str(), Json(frameClass).c_str(), r.left, r.top, r.right - r.left, r.bottom - r.top,
                 wp.showCmd, rectOk ? L"true" : L"false", placeOk ? L"true" : L"false", ::GetSystemMetrics(SM_CXSCREEN),
                 ::GetSystemMetrics(SM_CYSCREEN), ReadAppsUseLightTheme(), tbJson.c_str());
    return 0;
}
