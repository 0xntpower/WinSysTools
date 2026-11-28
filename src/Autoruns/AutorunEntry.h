// AutorunEntry.h -- the data model for the Autoruns recreation.
//
// Autoruns groups autostart items under the location that configures them (a
// registry key or a folder). A Location carries the display label, the key path
// used by Jump to Entry, the location timestamp, the owning tab category and the
// entries found there. An AutorunEntry is one configured item: its on-disk image,
// the version-info description and company, the signature verdict and signer, and
// the enabled state (the checkbox). The Publisher string is formatted from the
// verdict as the original does, (Verified) signer or (Not verified) company.
#pragma once

#include <string>
#include <vector>
#include <cstdint>
#include <cwchar>
#include <cwctype>

namespace ar
{
    // The provider categories this recreation enumerates. The out-of-scope
    // categories (Explorer through Office) exist so their tabs render for
    // fidelity, with an empty body.
    enum class Category
    {
        Logon = 0,
        Services,
        Drivers,
        ScheduledTasks,
        Winlogon,
        // --- out of scope, tab shown empty ---
        Explorer,
        InternetExplorer,
        Codecs,
        BootExecute,
        ImageHijacks,
        AppInit,
        KnownDlls,
        Winsock,
        PrintMonitors,
        LsaProviders,
        NetworkProviders,
        Wmi,
        Office,
        Count
    };

    enum class SigState
    {
        Unknown = 0, // not verified yet
        Verified,    // WinVerifyTrust returned trusted
        NotVerified  // no valid Authenticode signature
    };

    struct AutorunEntry
    {
        std::wstring name;         // Autorun Entry (value name, task name, file name)
        std::wstring description;  // version-info FileDescription
        std::wstring company;      // version-info CompanyName
        std::wstring signer;       // Authenticode subject when verified
        std::wstring version;      // version-info FileVersion
        std::wstring imagePath;    // resolved full path to the image on disk
        std::wstring launchString; // the raw configured command line
        std::wstring timestamp;    // entry location time, formatted
        bool enabled = true;       // the row checkbox state
        SigState sig = SigState::Unknown;

        // The Publisher column text as the original formats it.
        [[nodiscard]] std::wstring Publisher() const
        {
            switch (sig)
            {
            case SigState::Verified:
                return L"(Verified) " + (signer.empty() ? company : signer);
            case SigState::NotVerified:
                return L"(Not Verified) " + company;
            default:
                return company;
            }
        }

        // The publisher name the filters read: the verified signer, or the
        // version-info company when there is none.
        [[nodiscard]] const std::wstring& PublisherName() const
        {
            return (sig == SigState::Verified && !signer.empty()) ? signer : company;
        }
    };

    struct Location
    {
        std::wstring label;     // display path of the location
        std::wstring jumpPath;  // regedit LastKey path, or a folder path
        std::wstring timestamp; // location (key or folder) last-write time
        bool isRegistry = true; // Jump to Entry opens regedit when true
        Category category = Category::Logon;
        std::vector<AutorunEntry> entries;
    };

    // The Hide Microsoft and Hide Windows tests, as the original runs them with
    // signature verification on (Autoruns64.exe 0x1400588D0): the publisher
    // name upper-cased must contain MICROSOFT, and for a Windows entry WINDOWS
    // too, the image must be verified, and an image that is a script host or a
    // loader (the original's list at 0x14010D440) is never hidden, since what it
    // runs is in its arguments.
    namespace detail
    {
        [[nodiscard]] inline std::wstring Upper(const std::wstring& s)
        {
            std::wstring u = s;
            for (wchar_t& c : u)
            {
                c = static_cast<wchar_t>(std::towupper(c));
            }
            return u;
        }

        [[nodiscard]] inline bool IsScriptHost(const std::wstring& imagePath)
        {
            static constexpr const wchar_t* kHosts[] = {
                L"\\CMD.EXE",     L"\\REGSVR32.EXE",     L"\\RUNDLL.EXE", L"\\RUNDLL32.EXE",
                L"\\CSCRIPT.EXE", L"\\WSCRIPT.EXE",      L"\\POWERSHELL.EXE", L"\\PWSH.EXE",
                L"\\MSHTA.EXE",   L"\\PCALUA.EXE",       L"\\SCRIPTRUNNER.EXE", L"\\INFDEFAULTINSTALL.EXE"};
            const std::wstring upper = Upper(imagePath);
            for (const wchar_t* h : kHosts)
            {
                if (upper.find(h) != std::wstring::npos)
                {
                    return true;
                }
            }
            return false;
        }
    }

    [[nodiscard]] inline bool IsMicrosoftEntry(const AutorunEntry& e)
    {
        return e.sig == SigState::Verified && detail::Upper(e.PublisherName()).find(L"MICROSOFT") != std::wstring::npos &&
               !detail::IsScriptHost(e.imagePath);
    }

    [[nodiscard]] inline bool IsWindowsEntry(const AutorunEntry& e)
    {
        return IsMicrosoftEntry(e) && detail::Upper(e.PublisherName()).find(L"WINDOWS") != std::wstring::npos;
    }

    inline const wchar_t* CategoryName(Category c)
    {
        switch (c)
        {
        case Category::Logon:
            return L"Logon";
        case Category::Services:
            return L"Services";
        case Category::Drivers:
            return L"Drivers";
        case Category::ScheduledTasks:
            return L"Scheduled Tasks";
        case Category::Winlogon:
            return L"Winlogon";
        case Category::Explorer:
            return L"Explorer";
        case Category::InternetExplorer:
            return L"Internet Explorer";
        case Category::Codecs:
            return L"Codecs";
        case Category::BootExecute:
            return L"Boot Execute";
        case Category::ImageHijacks:
            return L"Image Hijacks";
        case Category::AppInit:
            return L"AppInit";
        case Category::KnownDlls:
            return L"KnownDLLs";
        case Category::Winsock:
            return L"Winsock Providers";
        case Category::PrintMonitors:
            return L"Print Monitors";
        case Category::LsaProviders:
            return L"LSA Providers";
        case Category::NetworkProviders:
            return L"Network Providers";
        case Category::Wmi:
            return L"WMI";
        case Category::Office:
            return L"Office";
        default:
            return L"";
        }
    }
} // namespace ar
