// WinObj.cpp -- entry point, EULA gate and GUI bootstrap for the WinObj
// recreation (a source-accurate Object Manager namespace browser, x64).
//
// The command line carries only -accepteula (both -accepteula and /accepteula
// spellings), which records acceptance without prompting. Acceptance is stored
// under HKCU\Software\Sysinternals\WinObj, value EulaAccepted (REG_DWORD 1),
// exactly as the original does. The original's gate (sub_1400032D0 and
// sub_140002A30) reads HKLM\Software\Sysinternals, HKCU\Software\Sysinternals
// and then the per-app key, and writes the per-app flag on every accepted run.
#include <atlbase.h>
#include <atlapp.h>
#include <windows.h>
#include <commctrl.h>
#include <objbase.h>
#include <shellapi.h>
#include <string>
#include <vector>
#include "resource.h"
#include "NtObjMgr.h"
#include "MainFrame.h"
#include "../common/ComInit.h"
#include "../common/Eula.h"

CAppModule _Module;

namespace
{
    constexpr rews::eula::Descriptor kEula{
        L"Software\\Sysinternals\\WinObj",
        L"WinObj License Agreement",
        L"WinObj license terms.\r\n\r\n"
        L"This is an independent, source-accurate recreation of the Sysinternals "
        L"WinObj utility. It browses the Windows Object Manager namespace.\r\n\r\n"
        L"You can also use the /accepteula command-line switch to accept the terms.\r\n\r\n"
        L"Do you accept the license terms?",
        rews::eula::Checks::SuiteAndApp,
        KEY_WOW64_64KEY,
        false,
        rews::eula::Record::Always,
        rews::eula::Prompt::MessageBox,
    };

    std::vector<std::wstring> args()
    {
        std::vector<std::wstring> v;
        int n = 0;
        if (LPWSTR* a = ::CommandLineToArgvW(::GetCommandLineW(), &n))
        {
            for (int i = 1; i < n; ++i)
            {
                v.emplace_back(a[i]);
            }
            ::LocalFree(a);
        }
        return v;
    }

    bool hasFlag(const std::vector<std::wstring>& a, const wchar_t* flag)
    {
        for (const std::wstring& s : a)
        {
            if (_wcsicmp(s.c_str(), flag) == 0)
            {
                return true;
            }
        }
        return false;
    }

    int runGui(int nCmdShow)
    {
        CMessageLoop loop;
        _Module.AddMessageLoop(&loop);

        CMainFrame frame;
        // The original frame is created with the MFC default rectangle, so the
        // first-launch window cascades. Saved placement overrides on later runs.
        if (frame.CreateEx(nullptr) == nullptr)
        {
            return 0;
        }
        frame.ShowWindow(frame.m_havePlacement ? frame.m_placement.showCmd : nCmdShow);
        frame.UpdateWindow();

        int ret = loop.Run();
        _Module.RemoveMessageLoop();
        return ret;
    }
} // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, LPWSTR, int nCmdShow)
{
    const auto a = args();
    const bool acceptFlag = hasFlag(a, L"-accepteula") || hasFlag(a, L"/accepteula");

    if (!rews::eula::EnsureAccepted(kEula, nullptr, acceptFlag))
    {
        return 0;
    }

    // Only the ACLUI Security page uses COM. A failed init leaves it without
    // that page, as when the object cannot be opened, so the run goes ahead.
    const rews::ComInit com(COINIT_APARTMENTTHREADED);

    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_WIN95_CLASSES | ICC_COOL_CLASSES | ICC_BAR_CLASSES |
                                              ICC_LISTVIEW_CLASSES | ICC_TREEVIEW_CLASSES | ICC_LINK_CLASS};
    PinToLightMode();
    if (!::InitCommonControlsEx(&icc))
    {
        ::MessageBoxW(nullptr, L"Error: Cannot load the common control classes.", L"WinObj", MB_ICONERROR);
        return 1;
    }

    if (FAILED(_Module.Init(nullptr, hInstance)))
    {
        return 1;
    }
    const int ret = runGui(nCmdShow);
    _Module.Term();
    return ret;
}
