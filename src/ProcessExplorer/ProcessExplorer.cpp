// ProcessExplorer.cpp -- entry point, EULA gate and GUI bootstrap for the
// Process Explorer recreation, a source-accurate live process viewer (x64).
//
// The command line carries -accepteula (both -accepteula and /accepteula
// spellings), which records acceptance without prompting. Acceptance is stored
// under HKCU\Software\Sysinternals\Process Explorer, value EulaAccepted
// (REG_DWORD 1), exactly as the original does. The main window is created at
// CW_USEDEFAULT as the original's is, then placed by the saved WindowPlacement
// or, on first run, by the original's 800 by 600 default (Settings.h).
#include <atlbase.h>
#include <atlapp.h>
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <string>
#include <vector>
#include "resource.h"
#include "MainFrame.h"
#include "../common/Eula.h"

CAppModule _Module;

namespace
{
    // The gate the original runs: HKLM and HKCU Software\Sysinternals, then the
    // per-tool key, a nonzero value of any type, the 64-bit view, acceptance
    // written on every accepted run, and a Yes/No box (A-M3).
    const rews::eula::Descriptor kEula{
        L"Software\\Sysinternals\\Process Explorer",
        L"Process Explorer License Agreement",
        L"Process Explorer shows the processes running on your system, the DLLs "
        L"and handles they have open, and detailed per-process information.\r\n\r\n"
        L"This is an independent source-accurate recreation of the Sysinternals "
        L"Process Explorer utility. The Sysinternals Software License Terms apply "
        L"to the original.\r\n\r\nYou can also use the /accepteula command-line "
        L"switch to accept the license.\r\n\r\nDo you accept the license terms?",
        rews::eula::Checks::SuiteAndApp,
        KEY_WOW64_64KEY,
        false,
        rews::eula::Record::Always,
        rews::eula::Prompt::MessageBox,
    };

    std::vector<std::wstring> Args()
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

    bool HasFlag(const std::vector<std::wstring>& a, const wchar_t* flag)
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

    int RunGui(int nCmdShow)
    {
        CMessageLoop loop;
        _Module.AddMessageLoop(&loop);

        CMainFrame frame;
        // The original creates its main window with CW_USEDEFAULT and then
        // applies a placement, saved or default, so the same happens here.
        if (frame.CreateEx() == nullptr)
        {
            return 0;
        }
        frame.ShowWindow(frame.m_havePlacement ? frame.m_placement.showCmd : nCmdShow);
        frame.UpdateWindow();

        const int ret = loop.Run();
        _Module.RemoveMessageLoop();
        return ret;
    }
} // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, LPWSTR, int nCmdShow)
{
    const std::vector<std::wstring> a = Args();
    const bool acceptFlag = HasFlag(a, L"-accepteula") || HasFlag(a, L"/accepteula");

    if (!rews::eula::EnsureAccepted(kEula, nullptr, acceptFlag))
    {
        return 0;
    }

    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_WIN95_CLASSES | ICC_COOL_CLASSES | ICC_BAR_CLASSES |
                                              ICC_LISTVIEW_CLASSES | ICC_TREEVIEW_CLASSES | ICC_LINK_CLASS};
    PinToLightMode();
    if (!::InitCommonControlsEx(&icc))
    {
        ::MessageBoxW(nullptr, L"Error: Cannot load the common control classes.", L"Process Explorer", MB_ICONERROR);
        return 1;
    }

    _Module.Init(nullptr, hInstance);
    const int ret = RunGui(nCmdShow);
    _Module.Term();
    return ret;
}
