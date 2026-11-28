// Autologon.cpp -- entry point and command-line handling for the Autologon
// recreation (a source-accurate x64 recreation of Sysinternals Autologon).
//
// Modes, recovered from WinMain and sub_140002300 / sub_140001DB0:
//   no arguments                       -- show the configuration dialog
//   <username> <domain> <password>     -- enable autologon silently, no UI
//   anything else                      -- usage message box
//   -accepteula / /accepteula          -- accept the EULA, then continue
//
// SECURITY: the command-line enable mode and the dialog's Enable button both write
// a real autologon when given real credentials. Nothing here enables autologon on
// its own, and no credential is ever synthesized.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <atlbase.h>
#include <atlapp.h>
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>

#include <string>
#include <vector>

#include "resource.h"
#include "AutoLogon.h"
#include "MainDlg.h"
#include "../common/UiUtil.h"
#include "../common/Eula.h"
#include "../common/UniqueHandle.h"
#include "../common/Wipe.h"

CAppModule _Module;

namespace
{
    // The original's gate (sub_140001500, sub_140001DB0): HKLM and HKCU
    // Software\Sysinternals, then the per-tool key opened with KEY_WOW64_64KEY,
    // any nonzero value counts, and the per-tool flag is written on every
    // accepted run.
    constexpr rews::eula::Descriptor kEula{
        L"Software\\Sysinternals\\Autologon",
        L"Autologon License Agreement",
        L"This utility is governed by the Sysinternals Software License Terms.\n\n"
        L"You can also use the -accepteula command-line switch to accept the license.\n\n"
        L"Do you accept the license terms?",
        rews::eula::Checks::SuiteAndApp,
        KEY_WOW64_64KEY,
        false,
        rews::eula::Record::Always,
        rews::eula::Prompt::MessageBox,
    };

    // The arguments without the -accepteula and /accepteula tokens, with every
    // copy of the command line this process makes wiped when it is done with
    // them, since the third one is a password (S-M22). The tokens are skipped while
    // copying, so no password string is ever moved and left behind. The command
    // line itself stays readable to the system, as for any process.
    class Args
    {
      public:
        Args()
        {
            int n = 0;
            LPWSTR* a = ::CommandLineToArgvW(::GetCommandLineW(), &n);
            if (a == nullptr)
            {
                return;
            }
            const rews::UniqueLocal block(a);
            v_.reserve(static_cast<size_t>(n));
            for (int i = 1; i < n; ++i)
            {
                if (_wcsicmp(a[i], L"/accepteula") == 0 || _wcsicmp(a[i], L"-accepteula") == 0)
                {
                    acceptSwitch_ = true;
                    continue;
                }
                v_.emplace_back(a[i]);
            }
            ::SecureZeroMemory(a, ::LocalSize(a));
        }
        ~Args()
        {
            for (std::wstring& s : v_)
            {
                rews::SecureWipe(s);
            }
        }
        Args(const Args&) = delete;
        Args& operator=(const Args&) = delete;

        [[nodiscard]] const std::vector<std::wstring>& get() const noexcept
        {
            return v_;
        }

        [[nodiscard]] bool acceptSwitch() const noexcept
        {
            return acceptSwitch_;
        }

      private:
        std::vector<std::wstring> v_;
        bool acceptSwitch_ = false;
    };
}

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, LPWSTR, int)
{
    const Args argv;
    const std::vector<std::wstring>& args = argv.get();
    if (!rews::eula::EnsureAccepted(kEula, nullptr, argv.acceptSwitch()))
    {
        return 1;
    }

    PinToLightMode();
    INITCOMMONCONTROLSEX icc{ sizeof(icc), ICC_STANDARD_CLASSES };
    if (!::InitCommonControlsEx(&icc))
    {
        ::MessageBoxW(nullptr, L"Error: Cannot load the common control classes.", L"Autologon", MB_ICONERROR);
        return 1;
    }

    if (FAILED(_Module.Init(nullptr, hInstance)))
    {
        return 1;
    }

    int ret = 0;
    if (args.empty())
    {
        CMainDialog dlg;
        dlg.DoModal();
    }
    else if (args.size() == 3)
    {
        // No dialog can warn here, so a failed LSA store is refused rather than
        // falling back to a plaintext password (S-M17). Exit codes as the original.
        ret = autologon::ExitCode(autologon::Enable(args[0].c_str(), args[1].c_str(), args[2].c_str(), false));
    }
    else
    {
        ::MessageBoxW(nullptr, L"Usage: autologon <username> <domain> <password>", L"Autologon", MB_ICONERROR);
        ret = -1;
    }

    _Module.Term();
    return ret;
}
