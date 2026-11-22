// Enumerators.cpp -- read-only enumeration of the in-scope autostart providers.
//
// Each provider is modelled on how the original reads it:
//   Logon          HKLM and HKCU ...\CurrentVersion\Run and RunOnce, the
//                  common and per-user Startup folders.
//   Services       HKLM\System\CurrentControlSet\Services where Type carries a
//                  Win32 service bit and Start is auto or demand.
//   Drivers        the same hive where Type is a kernel or file-system driver.
//                  Services and Drivers come from one pass over the hive.
//   Scheduled Tasks the Task Scheduler 2.0 COM store, every registered task.
//   Winlogon       HKLM\...\Winlogon Userinit, Shell and the related values.
// Nothing here writes, deletes or disables anything.
#include "Enumerators.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <taskschd.h>
#include <atlbase.h>
#include <algorithm>
#include <string>
#include <vector>

#include "../common/RegKey.h"

#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "taskschd.lib")

namespace
{
    using namespace ar;
    using Result = rews::ScanResult<Location>;

    std::wstring FormatFileTime(const FILETIME& ft)
    {
        if (ft.dwLowDateTime == 0 && ft.dwHighDateTime == 0)
        {
            return {};
        }
        SYSTEMTIME utc{};
        SYSTEMTIME local{};
        if (!::FileTimeToSystemTime(&ft, &utc) || !::SystemTimeToTzSpecificLocalTime(nullptr, &utc, &local))
        {
            return {};
        }
        wchar_t d[64]{};
        wchar_t t[64]{};
        if (::GetDateFormatW(LOCALE_USER_DEFAULT, DATE_SHORTDATE, &local, nullptr, d, 64) == 0 ||
            ::GetTimeFormatW(LOCALE_USER_DEFAULT, 0, &local, nullptr, t, 64) == 0)
        {
            return {};
        }
        return std::wstring(d) + L" " + t;
    }

    std::wstring LastWriteTime(const rews::RegKey& k)
    {
        const std::optional<FILETIME> ft = k.lastWriteTime();
        return ft ? FormatFileTime(*ft) : std::wstring();
    }

    std::wstring QueryString(const rews::RegKey& k, const wchar_t* name)
    {
        return k.queryStringOr(name, rews::ExpandSz::Keep);
    }

    // Open root\sub for reading. A key that is not there is not an error, any
    // other failure is recorded for the status bar.
    bool OpenOrRecord(rews::RegKey& k, HKEY root, const wchar_t* sub, Result& result, const wchar_t* where)
    {
        HKEY h = nullptr;
        const LSTATUS st = ::RegOpenKeyExW(root, sub, 0, KEY_READ, &h);
        if (st != ERROR_SUCCESS)
        {
            if (st != ERROR_FILE_NOT_FOUND && st != ERROR_PATH_NOT_FOUND)
            {
                result.FailWin32(static_cast<DWORD>(st), where);
            }
            return false;
        }
        return k.adopt(h);
    }

    std::wstring Expand(const std::wstring& s)
    {
        if (s.find(L'%') == std::wstring::npos)
        {
            return s;
        }
        DWORD need = ::ExpandEnvironmentStringsW(s.c_str(), nullptr, 0);
        for (int attempt = 0; need != 0 && attempt < 4; ++attempt)
        {
            std::wstring out(need, L'\0');
            const DWORD got = ::ExpandEnvironmentStringsW(s.c_str(), out.data(), need);
            if (got == 0)
            {
                break;
            }
            if (got <= need)
            {
                out.resize(got - 1);
                return out;
            }
            need = got; // a variable grew between the two calls
        }
        return s;
    }

    std::wstring WinDir()
    {
        wchar_t w[MAX_PATH]{};
        const UINT n = ::GetWindowsDirectoryW(w, MAX_PATH);
        return (n > 0 && n < MAX_PATH) ? std::wstring(w, n) : std::wstring();
    }

    std::wstring SystemDir()
    {
        wchar_t w[MAX_PATH]{};
        const UINT n = ::GetSystemDirectoryW(w, MAX_PATH);
        return (n > 0 && n < MAX_PATH) ? std::wstring(w, n) : std::wstring();
    }

    bool FileExists(const std::wstring& p)
    {
        const DWORD a = ::GetFileAttributesW(p.c_str());
        return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
    }

    // A drive path (C:\...) or a UNC path. Anything else would resolve against
    // the current folder.
    bool IsFullPath(const std::wstring& p)
    {
        return (p.size() > 2 && p[1] == L':' && (p[2] == L'\\' || p[2] == L'/')) || p.rfind(L"\\\\", 0) == 0;
    }

    void Trim(std::wstring& s)
    {
        const size_t b = s.find_first_not_of(L" \t\"");
        const size_t e = s.find_last_not_of(L" \t\"");
        s = (b == std::wstring::npos) ? std::wstring() : s.substr(b, e - b + 1);
    }

    // A bare image name, looked up where Windows looks when it starts one from
    // an autostart location: System32, the Windows folder, then the App Paths
    // registration (per user first). .exe is added to a name without extension.
    std::wstring FindBareImage(const std::wstring& name)
    {
        std::vector<std::wstring> names{name};
        if (*::PathFindExtensionW(name.c_str()) == L'\0')
        {
            names.push_back(name + L".exe");
        }
        for (const std::wstring& dir : {SystemDir(), WinDir()})
        {
            for (const std::wstring& n : names)
            {
                if (!dir.empty() && FileExists(dir + L"\\" + n))
                {
                    return dir + L"\\" + n;
                }
            }
        }
        for (HKEY root : {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE})
        {
            for (const std::wstring& n : names)
            {
                rews::RegKey k;
                if (!k.open(root, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\" + n))
                {
                    continue;
                }
                std::wstring target = k.queryDefault(rews::ExpandSz::Expand);
                Trim(target);
                if (IsFullPath(target) && FileExists(target))
                {
                    return target;
                }
            }
        }
        return {};
    }

    std::wstring FileModifiedTime(const std::wstring& path)
    {
        WIN32_FILE_ATTRIBUTE_DATA fad{};
        if (path.empty() || !::GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad))
        {
            return {};
        }
        return FormatFileTime(fad.ftLastWriteTime);
    }

    std::wstring ResolveShortcut(const std::wstring& path);

    // ---- Logon ----------------------------------------------------------
    void ReadRunKey(HKEY root, const wchar_t* sub, const wchar_t* label, const wchar_t* jump, std::vector<Location>& out,
                    Result& result)
    {
        rews::RegKey k;
        if (!OpenOrRecord(k, root, sub, result, label))
        {
            return;
        }
        Location loc;
        loc.label = label;
        loc.jumpPath = jump;
        loc.timestamp = LastWriteTime(k);
        loc.category = Category::Logon;

        DWORD index = 0;
        std::vector<wchar_t> name(16384);
        for (;;)
        {
            DWORD cchName = static_cast<DWORD>(name.size());
            DWORD type = 0;
            DWORD cbData = 0;
            const LSTATUS st = ::RegEnumValueW(k.get(), index, name.data(), &cchName, nullptr, &type, nullptr, &cbData);
            if (st == ERROR_NO_MORE_ITEMS)
            {
                break;
            }
            ++index;
            if (st != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ) || cchName == 0)
            {
                continue;
            }
            const std::wstring valueName(name.data(), cchName);
            std::wstring value = QueryString(k, valueName.c_str());
            if (value.empty())
            {
                continue;
            }
            AutorunEntry e;
            e.name = valueName;
            e.imagePath = ResolveImage(value);
            e.launchString = std::move(value);
            e.timestamp = loc.timestamp;
            e.enabled = true;
            loc.entries.push_back(std::move(e));
        }
        out.push_back(std::move(loc));
    }

    void ReadStartupFolder(REFKNOWNFOLDERID id, const wchar_t* label, std::vector<Location>& out, Result& result)
    {
        PWSTR raw = nullptr;
        const HRESULT hr = ::SHGetKnownFolderPath(id, 0, nullptr, &raw);
        const std::wstring folder = (SUCCEEDED(hr) && raw) ? raw : L"";
        ::CoTaskMemFree(raw);
        if (folder.empty())
        {
            result.Fail(hr, label);
            return;
        }
        Location loc;
        loc.label = label;
        loc.jumpPath = folder;
        loc.isRegistry = false;
        loc.category = Category::Logon;
        loc.timestamp = FileModifiedTime(folder);

        const std::wstring pattern = folder + L"\\*";
        WIN32_FIND_DATAW fd{};
        HANDLE h = ::FindFirstFileW(pattern.c_str(), &fd);
        if (h != INVALID_HANDLE_VALUE)
        {
            do
            {
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                {
                    continue;
                }
                if (_wcsicmp(fd.cFileName, L"desktop.ini") == 0)
                {
                    continue;
                }
                const std::wstring full = folder + L"\\" + fd.cFileName;
                AutorunEntry e;
                e.name = fd.cFileName;
                e.launchString = full;
                e.imagePath = ResolveShortcut(full);
                e.timestamp = FormatFileTime(fd.ftLastWriteTime);
                e.enabled = true;
                loc.entries.push_back(std::move(e));
            } while (::FindNextFileW(h, &fd));
            ::FindClose(h);
        }
        out.push_back(std::move(loc));
    }

    // A .lnk resolves to its target, any other file is its own image.
    std::wstring ResolveShortcut(const std::wstring& path)
    {
        if (path.size() < 4 || _wcsicmp(path.c_str() + path.size() - 4, L".lnk") != 0)
        {
            return path;
        }
        CComPtr<IShellLinkW> link;
        if (FAILED(link.CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER)) || !link)
        {
            return path;
        }
        CComQIPtr<IPersistFile> file(link.p);
        if (!file || FAILED(file->Load(path.c_str(), STGM_READ)))
        {
            return path;
        }
        wchar_t target[MAX_PATH]{};
        if (SUCCEEDED(link->GetPath(target, MAX_PATH, nullptr, SLGP_UNCPRIORITY)) && target[0])
        {
            return target;
        }
        return path;
    }

    void EnumLogon(std::vector<Location>& out, Result& result)
    {
        ReadRunKey(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Run",
                   L"HKLM\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Run",
                   L"Computer\\HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Run", out, result);
        ReadRunKey(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\RunOnce",
                   L"HKLM\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\RunOnce",
                   L"Computer\\HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\RunOnce", out, result);
        ReadRunKey(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Wow6432Node\\Microsoft\\Windows\\CurrentVersion\\Run",
                   L"HKLM\\SOFTWARE\\Wow6432Node\\Microsoft\\Windows\\CurrentVersion\\Run",
                   L"Computer\\HKEY_LOCAL_MACHINE\\SOFTWARE\\Wow6432Node\\Microsoft\\Windows\\CurrentVersion\\Run",
                   out, result);
        ReadRunKey(HKEY_CURRENT_USER, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Run",
                   L"HKCU\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Run",
                   L"Computer\\HKEY_CURRENT_USER\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Run", out, result);
        ReadRunKey(HKEY_CURRENT_USER, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\RunOnce",
                   L"HKCU\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\RunOnce",
                   L"Computer\\HKEY_CURRENT_USER\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\RunOnce", out, result);
        ReadStartupFolder(FOLDERID_CommonStartup, L"Common Startup Folder", out, result);
        ReadStartupFolder(FOLDERID_Startup, L"User Startup Folder", out, result);
    }

    // ---- Winlogon -------------------------------------------------------
    void EnumWinlogon(std::vector<Location>& out, Result& result)
    {
        const wchar_t* sub = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Winlogon";
        rews::RegKey k;
        if (!OpenOrRecord(k, HKEY_LOCAL_MACHINE, sub, result, L"Winlogon"))
        {
            return;
        }
        Location loc;
        loc.label = std::wstring(L"HKLM\\") + sub;
        loc.jumpPath = std::wstring(L"Computer\\HKEY_LOCAL_MACHINE\\") + sub;
        loc.timestamp = LastWriteTime(k);
        loc.category = Category::Winlogon;

        const wchar_t* values[] = {L"Userinit", L"Shell", L"Taskman", L"VmApplet", L"GinaDLL", L"System", L"AppSetup"};
        for (const wchar_t* v : values)
        {
            const std::wstring data = QueryString(k, v);
            if (data.empty())
            {
                continue;
            }
            // Userinit is a comma-separated list, the first item is the image.
            std::wstring first = data;
            const size_t comma = first.find(L',');
            if (comma != std::wstring::npos)
            {
                first = first.substr(0, comma);
            }
            AutorunEntry e;
            e.name = v;
            e.launchString = data;
            e.imagePath = ResolveImage(first);
            e.timestamp = loc.timestamp;
            e.enabled = true;
            loc.entries.push_back(std::move(e));
        }
        out.push_back(std::move(loc));
    }

    // ---- Services and Drivers -------------------------------------------
    // Service control manager Type flags: the Win32 service bits mark a user-mode
    // service, the lower values mark a kernel or file-system driver.
    constexpr DWORD kServiceWin32 = 0x10 | 0x20; // own-process | share-process
    constexpr DWORD kStartAuto = 2;
    constexpr DWORD kStartDemand = 3;
    constexpr DWORD kStartDisabled = 4;

    // One pass over the Services hive fills both tabs (2B.A-L1). The two
    // locations come out in the old order, services first.
    void EnumServicesAndDrivers(std::stop_token stop, const ScanProgress& progress, std::vector<Location>& out,
                                Result& result)
    {
        const wchar_t* sub = L"SYSTEM\\CurrentControlSet\\Services";
        rews::RegKey root;
        if (!OpenOrRecord(root, HKEY_LOCAL_MACHINE, sub, result, L"Services"))
        {
            return;
        }
        Location services;
        services.label = L"HKLM\\System\\CurrentControlSet\\Services";
        services.jumpPath = L"Computer\\HKEY_LOCAL_MACHINE\\SYSTEM\\CurrentControlSet\\Services";
        services.timestamp = LastWriteTime(root);
        services.category = Category::Services;
        Location drivers = services;
        drivers.label = L"HKLM\\System\\CurrentControlSet\\Services (Drivers)";
        drivers.category = Category::Drivers;

        for (const std::wstring& name : root.subKeys())
        {
            if (stop.stop_requested())
            {
                return;
            }
            rews::RegKey svc;
            if (!svc.open(root.get(), name))
            {
                continue;
            }
            const std::optional<DWORD> type = svc.queryDword(L"Type", rews::DwordFrom::Dword);
            const std::optional<DWORD> start = svc.queryDword(L"Start", rews::DwordFrom::Dword);
            if (!type || !start)
            {
                continue;
            }
            const bool isWin32 = (*type & kServiceWin32) != 0;
            if (isWin32 && *start != kStartAuto && *start != kStartDemand)
            {
                continue;
            }

            std::wstring image;
            std::wstring serviceDll = QueryString(svc, L"ServiceDll");
            rews::RegKey params;
            if (serviceDll.empty() && params.open(svc.get(), L"Parameters"))
            {
                serviceDll = QueryString(params, L"ServiceDll");
            }
            image = ResolveImage(serviceDll.empty() ? QueryString(svc, L"ImagePath") : serviceDll);

            std::wstring display = QueryString(svc, L"DisplayName");
            if (display.empty() || display[0] == L'@')
            {
                display = name;
            }

            AutorunEntry e;
            e.name = display;
            e.launchString = image;
            e.imagePath = image;
            e.timestamp = LastWriteTime(svc);
            e.enabled = (*start != kStartDisabled);
            (isWin32 ? services : drivers).entries.push_back(std::move(e));
        }

        auto byName = [](const AutorunEntry& a, const AutorunEntry& b)
        {
            return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0;
        };
        std::sort(services.entries.begin(), services.entries.end(), byName);
        std::sort(drivers.entries.begin(), drivers.entries.end(), byName);
        out.push_back(std::move(services));
        if (progress)
        {
            progress(Category::Drivers);
        }
        out.push_back(std::move(drivers));
    }

    // ---- Scheduled Tasks ------------------------------------------------
    std::wstring Bstr(BSTR b)
    {
        return (b && *b) ? std::wstring(b, ::SysStringLen(b)) : std::wstring();
    }

    void WalkTaskFolder(ITaskFolder* folder, Location& loc, std::stop_token stop)
    {
        CComPtr<IRegisteredTaskCollection> tasks;
        if (SUCCEEDED(folder->GetTasks(TASK_ENUM_HIDDEN, &tasks)) && tasks)
        {
            LONG n = 0;
            if (FAILED(tasks->get_Count(&n)))
            {
                n = 0;
            }
            for (LONG i = 1; i <= n && !stop.stop_requested(); ++i)
            {
                VARIANT vi;
                ::VariantInit(&vi);
                vi.vt = VT_I4;
                vi.lVal = i;
                CComPtr<IRegisteredTask> rt;
                if (FAILED(tasks->get_Item(vi, &rt)) || !rt)
                {
                    continue;
                }
                AutorunEntry e;

                CComBSTR path;
                if (SUCCEEDED(rt->get_Path(&path)))
                {
                    e.name = Bstr(path);
                }
                TASK_STATE state = TASK_STATE_UNKNOWN;
                if (FAILED(rt->get_State(&state)))
                {
                    state = TASK_STATE_UNKNOWN;
                }
                e.enabled = (state != TASK_STATE_DISABLED);

                CComPtr<ITaskDefinition> def;
                CComPtr<IActionCollection> acts;
                if (SUCCEEDED(rt->get_Definition(&def)) && def && SUCCEEDED(def->get_Actions(&acts)) && acts)
                {
                    LONG ac = 0;
                    if (FAILED(acts->get_Count(&ac)))
                    {
                        ac = 0;
                    }
                    for (LONG a = 1; a <= ac; ++a)
                    {
                        CComPtr<IAction> action;
                        if (FAILED(acts->get_Item(a, &action)) || !action)
                        {
                            continue;
                        }
                        TASK_ACTION_TYPE at = TASK_ACTION_EXEC;
                        if (FAILED(action->get_Type(&at)) || at != TASK_ACTION_EXEC)
                        {
                            continue;
                        }
                        CComQIPtr<IExecAction> ex(action.p);
                        CComBSTR p;
                        if (ex && SUCCEEDED(ex->get_Path(&p)))
                        {
                            e.launchString = Bstr(p);
                            e.imagePath = ResolveImage(e.launchString);
                        }
                        break;
                    }
                }
                if (!e.name.empty())
                {
                    loc.entries.push_back(std::move(e));
                }
            }
        }

        CComPtr<ITaskFolderCollection> subs;
        if (SUCCEEDED(folder->GetFolders(0, &subs)) && subs)
        {
            LONG n = 0;
            if (FAILED(subs->get_Count(&n)))
            {
                n = 0;
            }
            for (LONG i = 1; i <= n && !stop.stop_requested(); ++i)
            {
                VARIANT vi;
                ::VariantInit(&vi);
                vi.vt = VT_I4;
                vi.lVal = i;
                CComPtr<ITaskFolder> sub;
                if (SUCCEEDED(subs->get_Item(vi, &sub)) && sub)
                {
                    WalkTaskFolder(sub, loc, stop);
                }
            }
        }
    }

    void EnumScheduledTasks(std::stop_token stop, std::vector<Location>& out, Result& result)
    {
        Location loc;
        loc.label = L"Task Scheduler";
        loc.jumpPath = WinDir() + L"\\System32\\Tasks";
        loc.isRegistry = false;
        loc.category = Category::ScheduledTasks;

        CComPtr<ITaskService> svc;
        HRESULT hr = svc.CoCreateInstance(CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER);
        if (FAILED(hr) || !svc)
        {
            result.Fail(hr, L"Task Scheduler");
        }
        else
        {
            VARIANT empty;
            ::VariantInit(&empty);
            CComPtr<ITaskFolder> root;
            hr = svc->Connect(empty, empty, empty, empty);
            if (SUCCEEDED(hr))
            {
                hr = svc->GetFolder(CComBSTR(L"\\"), &root);
            }
            if (SUCCEEDED(hr) && root)
            {
                WalkTaskFolder(root, loc, stop);
            }
            else
            {
                result.Fail(hr, L"Task Scheduler");
            }
        }
        out.push_back(std::move(loc));
    }
} // namespace

namespace ar
{
    // Turn a configured command line into the full path of its image. Handles a
    // quoted path, an unquoted path that itself contains spaces, a bare file
    // name, and the \SystemRoot, Windows-folder-relative and \??\ forms used by
    // service and driver ImagePath values.
    std::wstring ResolveImage(const std::wstring& raw)
    {
        std::wstring cmd = raw;
        Trim(cmd);
        if (cmd.empty())
        {
            return {};
        }

        std::wstring path;
        if (raw.find(L'"') == 0)
        {
            const size_t end = raw.find(L'"', 1);
            path = (end == std::wstring::npos) ? raw.substr(1) : raw.substr(1, end - 1);
        }
        else
        {
            path = cmd;
        }

        // Normalise the NT and relative forms before expansion.
        if (path.rfind(L"\\??\\", 0) == 0)
        {
            path = path.substr(4);
        }
        if (_wcsnicmp(path.c_str(), L"\\SystemRoot\\", 12) == 0)
        {
            path = WinDir() + L"\\" + path.substr(12);
        }
        path = Expand(path);

        // Try the exe for each prefix split at a space, so a path that itself
        // contains spaces is kept whole while the argument tail is dropped. A
        // full path is tested as it is, a relative one only under the Windows
        // folder (the System32\drivers form) and, for a bare name, where Windows
        // looks for it. Nothing resolves against the current folder.
        auto resolvePrefix = [](const std::wstring& cand) -> std::wstring
        {
            if (cand.empty())
            {
                return {};
            }
            if (IsFullPath(cand))
            {
                if (FileExists(cand))
                {
                    return cand;
                }
                return FileExists(cand + L".exe") ? cand + L".exe" : std::wstring();
            }
            const std::wstring winRel = WinDir() + L"\\" + cand;
            if (FileExists(winRel))
            {
                return winRel;
            }
            if (cand.find(L'\\') == std::wstring::npos && cand.find(L'/') == std::wstring::npos)
            {
                return FindBareImage(cand);
            }
            return {};
        };

        if (std::wstring whole = resolvePrefix(path); !whole.empty())
        {
            return whole;
        }
        size_t pos = 0;
        while ((pos = path.find(L' ', pos)) != std::wstring::npos)
        {
            if (std::wstring hit = resolvePrefix(path.substr(0, pos)); !hit.empty())
            {
                return hit;
            }
            ++pos;
        }
        return path;
    }

    rews::ScanResult<Location> EnumerateAll(std::stop_token stop, const ScanProgress& progress)
    {
        Result result;
        auto step = [&](Category c)
        {
            if (stop.stop_requested())
            {
                return false;
            }
            if (progress)
            {
                progress(c);
            }
            return true;
        };
        if (step(Category::Logon))
        {
            EnumLogon(result.items, result);
        }
        if (step(Category::Services))
        {
            EnumServicesAndDrivers(stop, progress, result.items, result);
        }
        if (step(Category::ScheduledTasks))
        {
            EnumScheduledTasks(stop, result.items, result);
        }
        if (step(Category::Winlogon))
        {
            EnumWinlogon(result.items, result);
        }
        return result;
    }
} // namespace ar
