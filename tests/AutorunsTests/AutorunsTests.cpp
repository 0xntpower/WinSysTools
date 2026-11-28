// AutorunsTests.cpp -- tests for the Autoruns recreation (G1).
//
// Read only on the real system: HKCU is redirected to a throwaway key for the
// settings, the seeded Run values and the App Paths cases, so no real autostart
// location, App Paths entry or Autoruns setting is touched. Planted files live
// in a temp folder.
//
//   resolve      quoted, unquoted with spaces, \SystemRoot, \??\, Windows
//                relative, bare names from System32, the Windows folder and App
//                Paths, and never from the current or this exe's folder (S-L33)
//   filters      the original's Hide Microsoft and Hide Windows rule, Publisher text (S-L32)
//   signatures   a catalog-signed system file, a copy, a tampered copy and this
//                unsigned exe, against WinVerifyTrust's own verdicts (2B.A-M2)
//   settings     defaults, round trip, a failed save (A-M1)
//   scan         seeded Run values found and resolved, categories in order,
//                Services and Drivers from one pass, a stop request (2B.A-L1, Q-M18)
//   frame        the scan runs on its worker and the list fills, Esc cancels a
//                scan, the result is handed over without a leak (Q-M17, Q-M18)
#include "Autoruns/MainFrame.h"
#include "Autoruns/Enumerators.h"
#include "Autoruns/Settings.h"
#include "Autoruns/Signature.h"
#include "common/ComInit.h"
#include "check.h"
#include "TempDir.h"

#include <sddl.h>

#include <cwctype>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

CAppModule _Module;

namespace
{
    std::wstring Lower(std::wstring s)
    {
        for (wchar_t& c : s)
        {
            c = static_cast<wchar_t>(std::towlower(c));
        }
        return s;
    }

    bool SamePath(const std::wstring& a, const std::wstring& b)
    {
        return _wcsicmp(a.c_str(), b.c_str()) == 0;
    }

    std::wstring WinDir()
    {
        wchar_t w[MAX_PATH]{};
        const UINT n = ::GetWindowsDirectoryW(w, MAX_PATH);
        return std::wstring(w, n);
    }

    std::wstring SysDir()
    {
        wchar_t w[MAX_PATH]{};
        const UINT n = ::GetSystemDirectoryW(w, MAX_PATH);
        return std::wstring(w, n);
    }

    // HKCU mapped to a throwaway key for the life of this object.
    struct HkcuRedirect
    {
        std::wstring path = L"Software\\rews-AutorunsTests-" + std::to_wstring(::GetCurrentProcessId());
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

    bool Touch(const std::filesystem::path& p)
    {
        std::ofstream f(p, std::ios::binary);
        f << "x";
        return f.good();
    }

    // ---- resolve ------------------------------------------------------------

    bool Exists(const std::wstring& p)
    {
        const DWORD a = ::GetFileAttributesW(p.c_str());
        return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
    }

    // Where "notepad.exe" resolves: the Windows folder copy when there is one,
    // since a relative name is first tried under the Windows folder (the
    // System32\drivers form), as before, then System32.
    std::wstring BareNotepad()
    {
        const std::wstring inWin = WinDir() + L"\\notepad.exe";
        return Exists(inWin) ? inWin : SysDir() + L"\\notepad.exe";
    }

    void TestResolve()
    {
        const std::wstring win = WinDir();
        const std::wstring sys = SysDir();
        const std::wstring notepad = sys + L"\\notepad.exe";
        const std::wstring bare = BareNotepad();
        CHECK(SamePath(ar::ResolveImage(notepad), notepad));
        CHECK(SamePath(ar::ResolveImage(L"\"" + notepad + L"\" /a b"), notepad));
        CHECK(SamePath(ar::ResolveImage(notepad + L" /a b"), notepad));
        CHECK(SamePath(ar::ResolveImage(L"%SystemRoot%\\System32\\notepad.exe -x"), notepad));
        CHECK(SamePath(ar::ResolveImage(L"\\SystemRoot\\System32\\notepad.exe"), notepad));
        CHECK(SamePath(ar::ResolveImage(L"\\??\\" + notepad), notepad));
        CHECK(SamePath(ar::ResolveImage(L"System32\\notepad.exe"), win + L"\\System32\\notepad.exe"));
        CHECK(SamePath(ar::ResolveImage(L"notepad.exe"), bare));
        CHECK(SamePath(ar::ResolveImage(L"notepad"), notepad));
        CHECK(SamePath(ar::ResolveImage(L"notepad.exe /p"), bare));
        CHECK(SamePath(ar::ResolveImage(L"regedit.exe"), win + L"\\regedit.exe"));
        CHECK(ar::ResolveImage(L"").empty());
        CHECK(ar::ResolveImage(L"  \"  ").empty());
        CHECK(ar::ResolveImage(L"rews-no-such-image.exe") == L"rews-no-such-image.exe");

        rews::test::TempDir dir;
        CHECK(dir.ok());
        // An unquoted path with spaces keeps its spaces and drops the arguments.
        const std::filesystem::path spaced = dir.path() / L"a b" / L"x y.exe";
        std::filesystem::create_directories(spaced.parent_path());
        CHECK(Touch(spaced));
        CHECK(SamePath(ar::ResolveImage(spaced.wstring() + L" -arg 1"), spaced.wstring()));

        // A bare name never resolves to a file planted in the current folder or
        // beside this exe, which SearchPathW(nullptr) used to search first (S-L33).
        const std::filesystem::path plant = dir.path() / L"rews-plant.exe";
        CHECK(Touch(plant));
        CHECK(Touch(dir.path() / L"notepad.exe"));
        wchar_t oldCwd[MAX_PATH]{};
        CHECK(::GetCurrentDirectoryW(MAX_PATH, oldCwd) != 0);
        CHECK(::SetCurrentDirectoryW(dir.path().c_str()) != FALSE);
        CHECK(ar::ResolveImage(L"rews-plant.exe") == L"rews-plant.exe");
        CHECK(ar::ResolveImage(L"rews-plant") == L"rews-plant");
        CHECK(SamePath(ar::ResolveImage(L"notepad.exe"), bare));
        CHECK(::SetCurrentDirectoryW(oldCwd) != FALSE);
        const std::filesystem::path besideExe =
            std::filesystem::path(rews::test::SelfPath()).parent_path() / L"rews-plant-exe-dir.exe";
        if (Touch(besideExe))
        {
            CHECK(ar::ResolveImage(L"rews-plant-exe-dir.exe") == L"rews-plant-exe-dir.exe");
            std::error_code ec;
            std::filesystem::remove(besideExe, ec);
        }

        // App Paths, per user first, read through the redirected HKCU.
        HkcuRedirect hkcu;
        CHECK(hkcu.ok);
        rews::RegKey ap;
        CHECK(ap.create(HKEY_CURRENT_USER, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\rews-app.exe"));
        CHECK(ap.setString(L"", L"\"" + spaced.wstring() + L"\""));
        ap.reset();
        CHECK(SamePath(ar::ResolveImage(L"rews-app.exe"), spaced.wstring()));
        CHECK(SamePath(ar::ResolveImage(L"rews-app --x"), spaced.wstring()));
    }

    // ---- filters ------------------------------------------------------------

    ar::AutorunEntry Entry(const std::wstring& path, ar::SigState sig, const std::wstring& signer,
                           const std::wstring& company)
    {
        ar::AutorunEntry e;
        e.imagePath = path;
        e.sig = sig;
        e.signer = signer;
        e.company = company;
        return e;
    }

    void TestFilters()
    {
        using ar::SigState;
        // The original's rule (Autoruns64.exe 0x1400588D0): verified, MICROSOFT in
        // the publisher name, and WINDOWS too for a Windows entry, any case.
        const ar::AutorunEntry sys =
            Entry(L"C:\\Windows\\System32\\svchost.exe", SigState::Verified, L"Microsoft Windows", L"Microsoft Corporation");
        CHECK(ar::IsMicrosoftEntry(sys) && ar::IsWindowsEntry(sys));
        const ar::AutorunEntry corp =
            Entry(L"C:\\Windows\\System32\\x.exe", SigState::Verified, L"Microsoft Corporation", L"");
        CHECK(ar::IsMicrosoftEntry(corp) && !ar::IsWindowsEntry(corp));
        const ar::AutorunEntry whql = Entry(L"C:\\Windows\\System32\\drivers\\v.sys", SigState::Verified,
                                            L"Microsoft Windows Hardware Compatibility Publisher", L"Vendor");
        CHECK(ar::IsMicrosoftEntry(whql) && ar::IsWindowsEntry(whql));
        CHECK(ar::IsWindowsEntry(Entry(L"D:\\x.exe", SigState::Verified, L"microsoft WINDOWS", L"")));
        // A script host or loader is never hidden, whoever signed it.
        for (const wchar_t* host : {L"C:\\Windows\\System32\\cmd.exe", L"C:\\Windows\\System32\\rundll32.exe",
                                    L"C:\\Windows\\System32\\WindowsPowerShell\\v1.0\\powershell.exe",
                                    L"C:\\Windows\\System32\\mshta.exe", L"C:\\Windows\\SysWOW64\\regsvr32.exe",
                                    L"C:\\Program Files\\PowerShell\\7\\pwsh.exe"})
        {
            const ar::AutorunEntry e = Entry(host, SigState::Verified, L"Microsoft Windows", L"");
            CHECK(!ar::IsMicrosoftEntry(e) && !ar::IsWindowsEntry(e));
        }
        CHECK(ar::IsMicrosoftEntry(Entry(L"C:\\Windows\\System32\\cmdkey.exe", SigState::Verified, L"Microsoft Windows", L"")));
        // Nothing counts before verification, an unverified Microsoft company does
        // not count, and a verified signer wins over the company.
        CHECK(!ar::IsMicrosoftEntry(Entry(L"C:\\x.exe", SigState::Unknown, L"", L"Microsoft Corporation")));
        CHECK(!ar::IsMicrosoftEntry(Entry(L"C:\\x.exe", SigState::NotVerified, L"", L"Microsoft Corporation")));
        CHECK(!ar::IsMicrosoftEntry(Entry(L"C:\\x.exe", SigState::Verified, L"Contoso Ltd", L"Microsoft Corporation")));
        CHECK(ar::IsMicrosoftEntry(Entry(L"C:\\x.exe", SigState::Verified, L"", L"Microsoft Corporation")));

        CHECK(sys.Publisher() == L"(Verified) Microsoft Windows");
        CHECK(Entry(L"x", SigState::Verified, L"", L"Co").Publisher() == L"(Verified) Co");
        CHECK(Entry(L"x", SigState::NotVerified, L"", L"Co").Publisher() == L"(Not Verified) Co");
        CHECK(Entry(L"x", SigState::Unknown, L"", L"Co").Publisher() == L"Co");
    }

    // ---- signatures -----------------------------------------------------------

    void TestSignatures()
    {
        ar::sig::Verifier v;
        const std::wstring notepad = SysDir() + L"\\notepad.exe";
        const ar::sig::Info np = v.Query(notepad);
        CHECK(np.state == ar::SigState::Verified);
        CHECK(np.signer == L"Microsoft Windows");
        CHECK(!np.description.empty() && np.company == L"Microsoft Corporation");

        rews::test::TempDir dir;
        const std::filesystem::path copy = dir.path() / L"np-copy.exe";
        std::error_code ec;
        CHECK(std::filesystem::copy_file(notepad, copy, ec));
        // The catalog vouches for the hash, so a byte-identical copy still verifies.
        CHECK(v.Query(copy.wstring()).state == ar::SigState::Verified);
        // One changed byte in the code breaks it.
        std::vector<unsigned char> bytes = rews::test::ReadAll(copy);
        CHECK(bytes.size() > 0x2000);
        if (bytes.size() > 0x2000)
        {
            bytes[0x1800] ^= 0xFF;
            const std::filesystem::path bad = dir.path() / L"np-tampered.exe";
            CHECK(rews::test::WriteAll(bad, bytes));
            const ar::sig::Info t = v.Query(bad.wstring());
            CHECK(t.state == ar::SigState::NotVerified && t.signer.empty());
        }
        // This test exe carries no signature.
        CHECK(v.Query(rews::test::SelfPath()).state == ar::SigState::NotVerified);
        CHECK(v.Query(L"").state == ar::SigState::NotVerified);
        CHECK(v.Query(dir.path() / L"missing.exe").state == ar::SigState::NotVerified);
        // The one-off form agrees with the worker form.
        CHECK(ar::sig::Query(notepad).signer == np.signer);
    }

    // ---- settings -------------------------------------------------------------

    void TestSettings()
    {
        HkcuRedirect hkcu;
        CHECK(hkcu.ok);
        const ar::Settings d = ar::LoadSettings();
        CHECK(!d.hideWindows && !d.hideMicrosoft && !d.hideEmpty && !d.alwaysOnTop && !d.placement);
        ar::Settings s;
        s.hideWindows = true;
        s.hideEmpty = true;
        WINDOWPLACEMENT wp{};
        wp.length = sizeof(wp);
        wp.showCmd = SW_SHOWNORMAL;
        wp.rcNormalPosition = {1, 2, 1001, 622};
        s.placement = wp;
        CHECK(ar::SaveSettings(s));
        const ar::Settings back = ar::LoadSettings();
        CHECK(back.hideWindows && !back.hideMicrosoft && back.hideEmpty && !back.alwaysOnTop);
        CHECK(back.placement && back.placement->rcNormalPosition.right == 1001);
        rews::RegKey k;
        CHECK(k.open(HKEY_CURRENT_USER, ar::kSettingsKey, KEY_SET_VALUE));
        const BYTE one = 1;
        CHECK(k.setBinary(L"HideMicrosoftEntries", &one, 1)); // any value of up to four bytes counts
        k.reset();
        CHECK(ar::LoadSettings().hideMicrosoft);

        PSECURITY_DESCRIPTOR sd = nullptr;
        CHECK(::ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:(D;;KW;;;WD)(A;;KA;;;WD)", SDDL_REVISION_1, &sd,
                                                                    nullptr) != FALSE);
        HKEY raw = nullptr;
        if (::RegOpenKeyExW(HKEY_CURRENT_USER, ar::kSettingsKey, 0, WRITE_DAC, &raw) == ERROR_SUCCESS)
        {
            CHECK(::RegSetKeySecurity(raw, DACL_SECURITY_INFORMATION, sd) == ERROR_SUCCESS);
            ::RegCloseKey(raw);
        }
        ::LocalFree(sd);
        CHECK(!ar::SaveSettings(s));
        if (::RegOpenKeyExW(HKEY_CURRENT_USER, ar::kSettingsKey, 0, WRITE_DAC, &raw) == ERROR_SUCCESS)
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
        CHECK(ar::SetRegeditLastKey(L"Computer\\HKEY_CURRENT_USER\\Software"));
    }

    // ---- scan -----------------------------------------------------------------

    void TestScan()
    {
        HkcuRedirect hkcu;
        CHECK(hkcu.ok);
        rews::RegKey run;
        CHECK(run.create(HKEY_CURRENT_USER, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Run"));
        CHECK(run.setString(L"rews-seed", L"notepad.exe /a"));
        CHECK(run.setString(L"rews-empty", L""));
        CHECK(run.setDword(L"rews-dword", 7));
        run.reset();

        std::vector<ar::Category> seen;
        const rews::ScanResult<ar::Location> r =
            ar::EnumerateAll({}, [&seen](ar::Category c) { seen.push_back(c); });
        const std::vector<ar::Category> order{ar::Category::Logon, ar::Category::Services, ar::Category::Drivers,
                                              ar::Category::ScheduledTasks, ar::Category::Winlogon};
        CHECK(seen == order);
        const ar::Location* hkcuRun = nullptr;
        const ar::Location* services = nullptr;
        const ar::Location* drivers = nullptr;
        int servicesIndex = -1;
        int driversIndex = -1;
        for (size_t i = 0; i < r.items.size(); ++i)
        {
            const ar::Location& l = r.items[i];
            hkcuRun = l.label == L"HKCU\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Run" ? &l : hkcuRun;
            if (l.category == ar::Category::Services)
            {
                services = &l;
                servicesIndex = static_cast<int>(i);
            }
            if (l.category == ar::Category::Drivers)
            {
                drivers = &l;
                driversIndex = static_cast<int>(i);
            }
        }
        CHECK(hkcuRun && hkcuRun->entries.size() == 1);
        if (hkcuRun && hkcuRun->entries.size() == 1)
        {
            const ar::AutorunEntry& e = hkcuRun->entries[0];
            CHECK(e.name == L"rews-seed" && e.launchString == L"notepad.exe /a" && e.enabled);
            CHECK(SamePath(e.imagePath, BareNotepad()));
        }
        // Services and Drivers come from one pass and keep their old order.
        CHECK(services && drivers && driversIndex == servicesIndex + 1);
        CHECK(services && services->entries.size() > 5 && drivers && drivers->entries.size() > 5);
        if (services)
        {
            bool sorted = true;
            for (size_t i = 1; i < services->entries.size(); ++i)
            {
                sorted = sorted && _wcsicmp(services->entries[i - 1].name.c_str(), services->entries[i].name.c_str()) <= 0;
            }
            CHECK(sorted);
        }
        bool tasks = false;
        for (const ar::Location& l : r.items)
        {
            tasks = tasks || (l.category == ar::Category::ScheduledTasks && !l.entries.empty());
        }
        CHECK(tasks);
        if (!r.ok())
        {
            NOTE("scan reported %ls", r.Describe().c_str());
        }

        // A stop requested before the scan returns nothing.
        std::stop_source stop;
        stop.request_stop();
        std::vector<ar::Category> none;
        const rews::ScanResult<ar::Location> stopped =
            ar::EnumerateAll(stop.get_token(), [&none](ar::Category c) { none.push_back(c); });
        CHECK(stopped.items.empty());
        CHECK(none.empty());
    }

    // ---- frame ----------------------------------------------------------------

    void Pump(DWORD ms, const std::function<bool()>& done)
    {
        const ULONGLONG until = ::GetTickCount64() + ms;
        MSG msg{};
        while (::GetTickCount64() < until && !done())
        {
            while (::PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
            {
                ::TranslateMessage(&msg);
                ::DispatchMessageW(&msg);
            }
            ::Sleep(10);
        }
    }

    void TestFrame()
    {
        HkcuRedirect hkcu; // the frame's settings land in a throwaway key
        CHECK(hkcu.ok);
        CMainFrame frame;
        CHECK(frame.CreateEx() != nullptr);
        if (!frame.IsWindow())
        {
            return;
        }
        // OnCreate started the scan on its worker. The list fills when it hands back.
        CHECK(frame.m_scanning);
        Pump(60000, [&frame] { return !frame.m_scanning; });
        CHECK(!frame.m_scanning);
        CHECK(!frame.m_locations.empty());
        CHECK(frame.m_list.GetItemCount() > 0);
        CHECK(frame.m_verify.joinable());

        // Esc cancels the next scan. The partial result is handed back the same way.
        frame.Scan();
        MSG esc{};
        esc.hwnd = frame.m_hWnd;
        esc.message = WM_KEYDOWN;
        esc.wParam = VK_ESCAPE;
        CHECK(frame.PreTranslateMessage(&esc) == TRUE);
        Pump(60000, [&frame] { return !frame.m_scanning; });
        CHECK(!frame.m_scanning);

        // A refresh while the verify worker runs stops it first and drops its result.
        frame.Scan();
        frame.DestroyWindow(); // OnDestroy stops both workers and drains their messages
        CHECK(!frame.m_scan.joinable() && !frame.m_verify.joinable());
        rews::RegKey k;
        CHECK(k.open(HKEY_CURRENT_USER, ar::kSettingsKey, KEY_QUERY_VALUE));
        const std::optional<std::vector<BYTE>> wp = k.queryBinary(L"WindowPlacement");
        CHECK(wp && wp->size() == sizeof(WINDOWPLACEMENT));
    }
}

int wmain()
{
    _Module.Init(nullptr, ::GetModuleHandleW(nullptr));
    const rews::ComInit com(COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_WIN95_CLASSES | ICC_BAR_CLASSES | ICC_LISTVIEW_CLASSES | ICC_TAB_CLASSES};
    CHECK(::InitCommonControlsEx(&icc) != FALSE);
    TestResolve();
    TestFilters();
    TestSignatures();
    TestSettings();
    TestScan();
    TestFrame();
    _Module.Term();
    return rews::test::Report("AutorunsTests");
}
