// LiveKd debugger discovery and launch: the install-location search
// (sub_14000B7D0 / sub_14000B570), the _NT_SYMBOL_PATH setup (the symbol half of
// sub_14000AAD0), and the debugger launch and re-run loop (main). See
// analysis/LiveKd.md.
#pragma once

#include "LiveDump.h"

namespace livekd
{
    // Debugger discovery (sub_14000B7D0 / sub_14000B570). The original sets each
    // known install folder as the current directory and calls SearchPath, so it also
    // finds the image in the folder LiveKd was started from and in C:\debuggers,
    // which any authenticated user can create. Elevated, that runs a planted kd.exe
    // as admin. This checks the same places in the same order except those two. PATH
    // is still searched, limited to its absolute entries so it cannot reach back into
    // the current directory. -k remains the override for any other location. A
    // deliberate deviation, see analysis/LiveKd.md.
    [[nodiscard]] inline bool FindIn(const std::string& dir, const std::string& exeName, std::string& fullPath)
    {
        if (dir.empty())
        {
            return false;
        }
        std::string candidate = dir;
        if (candidate.back() != '\\')
        {
            candidate += '\\';
        }
        candidate += exeName;
        const DWORD attrs = GetFileAttributesA(candidate.c_str());
        if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0)
        {
            return false;
        }
        fullPath = std::move(candidate);
        return true;
    }

    [[nodiscard]] inline std::string ExpandDir(const char* expand)
    {
        char dst[MAX_PATH] = {};
        const DWORD n = ExpandEnvironmentStringsA(expand, dst, static_cast<DWORD>(std::size(dst)));
        return (n != 0 && n <= std::size(dst)) ? std::string(dst) : std::string();
    }

    // The folder holding livekd.exe, which SearchPath checks first in the original.
    [[nodiscard]] inline std::string OwnDir()
    {
        char self[MAX_PATH] = {};
        const DWORD n = GetModuleFileNameA(nullptr, self, static_cast<DWORD>(std::size(self)));
        if (n == 0 || n >= std::size(self))
        {
            return std::string();
        }
        std::string dir(self, n);
        const std::string::size_type slash = dir.find_last_of('\\');
        return slash == std::string::npos ? std::string() : dir.substr(0, slash);
    }

    // SearchPath over the absolute PATH entries only. A relative entry such as "."
    // would resolve against the current directory, so those are dropped.
    [[nodiscard]] inline bool FindOnPath(const std::string& exeName, std::string& fullPath)
    {
        const DWORD need = GetEnvironmentVariableA("PATH", nullptr, 0);
        if (need == 0)
        {
            return false;
        }
        std::string all(need, '\0');
        const DWORD n = GetEnvironmentVariableA("PATH", all.data(), need);
        if (n == 0 || n >= need)
        {
            return false;
        }
        all.resize(n);
        std::string absolute;
        std::string::size_type start = 0;
        while (start <= all.size())
        {
            std::string::size_type end = all.find(';', start);
            if (end == std::string::npos)
            {
                end = all.size();
            }
            const std::string entry = all.substr(start, end - start);
            const bool isAbsolute = (entry.size() >= 3 && entry[1] == ':' && (entry[2] == '\\' || entry[2] == '/')) ||
                                    entry.rfind("\\\\", 0) == 0;
            if (isAbsolute)
            {
                absolute += absolute.empty() ? entry : ";" + entry;
            }
            start = end + 1;
        }
        if (absolute.empty())
        {
            return false;
        }
        char buffer[MAX_PATH] = {};
        LPSTR filePart = nullptr;
        const DWORD r = SearchPathA(absolute.c_str(), exeName.c_str(), nullptr, static_cast<DWORD>(std::size(buffer)),
                                    buffer, &filePart);
        if (r == 0 || r >= std::size(buffer))
        {
            return false;
        }
        fullPath = buffer;
        return true;
    }

    // WindowsDebuggersRoot under the Windows Kits installed roots, plus "\x64".
    [[nodiscard]] inline std::string KitsDebuggerDir()
    {
        char root[MAX_PATH] = {};
        DWORD cb = sizeof(root);
        if (RegGetValueA(HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Windows Kits\\Installed Roots",
                         "WindowsDebuggersRoot", RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, nullptr, root,
                         &cb) != ERROR_SUCCESS)
        {
            return std::string();
        }
        std::string dir = root;
        if (!dir.empty() && dir.back() == '\\')
        {
            dir.pop_back();
        }
        return dir + "\\x64";
    }

    // Same order as the original: its first SearchPath covers the own folder, the
    // first install folder and PATH, before it moves on to the other folders.
    [[nodiscard]] inline bool DiscoverDebugger(const std::string& exeName, std::string& fullPath)
    {
        // The original leaves the debugger's folder as the current directory.
        const auto foundIn = [&](const std::string& dir) {
            if (!FindIn(dir, exeName, fullPath))
            {
                return false;
            }
            SetCurrentDirectoryA(dir.c_str());
            return true;
        };
        if (FindIn(OwnDir(), exeName, fullPath))
        {
            return true;
        }
        if (foundIn(ExpandDir("%ProgramFiles%\\Debugging Tools for Windows (x64)")))
        {
            return true;
        }
        if (FindOnPath(exeName, fullPath))
        {
            return true;
        }
        return foundIn(ExpandDir("%ProgramFiles%\\Debugging Tools for Windows 64-bit")) ||
               foundIn(KitsDebuggerDir());
    }

    // Symbol path setup (the symbol-configuration half of sub_14000AAD0). Verify
    // dbghelp is reachable, then, when _NT_SYMBOL_PATH is not configured, offer to
    // point it at the Microsoft symbol server so the launched debugger can resolve
    // symbols.
    [[nodiscard]] inline bool DbghelpPresent()
    {
        const HMODULE dbghelp = LoadLibraryExW(L"dbghelp.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (dbghelp == nullptr)
        {
            return false;
        }
        const bool ok = GetProcAddress(dbghelp, "SymInitialize") != nullptr;
        FreeLibrary(dbghelp);
        return ok;
    }

    [[nodiscard]] inline bool EnsureSymbolPath()
    {
        if (!DbghelpPresent())
        {
            std::fputs("LiveKd requires Dbghelp.dll. Download the Debugging Tools package from\n", stdout);
            std::fputs("www.microsoft.com/whdc/ddk/debugging.\n\n", stdout);
            return false;
        }

        char existing[MAX_PATH] = {};
        if (GetEnvironmentVariableA("_NT_SYMBOL_PATH", existing, static_cast<DWORD>(std::size(existing))) != 0)
        {
            return true;
        }

        std::fputs("\nSymbols are not configured. Would you like LiveKd to set the _NT_SYMBOL_PATH\n", stdout);
        std::fputs("directory to reference the Microsoft symbol server so that symbols can be\n", stdout);
        std::fputs("obtained automatically? (y/n) ", stdout);
        std::fflush(stdout);
        const int answer = std::getchar();
        if ((answer & ~0x20) == 'N')
        {
            std::fputs("\nLivekd will now exit.\n\n", stdout);
            return false;
        }

        std::fputs("\nEnter the folder to which symbols download (default is c:\\symbols): ", stdout);
        std::fflush(stdout);
        char folder[MAX_PATH] = "c:\\Symbols";
        char line[MAX_PATH] = {};
        if (std::fgets(line, static_cast<int>(std::size(line)), stdin) != nullptr)
        {
            line[std::strcspn(line, "\r\n")] = '\0';
            if (line[0] != '\0')
            {
                std::snprintf(folder, std::size(folder), "%s", line);
            }
        }

        char sympath[MAX_PATH * 2] = {};
        std::snprintf(sympath, std::size(sympath), "srv*%s*http://msdl.microsoft.com/download/symbols", folder);
        SetEnvironmentVariableA("_NT_SYMBOL_PATH", sympath);

        HKEY env = nullptr;
        if (RegOpenKeyExA(HKEY_CURRENT_USER, "Environment", 0, KEY_SET_VALUE, &env) == ERROR_SUCCESS)
        {
            RegSetValueExA(env, "_NT_SYMBOL_PATH", 0, REG_SZ, reinterpret_cast<const BYTE*>(sympath),
                           static_cast<DWORD>(std::strlen(sympath) + 1));
            RegCloseKey(env);
        }
        return true;
    }

    // Launch the debugger against a freshly written live dump, reproducing the
    // original's re-run loop (main). The live view is approximated by a consistent
    // kernel snapshot, which is the safe equivalent of the legacy driver's live
    // memory window.
    [[nodiscard]] inline int LaunchDebugger(const Config& cfg, const std::string& debuggerFull, HANDLE processHandle)
    {
        char windir[MAX_PATH] = {};
        GetWindowsDirectoryA(windir, static_cast<DWORD>(std::size(windir)));
        const std::string dumpPath = std::string(windir) + "\\" + kDefaultDumpName;

        // "Dumpchk" wants -e, every other debugger wants -z to open the dump.
        const char* openSwitch = _stricmp(cfg.debuggerBase.c_str(), "Dumpchk") == 0 ? " -e " : " -z ";
        const std::string exeToken = cfg.useWindbg ? "windbg.exe " : "kd.exe ";
        const std::string commandLine = exeToken + cfg.passthrough + openSwitch + dumpPath;

        for (;;)
        {
            if (!WriteLiveKernelDump(dumpPath, processHandle, false, cfg.hypervisorPages, cfg.dumpStorageStack))
            {
                return kExitError;
            }

            std::fprintf(stdout, "Launching %s:\n", debuggerFull.c_str());
            std::string mutableCmd = commandLine;
            STARTUPINFOA si{};
            si.cb = sizeof(si);
            PROCESS_INFORMATION pi{};
            if (!CreateProcessA(debuggerFull.c_str(), mutableCmd.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr,
                                &si, &pi))
            {
                const DWORD err = GetLastError();
                std::fprintf(stdout, "Error launching %s:\n", cfg.debuggerBase.c_str());
                std::fprintf(stdout, "Error %lu\n", err);
                DeleteFileA(dumpPath.c_str());
                return kExitError;
            }
            WaitForSingleObject(pi.hProcess, INFINITE);
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            DeleteFileA(dumpPath.c_str());

            if (cfg.batch)
            {
                break;
            }
            std::fprintf(stdout, "\nExecute %s again? (y/n) ", cfg.debuggerBase.c_str());
            std::fflush(stdout);
            char line[MAX_PATH] = {};
            if (std::fgets(line, static_cast<int>(std::size(line)), stdin) == nullptr)
            {
                break;
            }
            if (std::strchr(line, 'y') == nullptr && std::strchr(line, 'Y') == nullptr)
            {
                break;
            }
        }
        std::fputs("\nExiting LiveKd.\n\n", stdout);
        return 0;
    }
} // namespace livekd
