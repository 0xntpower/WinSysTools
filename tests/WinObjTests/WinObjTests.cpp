// WinObjTests -- the WinObj namespace walker and settings file.
//
// NtObjMgr.cpp is compiled unchanged. The answers come from outside it: the
// Object Manager itself (a named event this test creates and owns, the fixed
// top-level directories, the DosDevices link), and the settings text the
// original Winobj64.exe 3.14 wrote on a default run, byte for byte.
#include <windows.h>

#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#include "check.h"
#include "TempDir.h"
#include "WinObj/NtObjMgr.h"
#include "WinObj/Settings.h"

namespace
{
    const nt::ObjEntry* Find(const std::vector<nt::ObjEntry>& v, std::wstring_view name)
    {
        for (const nt::ObjEntry& e : v)
        {
            if (e.name == name)
            {
                return &e;
            }
        }
        return nullptr;
    }

    std::string Narrow(const std::vector<unsigned char>& bytes)
    {
        return std::string(bytes.begin(), bytes.end());
    }

    // What the original wrote to %LOCALAPPDATA%\Sysinternals\WinObj.ini on a run
    // with default settings and a normal window at 234,234 to 2154,1257.
    std::string OriginalDefaultIni()
    {
        return "[General]\r\n"
               "AlwaysOnTop=0\r\n"
               "UpdateInterval=2000\r\n"
               "Font=" +
               std::string(186, '0') +
               "\r\n"
               "WindowPlacement=2C0000000000000001000000FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFEA000000EA0000006A080000E904000050\r\n"
               "Theme=\r\n";
    }

    WINDOWPLACEMENT OriginalPlacement()
    {
        WINDOWPLACEMENT wp{};
        wp.length = sizeof(wp);
        wp.flags = 0;
        wp.showCmd = SW_SHOWNORMAL;
        wp.ptMinPosition = {-1, -1};
        wp.ptMaxPosition = {-1, -1};
        wp.rcNormalPosition = {234, 234, 2154, 1257};
        return wp;
    }

    void TestNamespace()
    {
        const rews::ScanResult<nt::ObjEntry> root = nt::EnumerateDirectory(L"\\", true);
        CHECK(root.ok());
        CHECK(root.Describe().empty());
        const nt::ObjEntry* bno = Find(root.items, L"BaseNamedObjects");
        CHECK(bno != nullptr && bno->isDirectory && bno->type == L"Directory");
        const nt::ObjEntry* dos = Find(root.items, L"DosDevices");
        CHECK(dos != nullptr && dos->type == L"SymbolicLink" && dos->symlink == L"\\??");
        CHECK(nt::HasSubdirectory(L"\\"));
        CHECK(!nt::HasSubdirectory(L"\\KnownDlls"));

        // Without resolution the link column stays empty.
        const rews::ScanResult<nt::ObjEntry> plain = nt::EnumerateDirectory(L"\\", false);
        const nt::ObjEntry* dos2 = Find(plain.items, L"DosDevices");
        CHECK(dos2 != nullptr && dos2->symlink.empty());

        // A named event this test owns shows in its session's directory as an Event,
        // and its Details count the handle held here.
        DWORD session = 0;
        CHECK(::ProcessIdToSessionId(::GetCurrentProcessId(), &session));
        const std::wstring name = L"rewsWinObjTests" + std::to_wstring(::GetCurrentProcessId());
        const HANDLE ev = ::CreateEventW(nullptr, TRUE, FALSE, (L"Local\\" + name).c_str());
        CHECK(ev != nullptr);
        const std::wstring dir =
            session == 0 ? std::wstring(L"\\BaseNamedObjects")
                         : L"\\Sessions\\" + std::to_wstring(session) + L"\\BaseNamedObjects";
        const rews::ScanResult<nt::ObjEntry> bnoList = nt::EnumerateDirectory(dir, true);
        CHECK(bnoList.ok());
        const nt::ObjEntry* mine = Find(bnoList.items, name);
        CHECK(mine != nullptr && mine->type == L"Event" && !mine->isDirectory);
        const nt::ObjDetails det = nt::QueryDetails(dir + L"\\" + name, L"Event");
        CHECK(det.haveBasic && det.handleCount >= 1 && !det.isSymlink);

        // The security descriptor of an object this test owns reads back valid.
        const HANDLE h = nt::OpenForQuery(dir + L"\\" + name, L"Event", READ_CONTROL);
        CHECK(h != nullptr);
        {
            const rews::UniqueLocal sd = nt::QuerySecurity(h, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION);
            CHECK(sd && ::IsValidSecurityDescriptor(static_cast<PSECURITY_DESCRIPTOR>(sd.get())));
        }
        CHECK(!nt::QuerySecurity(nullptr, DACL_SECURITY_INFORMATION));
        if (h != nullptr)
        {
            ::CloseHandle(h);
        }
        if (ev != nullptr)
        {
            ::CloseHandle(ev);
        }

        // Symbolic link details resolve the target.
        const nt::ObjDetails link = nt::QueryDetails(L"\\DosDevices", L"SymbolicLink");
        CHECK(link.isSymlink && link.symlinkTarget == L"\\??");

        // Equality drives the refresh skip (W-L1).
        nt::ObjEntry a{L"x", L"Event", L"", false};
        nt::ObjEntry b = a;
        CHECK(a == b);
        b.symlink = L"\\y";
        CHECK(!(a == b));
    }

    void TestFailures()
    {
        // A directory that is not there reports the failing call (A-M5).
        const rews::ScanResult<nt::ObjEntry> missing = nt::EnumerateDirectory(L"\\rewsNoSuchDirectory", true);
        CHECK(!missing.ok());
        CHECK(missing.items.empty());
        CHECK(missing.where == L"NtOpenDirectoryObject");
        CHECK(missing.error == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND));
        CHECK(missing.Describe().rfind(L"NtOpenDirectoryObject: ", 0) == 0);

        // A path whose byte length does not fit the USHORT count is refused before
        // any call (S-L28). One character less still reaches the open.
        const std::wstring tooLong = L"\\" + std::wstring(nt::kMaxPathChars, L'a');
        const std::wstring longest = L"\\" + std::wstring(nt::kMaxPathChars - 1, L'a');
        CHECK(tooLong.size() == nt::kMaxPathChars + 1);
        const rews::ScanResult<nt::ObjEntry> over = nt::EnumerateDirectory(tooLong, true);
        CHECK(!over.ok() && over.error == HRESULT_FROM_WIN32(ERROR_FILENAME_EXCED_RANGE));
        const rews::ScanResult<nt::ObjEntry> edge = nt::EnumerateDirectory(longest, true);
        CHECK(!edge.ok() && edge.items.empty());
        std::wstring target = L"unchanged";
        CHECK(!nt::ResolveSymlink(tooLong, target));
        CHECK(target == L"unchanged");
        CHECK(nt::OpenForQuery(tooLong, L"Directory", READ_CONTROL) == nullptr);
        // Before the fix a 65,537-character path wrapped to a one-character name
        // and opened the root. It must not list the root now.
        const std::wstring wraps = L"\\" + std::wstring(32768, L'a');
        CHECK(nt::EnumerateDirectory(wraps, false).items.empty());
        CHECK(!nt::QueryDetails(tooLong, L"Directory").haveBasic);
    }

    void TestSettings()
    {
        const rews::test::TempDir tmp;
        CHECK(tmp.ok());

        // A save of the defaults is byte-identical to the original's file.
        winobj::Settings s;
        s.havePlacement = true;
        s.placement = OriginalPlacement();
        const std::wstring ini = (tmp.path() / L"WinObj.ini").wstring();
        CHECK(winobj::SaveSettings(ini, s));
        CHECK(Narrow(rews::test::ReadAll(ini)) == OriginalDefaultIni());

        // The original's file loads into the same values.
        const std::filesystem::path orig = tmp.Write(L"orig.ini", OriginalDefaultIni());
        CHECK(!orig.empty());
        winobj::Settings r;
        r.alwaysOnTop = true;
        r.intervalMs = 1;
        CHECK(winobj::LoadSettings(orig.wstring(), r));
        CHECK(!r.alwaysOnTop);
        CHECK(r.intervalMs == 2000);
        CHECK(!winobj::HasFont(r.font));
        CHECK(r.havePlacement);
        const WINDOWPLACEMENT want = OriginalPlacement();
        CHECK(std::memcmp(&r.placement, &want, sizeof(want)) == 0);
        CHECK(r.theme.empty());

        // A missing file leaves every default in place.
        winobj::Settings d;
        CHECK(!winobj::LoadSettings((tmp.path() / L"none.ini").wstring(), d));
        CHECK(d.intervalMs == winobj::kDefaultIntervalMs && !d.havePlacement && d.theme.empty());
        CHECK(!winobj::LoadSettings(L"", d));
        CHECK(!winobj::SaveSettings(L"", d));

        // A chosen font, a theme set in the original and a changed interval round trip.
        winobj::Settings w;
        w.alwaysOnTop = true;
        w.intervalMs = 10000;
        w.font.lfHeight = -12;
        wcscpy_s(w.font.lfFaceName, L"Consolas");
        w.theme = L"Dark";
        const std::wstring ini2 = (tmp.path() / L"two.ini").wstring();
        CHECK(winobj::SaveSettings(ini2, w));
        winobj::Settings w2;
        CHECK(winobj::LoadSettings(ini2, w2));
        CHECK(w2.alwaysOnTop && w2.intervalMs == 10000 && winobj::HasFont(w2.font));
        CHECK(std::wstring(w2.font.lfFaceName) == L"Consolas" && w2.font.lfHeight == -12);
        CHECK(w2.theme == L"Dark");
        CHECK(!w2.havePlacement);

        // Hostile values: a placement with a wrong checksum, a placement whose length
        // field is wrong under a right checksum, an unterminated face name and an
        // oversized theme.
        WINDOWPLACEMENT bad = OriginalPlacement();
        bad.length = 0;
        const std::wstring ini3 = (tmp.path() / L"three.ini").wstring();
        CHECK(::WritePrivateProfileStructW(winobj::kSection, L"WindowPlacement", &bad, sizeof(bad), ini3.c_str()));
        LOGFONTW lf{};
        lf.lfHeight = 9;
        for (wchar_t& c : lf.lfFaceName)
        {
            c = L'Z';
        }
        CHECK(::WritePrivateProfileStructW(winobj::kSection, L"Font", &lf, sizeof(lf), ini3.c_str()));
        const std::wstring huge(5000, L'T');
        CHECK(::WritePrivateProfileStringW(winobj::kSection, L"Theme", huge.c_str(), ini3.c_str()));
        winobj::Settings h;
        CHECK(winobj::LoadSettings(ini3, h));
        CHECK(!h.havePlacement);
        CHECK(h.font.lfFaceName[LF_FACESIZE - 1] == L'\0' && std::wstring(h.font.lfFaceName).size() == LF_FACESIZE - 1);
        CHECK(h.theme.size() < winobj::kThemeChars);

        const std::string text = OriginalDefaultIni();
        std::string corrupt = text;
        const size_t at = corrupt.find("50\r\nTheme");
        CHECK(at != std::string::npos);
        corrupt[at] = '4'; // checksum 0x50 becomes 0x40
        const std::filesystem::path c = tmp.Write(L"corrupt.ini", corrupt);
        winobj::Settings cs;
        CHECK(winobj::LoadSettings(c.wstring(), cs));
        CHECK(!cs.havePlacement);
    }
}

int main()
{
    TestNamespace();
    TestFailures();
    TestSettings();
    return rews::test::Report("WinObjTests");
}
