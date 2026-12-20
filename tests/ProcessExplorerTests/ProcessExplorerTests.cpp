// ProcessExplorerTests.cpp -- tests for the Process Explorer recreation (G1).
//
// Every process it inspects or acts on is a child it started itself: a "seed"
// copy of this exe that holds a named event, a temp file and msimg32.dll, a
// seed whose process DACL denies the actions, and a child that parks 20
// synchronous pipe reads. HKCU is redirected to a throwaway key for every
// settings and frame test, so the real Process Explorer settings are never read
// or written.
//
//   formatting       GroupNumber, FormatKb and the tree cell text
//   settings         load defaults, round trip, an unterminated font face (B-L4),
//                    a DWORD stored as binary, a failed save (A-M1)
//   data layer       the engine row of the seed, its modules and handles, PID 0
//                    has no modules, scan errors are reported (A-M5)
//   Find             one handle snapshot per search, the seed's hits, a stop
//                    request ends the search (P-C1, Q-M18, T-H6)
//   actions          a PID whose start time changed is left alone, the real one
//                    is acted on, a denied action returns its error (S-M23, S-L24)
//   frame            owner-data rows, the lower pane rebuilt on a selection and
//                    on F5 only, never by a tick, Save and a failed Save (P-H1,
//                    P-M1, Q-M13, T-H6)
//   stuck pipes      72 blocked reads walked 11 times: a bounded first walk,
//                    rows found, a fresh budget of kMaxAbandonedPerWalk on every
//                    walk spent only on handles not seen stuck before, at most
//                    kMaxAbandonedWorkers threads parked in all, and a process
//                    that parked workers on another process still exits
//                    (T-M12, G1-2)
//   defaults         the first-run placement, and the frame opened with no saved
//                    placement takes it (G1-1)
//
// Modes: --seed <tag>, --stuck, --pipes <tag>, --stuck-other <tag>, --probe
// (prints the T-H6 counts for the perf lane), --capture <file.bmp> (a picture
// of the frame for a manual look).
#include "ProcessExplorer/MainFrame.h"
#include "ProcessExplorer/Find.h"
#include "ProcessExplorer/Settings.h"
#include "check.h"
#include "TempDir.h"

#include <sddl.h>
#include <tlhelp32.h>

#include <chrono>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

CAppModule _Module;

namespace
{
    using rews::test::QuoteArg;
    using rews::test::SelfPath;

    std::wstring SeedName(DWORD tag)
    {
        return L"rews-pe-seed-" + std::to_wstring(tag);
    }

    // ---- children -------------------------------------------------------

    int SeedMode(DWORD tag)
    {
        const std::wstring name = SeedName(tag);
        const rews::UniqueHandle ev(::CreateEventW(nullptr, TRUE, FALSE, (L"Local\\" + name).c_str()));
        wchar_t tmp[MAX_PATH] = {};
        const DWORD n = ::GetTempPathW(MAX_PATH, tmp);
        if (n == 0 || n >= MAX_PATH)
        {
            return 3;
        }
        const rews::UniqueFile f(::CreateFileW((std::wstring(tmp) + name + L".txt").c_str(), GENERIC_READ | GENERIC_WRITE,
                                               FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                               CREATE_ALWAYS, FILE_FLAG_DELETE_ON_CLOSE, nullptr));
        const rews::UniqueModule m(::LoadLibraryExW(L"msimg32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32));
        if (!ev || !f || !m)
        {
            return 2;
        }
        const rews::UniqueHandle ready(::OpenEventW(EVENT_MODIFY_STATE, FALSE, (L"Local\\" + name + L"-ready").c_str()));
        if (ready)
        {
            static_cast<void>(::SetEvent(ready.get()));
        }
        ::Sleep(120000);
        return 0;
    }

    // A seed child, killed when the test is done with it.
    struct Child
    {
        PROCESS_INFORMATION pi{};
        bool ok = false;

        Child(DWORD tag, const wchar_t* sddl)
        {
            const std::wstring name = SeedName(tag);
            const rews::UniqueHandle ready(::CreateEventW(nullptr, TRUE, FALSE, (L"Local\\" + name + L"-ready").c_str()));
            SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, FALSE};
            PSECURITY_DESCRIPTOR sd = nullptr;
            if (sddl && ::ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl, SDDL_REVISION_1, &sd, nullptr))
            {
                sa.lpSecurityDescriptor = sd;
            }
            std::wstring cmd = QuoteArg(SelfPath()) + L" --seed " + std::to_wstring(tag);
            STARTUPINFOW si{};
            si.cb = sizeof(si);
            // Named, because a child left to the default inherits an idle or below
            // normal class from its parent, and TestActions starts from normal.
            ok = ::CreateProcessW(nullptr, cmd.data(), sd ? &sa : nullptr, nullptr, FALSE, NORMAL_PRIORITY_CLASS,
                                  nullptr, nullptr, &si, &pi) != FALSE;
            if (sd)
            {
                ::LocalFree(sd);
            }
            ok = ok && ready && ::WaitForSingleObject(ready.get(), 15000) == WAIT_OBJECT_0;
        }

        ~Child()
        {
            if (pi.hProcess)
            {
                ::TerminateProcess(pi.hProcess, 0);
                ::WaitForSingleObject(pi.hProcess, 5000);
                ::CloseHandle(pi.hProcess);
                ::CloseHandle(pi.hThread);
            }
        }

        Child(const Child&) = delete;
        Child& operator=(const Child&) = delete;

        [[nodiscard]] DWORD Pid() const
        {
            return pi.dwProcessId;
        }

        [[nodiscard]] bool Alive() const
        {
            return ::WaitForSingleObject(pi.hProcess, 0) == WAIT_TIMEOUT;
        }
    };

    // HKCU mapped to a throwaway key for the life of this object.
    struct HkcuRedirect
    {
        std::wstring path = L"Software\\rews-ProcessExplorerTests-" + std::to_wstring(::GetCurrentProcessId());
        HKEY key = nullptr;
        bool ok = false;

        HkcuRedirect()
        {
            ok = ::RegCreateKeyExW(HKEY_CURRENT_USER, path.c_str(), 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &key,
                                   nullptr) == ERROR_SUCCESS &&
                 ::RegOverridePredefKey(HKEY_CURRENT_USER, key) == ERROR_SUCCESS;
        }

        ~HkcuRedirect()
        {
            ::RegOverridePredefKey(HKEY_CURRENT_USER, nullptr);
            if (key)
            {
                ::RegCloseKey(key);
            }
            ::RegDeleteTreeW(HKEY_CURRENT_USER, path.c_str());
            ::RegDeleteKeyW(HKEY_CURRENT_USER, path.c_str());
        }

        HkcuRedirect(const HkcuRedirect&) = delete;
        HkcuRedirect& operator=(const HkcuRedirect&) = delete;
    };

    int OwnThreadCount()
    {
        const rews::UniqueFile snap(::CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0));
        int n = 0;
        THREADENTRY32 te{};
        te.dwSize = sizeof(te);
        if (snap && ::Thread32First(snap.get(), &te))
        {
            do
            {
                n += te.th32OwnerProcessID == ::GetCurrentProcessId() ? 1 : 0;
            } while (::Thread32Next(snap.get(), &te));
        }
        return n;
    }

    const pe::ProcRow* FindRow(const std::vector<pe::ProcRow>& rows, DWORD pid)
    {
        for (const pe::ProcRow& r : rows)
        {
            if (r.pid == pid)
            {
                return &r;
            }
        }
        return nullptr;
    }

    std::vector<pe::FindTarget> Targets(const std::vector<pe::ProcRow>& rows)
    {
        std::vector<pe::FindTarget> t;
        for (const pe::ProcRow& r : rows)
        {
            t.push_back({r.pid, r.name});
        }
        return t;
    }

    // ---- formatting -----------------------------------------------------

    void TestFormatting()
    {
        CHECK(pe::GroupNumber(0) == L"0");
        CHECK(pe::GroupNumber(999) == L"999");
        CHECK(pe::GroupNumber(1000) == L"1,000");
        CHECK(pe::GroupNumber(1234567) == L"1,234,567");
        CHECK(pe::GroupNumber(18446744073709551615ULL) == L"18,446,744,073,709,551,615");
        CHECK(CMainFrame::FormatKb(0).empty());
        CHECK(CMainFrame::FormatKb(1) == L"1 K");
        CHECK(CMainFrame::FormatKb(1024) == L"1 K");
        CHECK(CMainFrame::FormatKb(1025) == L"2 K");
        CHECK(CMainFrame::FormatKb(1048576) == L"1,024 K");
        pe::ProcRow r;
        r.pid = 4321;
        r.name = L"x.exe";
        r.cpu = 0.004;
        r.privateBytes = 2048;
        r.description = L"desc";
        r.company = L"co";
        CHECK(CMainFrame::CellText(r, 0) == L"x.exe");
        CHECK(CMainFrame::CellText(r, 1) == L"4321");
        CHECK(CMainFrame::CellText(r, 2).empty());
        r.cpu = 12.5;
        CHECK(CMainFrame::CellText(r, 2) == L"12.50");
        CHECK(CMainFrame::CellText(r, 3) == L"2 K");
        CHECK(CMainFrame::CellText(r, 4).empty());
        CHECK(CMainFrame::CellText(r, 5) == L"desc");
        CHECK(CMainFrame::CellText(r, 6) == L"co");
        CHECK(CMainFrame::CellText(r, 7).empty());
        CHECK(pe::LowerText(L"AbC\\DLL") == L"abc\\dll");
    }

    // ---- settings -------------------------------------------------------

    // The first-run placement, from sub_14007D220 in procexp64.exe (G1-1).
    void TestDefaults()
    {
        const WINDOWPLACEMENT a = pe::DefaultPlacement(96, 96);
        CHECK(a.length == sizeof(a) && a.flags == 0 && a.showCmd == SW_SHOWNORMAL);
        CHECK(a.ptMinPosition.x == 0 && a.ptMinPosition.y == 0 && a.ptMaxPosition.x == 0 && a.ptMaxPosition.y == 0);
        CHECK(a.rcNormalPosition.left == 100 && a.rcNormalPosition.top == 50);
        CHECK(a.rcNormalPosition.right == 900 && a.rcNormalPosition.bottom == 650);
        const WINDOWPLACEMENT b = pe::DefaultPlacement(144, 120);
        CHECK(b.rcNormalPosition.left == 150 && b.rcNormalPosition.top == 63);
        CHECK(b.rcNormalPosition.right == 1350 && b.rcNormalPosition.bottom == 813);
    }

    void TestSettings()
    {
        HkcuRedirect hkcu;
        CHECK(hkcu.ok);
        const pe::Settings d = pe::LoadSettings();
        CHECK(d.intervalMs == 1000 && d.showLower && !d.lowerHandles && d.highlightMs == 1000);
        CHECK(!d.placement && !d.font);

        pe::Settings s;
        s.intervalMs = 2000;
        s.showLower = false;
        s.lowerHandles = true;
        s.highlightMs = 3000;
        WINDOWPLACEMENT wp{};
        wp.length = sizeof(wp);
        wp.showCmd = SW_SHOWMAXIMIZED;
        wp.rcNormalPosition = {10, 20, 810, 620};
        s.placement = wp;
        LOGFONTW lf{};
        lf.lfHeight = -12;
        wcscpy_s(lf.lfFaceName, L"Consolas");
        s.font = lf;
        CHECK(pe::SaveSettings(s));
        const pe::Settings back = pe::LoadSettings();
        CHECK(back.intervalMs == 2000 && !back.showLower && back.lowerHandles && back.highlightMs == 3000);
        CHECK(back.placement && back.placement->showCmd == SW_SHOWMAXIMIZED &&
              back.placement->rcNormalPosition.right == 810);
        CHECK(back.font && back.font->lfHeight == -12 && std::wstring(back.font->lfFaceName) == L"Consolas");

        rews::RegKey k;
        CHECK(k.open(HKEY_CURRENT_USER, pe::kSettingsKey, KEY_SET_VALUE | KEY_QUERY_VALUE));
        // A face name with no terminator is cut to LF_FACESIZE - 1 characters (B-L4).
        LOGFONTW bad{};
        bad.lfHeight = -9;
        for (wchar_t& c : bad.lfFaceName)
        {
            c = L'A';
        }
        CHECK(k.setBinary(L"Font", &bad, sizeof(bad)));
        // A DWORD stored as four binary bytes still reads, as the old 4-byte query did.
        const DWORD rate = 500;
        CHECK(k.setBinary(L"RefreshRate", &rate, sizeof(rate)));
        CHECK(k.setDword(L"HighlightDuration", 0));
        CHECK(k.setBinary(L"WindowPlacement", &wp, 8)); // wrong size, ignored
        const pe::Settings odd = pe::LoadSettings();
        CHECK(odd.font && wcslen(odd.font->lfFaceName) == LF_FACESIZE - 1);
        CHECK(odd.intervalMs == 500);
        CHECK(odd.highlightMs == 1000);
        CHECK(!odd.placement);
        const BYTE shortFont[10] = {};
        CHECK(k.setBinary(L"Font", shortFont, sizeof(shortFont)));
        CHECK(!pe::LoadSettings().font);
        k.reset();

        // A key that refuses writes makes SaveSettings report it (A-M1).
        PSECURITY_DESCRIPTOR sd = nullptr;
        CHECK(::ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:(D;;KW;;;WD)(A;;KA;;;WD)", SDDL_REVISION_1, &sd,
                                                                    nullptr) != FALSE);
        HKEY raw = nullptr;
        if (::RegOpenKeyExW(HKEY_CURRENT_USER, pe::kSettingsKey, 0, WRITE_DAC, &raw) == ERROR_SUCCESS)
        {
            CHECK(::RegSetKeySecurity(raw, DACL_SECURITY_INFORMATION, sd) == ERROR_SUCCESS);
            ::RegCloseKey(raw);
        }
        ::LocalFree(sd);
        CHECK(!pe::SaveSettings(s));
        if (::RegOpenKeyExW(HKEY_CURRENT_USER, pe::kSettingsKey, 0, WRITE_DAC, &raw) == ERROR_SUCCESS)
        {
            PSECURITY_DESCRIPTOR open = nullptr;
            if (::ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:(A;;KA;;;WD)", SDDL_REVISION_1, &open,
                                                                       nullptr))
            {
                static_cast<void>(::RegSetKeySecurity(raw, DACL_SECURITY_INFORMATION, open));
                ::LocalFree(open);
            }
            ::RegCloseKey(raw);
        }
    }

    // ---- data layer and Find --------------------------------------------

    void TestDataAndFind(DWORD tag)
    {
        Child seed(tag, nullptr);
        CHECK(seed.ok);
        if (!seed.ok)
        {
            return;
        }
        pe::Engine eng;
        static_cast<void>(eng.Refresh());
        ::Sleep(200);
        const std::vector<pe::ProcRow> rows = eng.Refresh();
        const pe::ProcRow* row = FindRow(rows, seed.Pid());
        CHECK(row != nullptr);
        if (row)
        {
            CHECK(row->parentPid == ::GetCurrentProcessId());
            CHECK(_wcsicmp(row->name.c_str(), L"ProcessExplorerTests.exe") == 0);
            CHECK(row->isOwn && !row->isService && !row->isSuspended);
            CHECK(!row->user.empty() && !row->threads.empty());
        }
        const pe::ProcRow* self = FindRow(rows, ::GetCurrentProcessId());
        CHECK(self && row && self->user == row->user);
        CHECK(FindRow(rows, 0) && FindRow(rows, 0)->name == L"System Idle Process");

        // Modules, with version info cached by path.
        pe::VersionCache cache;
        const rews::ScanResult<pe::ModuleRow> mods = pe::EnumModules(seed.Pid(), &cache);
        CHECK(mods.ok());
        bool msimg = false;
        for (const pe::ModuleRow& m : mods.items)
        {
            msimg = msimg || (_wcsicmp(m.name.c_str(), L"msimg32.dll") == 0 && !m.description.empty());
        }
        CHECK(msimg);
        CHECK(cache.size() == mods.items.size());
        CHECK(pe::EnumModules(seed.Pid(), nullptr).items.size() == mods.items.size());
        // PID 0 has no modules. A Toolhelp snapshot of 0 would list this process.
        const rews::ScanResult<pe::ModuleRow> idle = pe::EnumModules(0, nullptr);
        CHECK(idle.ok() && idle.items.empty());
        const rews::ScanResult<pe::ModuleRow> none = pe::EnumModules(0xFFFFFFF0u, nullptr);
        CHECK(!none.ok() && none.items.empty() && !none.Describe().empty());

        // Handles.
        const std::wstring name = SeedName(tag);
        const rews::ScanResult<pe::HandleRow> handles = pe::EnumHandles(seed.Pid());
        CHECK(handles.ok());
        bool event = false;
        bool file = false;
        for (const pe::HandleRow& h : handles.items)
        {
            event = event || (h.type == L"Event" && h.name.ends_with(L"\\" + name));
            file = file || (h.type == L"File" && h.name.ends_with(L"\\" + name + L".txt"));
        }
        CHECK(event);
        CHECK(file);

        // Find: one snapshot per search, whatever the number of processes (P-C1, T-H6).
        const std::vector<pe::FindTarget> targets = Targets(rows);
        int before = g_peHandleSnapshots.load();
        const std::vector<pe::FindHit> hits = pe::FindHandlesAndDlls(targets, pe::LowerText(name), std::stop_token{});
        CHECK(g_peHandleSnapshots.load() == before + 1);
        bool hitEvent = false;
        bool hitFile = false;
        for (const pe::FindHit& h : hits)
        {
            CHECK(h.pid == seed.Pid());
            hitEvent = hitEvent || h.type == L"Event";
            hitFile = hitFile || h.type == L"File";
        }
        CHECK(hitEvent);
        // More than kMaxAbandonedPerWalk stuck File handles elsewhere on the machine
        // use up one search's budget before the seed is reached. A new search gets
        // a fresh budget and skips the handles already known stuck, so the seed's
        // file turns up within the lifetime cap (G1-2).
        int searches = 1;
        while (!hitFile && searches < pe::kMaxAbandonedWorkers / pe::kMaxAbandonedPerWalk + 1)
        {
            ++searches;
            for (const pe::FindHit& h : pe::FindHandlesAndDlls(targets, pe::LowerText(name), std::stop_token{}))
            {
                hitFile = hitFile || h.type == L"File";
            }
        }
        if (searches > 1)
        {
            NOTE("the seed's File name took %d searches, %d stuck File handles on this machine parked a worker%s",
                 searches, pe::g_abandonedNameWorkers.load(),
                 pe::g_abandonedNameWorkers.load() >= pe::kMaxAbandonedWorkers ? " (the cap, not checked)" : "");
        }
        if (pe::g_abandonedNameWorkers.load() < pe::kMaxAbandonedWorkers)
        {
            CHECK(hitFile);
        }
        before = g_peHandleSnapshots.load();
        const std::vector<pe::FindHit> dll = pe::FindHandlesAndDlls(targets, L"msimg32", std::stop_token{});
        CHECK(g_peHandleSnapshots.load() == before + 1);
        bool hitDll = false;
        for (const pe::FindHit& h : dll)
        {
            hitDll = hitDll || (h.pid == seed.Pid() && h.type == L"DLL");
        }
        CHECK(hitDll);
        // A stop request ends the search with nothing more found.
        std::stop_source stop;
        stop.request_stop();
        CHECK(pe::FindHandlesAndDlls(targets, L"msimg32", stop.get_token()).empty());
        CHECK(pe::FindHandlesAndDlls(targets, L"", std::stop_token{}).empty());
    }

    // ---- actions ----------------------------------------------------------

    uint64_t CreateTimeOf(DWORD pid)
    {
        const rews::UniqueHandle h(::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
        return h ? pe::ProcessCreateTime(h.get()) : 0;
    }

    // An enabled SeDebugPrivilege opens a process whatever its DACL. An elevated
    // PowerShell turns it on (the .NET process classes do) and every child it
    // starts inherits it, a CI runner included. Turning it off makes the denials
    // below the DACL's own. True when it was on.
    [[nodiscard]] bool DropDebugPrivilege()
    {
        HANDLE raw = nullptr;
        if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &raw))
        {
            return false;
        }
        const rews::UniqueHandle token(raw);
        TOKEN_PRIVILEGES off{};
        off.PrivilegeCount = 1;
        if (!::LookupPrivilegeValueW(nullptr, SE_DEBUG_NAME, &off.Privileges[0].Luid))
        {
            return false;
        }
        TOKEN_PRIVILEGES before{};
        DWORD size = 0;
        return ::AdjustTokenPrivileges(token.get(), FALSE, &off, sizeof(before), &before, &size) &&
               before.PrivilegeCount == 1 && (before.Privileges[0].Attributes & SE_PRIVILEGE_ENABLED) != 0;
    }

    void TestActions(DWORD tag)
    {
        Child seed(tag, nullptr);
        CHECK(seed.ok);
        if (!seed.ok)
        {
            return;
        }
        const DWORD pid = seed.Pid();
        const uint64_t created = CreateTimeOf(pid);
        CHECK(created != 0);

        // A stale row (another start time on the same PID) is never acted on (S-M23).
        CHECK(pe::KillProcess(pid, created + 1) == ERROR_SUCCESS);
        CHECK(seed.Alive());
        CHECK(pe::SetProcessPriority(pid, created + 1, IDLE_PRIORITY_CLASS) == ERROR_SUCCESS);
        CHECK(::GetPriorityClass(seed.pi.hProcess) == NORMAL_PRIORITY_CLASS);
        CHECK(pe::SuspendOrResume(pid, created + 1, false) == ERROR_SUCCESS);

        // The confirmed process is.
        CHECK(pe::SetProcessPriority(pid, created, BELOW_NORMAL_PRIORITY_CLASS) == ERROR_SUCCESS);
        CHECK(::GetPriorityClass(seed.pi.hProcess) == BELOW_NORMAL_PRIORITY_CLASS);
        CHECK(pe::SuspendOrResume(pid, created, false) == ERROR_SUCCESS);
        // The threads reach their suspended wait a moment after the call returns.
        pe::Engine eng;
        bool suspended = false;
        for (int i = 0; i < 40 && !suspended; ++i)
        {
            const std::vector<pe::ProcRow> rows = eng.Refresh();
            suspended = FindRow(rows, pid) && FindRow(rows, pid)->isSuspended;
            if (!suspended)
            {
                ::Sleep(50);
            }
        }
        CHECK(suspended);
        CHECK(pe::SuspendOrResume(pid, created, true) == ERROR_SUCCESS);
        CHECK(pe::KillProcess(pid, created) == ERROR_SUCCESS);
        CHECK(::WaitForSingleObject(seed.pi.hProcess, 5000) == WAIT_OBJECT_0);
        DWORD code = 0;
        CHECK(::GetExitCodeProcess(seed.pi.hProcess, &code) && code == 1);
        // A process that is gone leaves nothing to do.
        CHECK(pe::KillProcess(0xFFFFFFF0u, 1) == ERROR_SUCCESS);

        // A process whose DACL denies the actions: each returns the error the
        // frame shows (S-L24), and the handle list says why it is empty (A-M5).
        // Denied to Everyone: TERMINATE 0x1, DUP_HANDLE 0x40, SET_INFORMATION 0x200, SUSPEND_RESUME 0x800.
        if (DropDebugPrivilege())
        {
            NOTE("SeDebugPrivilege was enabled, turned off for the DACL checks");
        }
        Child locked(tag + 1, L"D:(D;;0xA41;;;WD)(A;;0x1FFFFF;;;WD)");
        CHECK(locked.ok);
        if (locked.ok)
        {
            const uint64_t lc = CreateTimeOf(locked.Pid());
            CHECK(pe::KillProcess(locked.Pid(), lc) == ERROR_ACCESS_DENIED);
            CHECK(pe::SetProcessPriority(locked.Pid(), lc, IDLE_PRIORITY_CLASS) == ERROR_ACCESS_DENIED);
            CHECK(pe::SuspendOrResume(locked.Pid(), lc, false) == ERROR_ACCESS_DENIED);
            CHECK(locked.Alive());
            const rews::ScanResult<pe::HandleRow> h = pe::EnumHandles(locked.Pid());
            CHECK(!h.ok() && h.error == HRESULT_FROM_WIN32(ERROR_ACCESS_DENIED) && h.items.empty());
            CHECK(h.Describe().starts_with(L"OpenProcess: "));
        }
    }

    // ---- frame ------------------------------------------------------------

    struct FrameCounts
    {
        int selectSnapshots = -1; // snapshots taken by one selection in Handles view
        int tickSnapshots = -1;   // snapshots taken by five refresh ticks after it
        int f5Snapshots = -1;     // snapshots taken by one F5
    };

    FrameCounts RunFrame(DWORD tag, const wchar_t* capture)
    {
        FrameCounts out;
        Child seed(tag, nullptr);
        CHECK(seed.ok);
        HkcuRedirect hkcu; // LoadConfig and SaveConfig see a throwaway HKCU
        CHECK(hkcu.ok);
        if (!seed.ok || !hkcu.ok)
        {
            return out;
        }
        CMainFrame frame;
        CHECK(frame.CreateEx() != nullptr);
        if (!frame.IsWindow())
        {
            return out;
        }
        frame.ShowWindow(SW_SHOWNORMAL);
        // No saved placement in the throwaway HKCU: the original's default (G1-1).
        if (HDC dc = ::GetDC(nullptr))
        {
            const WINDOWPLACEMENT want =
                pe::DefaultPlacement(::GetDeviceCaps(dc, LOGPIXELSX), ::GetDeviceCaps(dc, LOGPIXELSY));
            ::ReleaseDC(nullptr, dc);
            WINDOWPLACEMENT got{};
            got.length = sizeof(got);
            CHECK(frame.GetWindowPlacement(&got) != FALSE);
            CHECK(::EqualRect(&got.rcNormalPosition, &want.rcNormalPosition) != FALSE);
        }
        frame.Refresh();
        ::Sleep(200);
        frame.Refresh();

        // Owner data: the list holds no items of its own, it serves m_rows (P-M1).
        CHECK(frame.m_tree.GetItemCount() == static_cast<int>(frame.m_rows.size()));
        CHECK((frame.m_tree.GetStyle() & LVS_OWNERDATA) != 0);
        int index = -1;
        for (int i = 0; i < static_cast<int>(frame.m_rows.size()); ++i)
        {
            index = frame.m_rows[i].pid == seed.Pid() ? i : index;
        }
        CHECK(index >= 0);
        if (index < 0)
        {
            frame.DestroyWindow();
            return out;
        }
        wchar_t text[64] = {};
        frame.m_tree.GetItemText(index, 1, text, 64);
        CHECK(std::wstring(text) == std::to_wstring(seed.Pid()));
        LVITEMW item{};
        item.mask = LVIF_INDENT;
        item.iItem = index;
        CHECK(frame.m_tree.GetItem(&item) && item.iIndent == frame.m_depth[index] && item.iIndent >= 1);

        BOOL handled = TRUE;
        frame.OnLowerHandles(0, 0, nullptr, handled);
        int before = g_peHandleSnapshots.load();
        frame.m_tree.SetItemState(index, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        out.selectSnapshots = g_peHandleSnapshots.load() - before;
        CHECK(frame.m_lowerPid == seed.Pid());
        const int lowerRows = frame.m_lower.GetItemCount();
        CHECK(lowerRows > 0);

        // Ticks keep the selection and never touch the lower pane (P-H1).
        before = g_peHandleSnapshots.load();
        for (int i = 0; i < 5; ++i)
        {
            frame.Refresh();
            CHECK(frame.SelectedPid() == seed.Pid());
        }
        out.tickSnapshots = g_peHandleSnapshots.load() - before;
        CHECK(frame.m_lower.GetItemCount() == lowerRows);
        // F5 is the one refresh that rebuilds the lower pane.
        before = g_peHandleSnapshots.load();
        frame.OnRefresh(0, 0, nullptr, handled);
        out.f5Snapshots = g_peHandleSnapshots.load() - before;

        // Save, and a Save that cannot create its file (Q-M13).
        rews::test::TempDir dir;
        const std::wstring path = (dir.path() / L"tree.txt").wstring();
        CHECK(frame.SaveTreeToFile(path.c_str()) == ERROR_SUCCESS);
        const std::vector<unsigned char> bytes = rews::test::ReadAll(path);
        CHECK(bytes.size() > 2 && bytes[0] == 0xFF && bytes[1] == 0xFE);
        std::wstring saved(reinterpret_cast<const wchar_t*>(bytes.data()) + 1, (bytes.size() - 2) / sizeof(wchar_t));
        CHECK(saved.starts_with(L"Process\tPID\tCPU\tPrivate Bytes\tWorking Set\tDescription\tCompany Name\r\n"));
        size_t lines = 0;
        for (size_t at = saved.find(L"\r\n"); at != std::wstring::npos; at = saved.find(L"\r\n", at + 2))
        {
            ++lines;
        }
        CHECK(lines == frame.m_rows.size() + 1);
        const std::wstring missing = (dir.path() / L"no-such-folder" / L"tree.txt").wstring();
        CHECK(frame.SaveTreeToFile(missing.c_str()) == ERROR_PATH_NOT_FOUND);

        if (capture)
        {
            const ULONGLONG until = ::GetTickCount64() + 1500;
            MSG msg{};
            while (::GetTickCount64() < until)
            {
                while (::PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
                {
                    ::TranslateMessage(&msg);
                    ::DispatchMessageW(&msg);
                }
                ::Sleep(20);
            }
            CRect rc;
            frame.GetWindowRect(&rc);
            HDC screen = ::GetDC(nullptr);
            HDC mem = ::CreateCompatibleDC(screen);
            BITMAPINFO bi{};
            bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
            bi.bmiHeader.biWidth = rc.Width();
            bi.bmiHeader.biHeight = rc.Height();
            bi.bmiHeader.biPlanes = 1;
            bi.bmiHeader.biBitCount = 24;
            void* bits = nullptr;
            HBITMAP bmp = ::CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
            HGDIOBJ old = ::SelectObject(mem, bmp);
            if (!::PrintWindow(frame, mem, 0))
            {
                NOTE("PrintWindow failed %lu", ::GetLastError());
            }
            ::SelectObject(mem, old);
            const DWORD stride = (static_cast<DWORD>(rc.Width()) * 3 + 3) & ~3u;
            const DWORD size = stride * static_cast<DWORD>(rc.Height());
            BITMAPFILEHEADER fh{};
            fh.bfType = 0x4D42;
            fh.bfOffBits = sizeof(fh) + sizeof(bi.bmiHeader);
            fh.bfSize = fh.bfOffBits + size;
            FILE* f = nullptr;
            if (_wfopen_s(&f, capture, L"wb") == 0 && f)
            {
                std::fwrite(&fh, sizeof(fh), 1, f);
                std::fwrite(&bi.bmiHeader, sizeof(bi.bmiHeader), 1, f);
                std::fwrite(bits, size, 1, f);
                std::fclose(f);
            }
            ::DeleteObject(bmp);
            ::DeleteDC(mem);
            ::ReleaseDC(nullptr, screen);
        }
        frame.DestroyWindow();
        return out;
    }

    void TestFrame(DWORD tag)
    {
        const FrameCounts c = RunFrame(tag, nullptr);
        CHECK(c.selectSnapshots == 1);
        CHECK(c.tickSnapshots == 0);
        CHECK(c.f5Snapshots == 1);
    }

    // ---- stuck pipes (T-M12), run in a child so the abandon count starts at 0

    // More stuck handles than the lifetime cap, walked again and again, so the
    // run shows the per-walk budget, its reset on every walk, the known stuck
    // handles skipped and the hard cap (G1-2).
    int StuckMode()
    {
        constexpr int kPipes = pe::kMaxAbandonedWorkers + 8;
        constexpr int kWalks = pe::kMaxAbandonedWorkers / pe::kMaxAbandonedPerWalk + 3;
        const std::wstring name = L"\\\\.\\pipe\\rews-pe-stuck-" + std::to_wstring(::GetCurrentProcessId());
        std::vector<rews::UniqueFile> servers;
        std::vector<rews::UniqueFile> clients;
        for (int i = 0; i < kPipes; ++i)
        {
            servers.emplace_back(::CreateNamedPipeW(name.c_str(), PIPE_ACCESS_DUPLEX, PIPE_TYPE_BYTE | PIPE_WAIT, kPipes,
                                                    4096, 4096, 0, nullptr));
            // GENERIC_READ only, so the access mask is not the skipped kSyncPipeAccess.
            clients.emplace_back(::CreateFileW(name.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr));
            if (!servers.back() || !clients.back())
            {
                std::printf("stuck: pipe %d failed %lu\n", i, ::GetLastError());
                return 10;
            }
        }
        for (rews::UniqueFile& c : clients)
        {
            const HANDLE h = c.get();
            std::thread(
                [h]
                {
                    char b = 0;
                    DWORD got = 0;
                    static_cast<void>(::ReadFile(h, &b, 1, &got, nullptr)); // never completes
                })
                .detach();
        }
        ::Sleep(300);
        const int threadsBefore = OwnThreadCount();
        std::vector<long long> ms;
        std::vector<int> added;
        int files = 0;
        for (int walk = 0; walk < kWalks; ++walk)
        {
            const int parked = pe::g_abandonedNameWorkers.load();
            const auto t0 = std::chrono::steady_clock::now();
            const rews::ScanResult<pe::HandleRow> rows = pe::EnumHandles(::GetCurrentProcessId());
            ms.push_back(
                std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count());
            added.push_back(pe::g_abandonedNameWorkers.load() - parked);
            if (walk == 0)
            {
                for (const pe::HandleRow& h : rows.items)
                {
                    files += h.type == L"File" ? 1 : 0;
                }
            }
        }
        const int threadsAfter = OwnThreadCount();
        std::printf("stuck: walks of %lld ms first and %lld ms last, %d File rows, threads %d -> %d, abandoned %d, "
                    "known %zu, added per walk",
                    ms.front(), ms.back(), files, threadsBefore, threadsAfter, pe::g_abandonedNameWorkers.load(),
                    pe::g_stuckHandles.Size());
        for (const int a : added)
        {
            std::printf(" %d", a);
        }
        std::printf("\n");
        std::fflush(stdout);
        const long long bound = (pe::kMaxAbandonedPerWalk + 2) * static_cast<long long>(pe::kNameQueryTimeoutMs) + 3000;
        int fail = 0;
        fail |= ms.front() < bound ? 0 : 1;
        fail |= files >= 2 * kPipes ? 0 : 2; // both pipe ends listed, named or not
        // Every walk spends a fresh budget on handles never seen stuck before,
        // until the lifetime cap is reached. Then nothing more is parked.
        for (int walk = 0; walk < kWalks; ++walk)
        {
            const int full = pe::kMaxAbandonedWorkers / pe::kMaxAbandonedPerWalk;
            fail |= added[walk] == (walk < full ? pe::kMaxAbandonedPerWalk : 0) ? 0 : 4;
        }
        fail |= threadsAfter - threadsBefore <= pe::kMaxAbandonedWorkers ? 0 : 8;
        fail |= pe::g_abandonedNameWorkers.load() == pe::kMaxAbandonedWorkers ? 0 : 16;
        fail |= ms.back() < 1500 ? 0 : 32;
        fail |= pe::g_stuckHandles.Size() == static_cast<size_t>(pe::kMaxAbandonedWorkers) ? 0 : 64;
        // The parked workers wait on the same file objects as the parked reads, so
        // the normal exit path can wait on them. End the process outright.
        ::TerminateProcess(::GetCurrentProcess(), static_cast<UINT>(fail));
        return fail;
    }

    // A child that only parks 20 synchronous pipe reads, for --stuck-other.
    int PipesMode(DWORD tag)
    {
        constexpr int kPipes = 20;
        const std::wstring name = L"\\\\.\\pipe\\rews-pe-other-" + std::to_wstring(::GetCurrentProcessId());
        std::vector<rews::UniqueFile> ends;
        for (int i = 0; i < kPipes; ++i)
        {
            ends.emplace_back(::CreateNamedPipeW(name.c_str(), PIPE_ACCESS_DUPLEX, PIPE_TYPE_BYTE | PIPE_WAIT, kPipes,
                                                 4096, 4096, 0, nullptr));
            ends.emplace_back(::CreateFileW(name.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr));
            const HANDLE h = ends.back().get();
            std::thread(
                [h]
                {
                    char b = 0;
                    DWORD got = 0;
                    static_cast<void>(::ReadFile(h, &b, 1, &got, nullptr));
                })
                .detach();
        }
        ::Sleep(300);
        const rews::UniqueHandle ready(
            ::OpenEventW(EVENT_MODIFY_STATE, FALSE, (L"Local\\" + SeedName(tag) + L"-ready").c_str()));
        if (ready)
        {
            static_cast<void>(::SetEvent(ready.get()));
        }
        ::Sleep(120000);
        ::TerminateProcess(::GetCurrentProcess(), 0);
        return 0;
    }

    // Walks the handles of another process whose reads are parked, then returns
    // from wmain the normal way. The shipped tool exits the same way, so a parked
    // worker must not keep the process alive (checked by the caller's timeout).
    int StuckOtherMode(DWORD tag)
    {
        const std::wstring name = SeedName(tag);
        const rews::UniqueHandle ready(::CreateEventW(nullptr, TRUE, FALSE, (L"Local\\" + name + L"-ready").c_str()));
        std::wstring cmd = QuoteArg(SelfPath()) + L" --pipes " + std::to_wstring(tag);
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        if (!ready || !::CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi))
        {
            return 20;
        }
        const rews::UniqueHandle proc(pi.hProcess);
        const rews::UniqueHandle thread(pi.hThread);
        if (::WaitForSingleObject(ready.get(), 15000) != WAIT_OBJECT_0)
        {
            ::TerminateProcess(proc.get(), 0);
            return 21;
        }
        const rews::ScanResult<pe::HandleRow> rows = pe::EnumHandles(pi.dwProcessId);
        std::printf("stuck-other: %zu rows, abandoned %d\n", rows.items.size(), pe::g_abandonedNameWorkers.load());
        std::fflush(stdout);
        const int fail = pe::g_abandonedNameWorkers.load() == pe::kMaxAbandonedPerWalk ? 0 : 22;
        // The pipe child stays alive with its reads parked while this process
        // exits. It ends itself after two minutes, or with the caller's job.
        return fail;
    }
}

int wmain(int argc, wchar_t** argv)
{
    if (argc > 2 && wcscmp(argv[1], L"--seed") == 0)
    {
        return SeedMode(static_cast<DWORD>(_wtoi(argv[2])));
    }
    if (argc > 1 && wcscmp(argv[1], L"--stuck") == 0)
    {
        return StuckMode();
    }
    if (argc > 2 && wcscmp(argv[1], L"--pipes") == 0)
    {
        return PipesMode(static_cast<DWORD>(_wtoi(argv[2])));
    }
    if (argc > 2 && wcscmp(argv[1], L"--stuck-other") == 0)
    {
        return StuckOtherMode(static_cast<DWORD>(_wtoi(argv[2])));
    }
    _Module.Init(nullptr, ::GetModuleHandleW(nullptr));
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_WIN95_CLASSES | ICC_BAR_CLASSES | ICC_LISTVIEW_CLASSES};
    CHECK(::InitCommonControlsEx(&icc) != FALSE);
    const DWORD tag = ::GetCurrentProcessId();

    if (argc > 1 && wcscmp(argv[1], L"--probe") == 0)
    {
        Child seed(tag, nullptr);
        pe::Engine eng;
        const std::vector<pe::ProcRow> rows = eng.Refresh();
        const int before = g_peHandleSnapshots.load();
        static_cast<void>(pe::FindHandlesAndDlls(Targets(rows), L"rews-pe-probe", std::stop_token{}));
        const int find = g_peHandleSnapshots.load() - before;
        const FrameCounts c = RunFrame(tag + 10, nullptr);
        std::printf("Find.HandleSnapshots=%d\nLowerPane.SnapshotsPerTick=%d\n", find, c.tickSnapshots);
        _Module.Term();
        return 0;
    }
    if (argc > 2 && wcscmp(argv[1], L"--capture") == 0)
    {
        static_cast<void>(RunFrame(tag, argv[2]));
        _Module.Term();
        return rews::test::Report("ProcessExplorerTests --capture");
    }

    TestFormatting();
    TestDefaults();
    TestSettings();
    TestDataAndFind(tag);
    TestActions(tag + 20);
    TestFrame(tag + 40);
    CHECK(rews::test::RunChild(QuoteArg(SelfPath()) + L" --stuck", 60000) == 0);
    // Workers parked on another process's handles must not keep a normal exit waiting.
    CHECK(rews::test::RunChild(QuoteArg(SelfPath()) + L" --stuck-other " + std::to_wstring(tag + 60), 30000) == 0);
    _Module.Term();
    return rews::test::Report("ProcessExplorerTests");
}
