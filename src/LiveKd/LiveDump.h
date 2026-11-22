// LiveKd native live kernel dump (sub_140009830): the SYSDBG_LIVEDUMP_CONTROL
// layout and flags, the restrictive dump-file DACL (sub_140002320), and the
// NtSystemDebugControl(SysDbgGetLiveKernelDump) writer. This is the safe path: it
// snapshots kernel memory without bugchecking. See analysis/LiveKd.md.
#pragma once

#include "Startup.h"

namespace livekd
{
    // NtSystemDebugControl command for the native live kernel dump.
    constexpr ULONG kSysDbgGetLiveKernelDump = 37;

    // SYSDBG_LIVEDUMP_CONTROL flag bits (sub_140009830).
    constexpr ULONG kFlagUseDumpStorageStack = 0x1;
    constexpr ULONG kFlagIncludeUserSpacePages = 0x4;
    constexpr ULONG kAddPagesHypervisor = 0x1;

    // Restrictive DACL for the dump file: full access to SYSTEM and the local
    // Administrators group only. The dump holds kernel memory, so it is secured
    // against other principals (sub_140002320).
    constexpr wchar_t kDumpSddl[] = L"D:P(A;;FA;;;SY)(A;;FA;;;BA)";

    // Default temp dump written in the launch path (main / sub_140002180).
    constexpr char kDefaultDumpName[] = "livekd.dmp";

    using NtSystemDebugControlFn = LONG(NTAPI*)(ULONG, PVOID, ULONG, PVOID, ULONG, PULONG);

    // SYSDBG_LIVEDUMP_CONTROL as laid out by the original (64 bytes).
    struct SysDbgLiveDumpControl
    {
        ULONG version = 0;
        ULONG bugCheckCode = 0;
        ULONG_PTR bugCheckParam1 = 0;
        ULONG_PTR bugCheckParam2 = 0;
        ULONG_PTR bugCheckParam3 = 0;
        ULONG_PTR bugCheckParam4 = 0;
        HANDLE dumpFileHandle = nullptr;
        HANDLE cancelEventHandle = nullptr;
        ULONG flags = 0;
        ULONG addPagesControl = 0;
    };
    static_assert(sizeof(SysDbgLiveDumpControl) == 64, "SYSDBG_LIVEDUMP_CONTROL must be 64 bytes");
    static_assert(offsetof(SysDbgLiveDumpControl, dumpFileHandle) == 0x28, "DumpFileHandle offset");
    static_assert(offsetof(SysDbgLiveDumpControl, cancelEventHandle) == 0x30, "CancelEventHandle offset");
    static_assert(offsetof(SysDbgLiveDumpControl, flags) == 0x38, "Flags offset");
    static_assert(offsetof(SysDbgLiveDumpControl, addPagesControl) == 0x3C, "AddPagesControl offset");

    // True when a directory on the way to path is a junction or a directory
    // symbolic link. A standard user can make one in any folder they can write,
    // and the elevated dump would follow it (S-M3). Cloud-file and other reparse
    // tags are left alone.
    [[nodiscard]] inline bool PathHasLinkedDirectory(const std::string& path)
    {
        size_t from = 0;
        if (path.size() > 2 && path[1] == ':')
        {
            from = 3; // past "C:\"
        }
        else if (path.rfind("\\\\", 0) == 0)
        {
            const size_t server = path.find('\\', 2);
            const size_t share = server == std::string::npos ? server : path.find('\\', server + 1);
            from = share == std::string::npos ? path.size() : share + 1; // past "\\server\share\"
        }
        for (size_t slash = path.find('\\', from); slash != std::string::npos; slash = path.find('\\', slash + 1))
        {
            WIN32_FIND_DATAA find{};
            const HANDLE h = FindFirstFileA(path.substr(0, slash).c_str(), &find);
            if (h == INVALID_HANDLE_VALUE)
            {
                continue;
            }
            FindClose(h);
            if ((find.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 &&
                (find.dwReserved0 == IO_REPARSE_TAG_MOUNT_POINT || find.dwReserved0 == IO_REPARSE_TAG_SYMLINK))
            {
                return true;
            }
        }
        return false;
    }

    // Create the dump file link-safe (S-M3). The original opened it with
    // CREATE_ALWAYS, which writes through a planted symbolic or hard link, and then
    // set its DACL. Here an existing name is removed first (the name itself, never
    // what it points at), so an existing file is still replaced as before, and the
    // dump is a new file made with CREATE_NEW, FILE_FLAG_OPEN_REPARSE_POINT, no
    // sharing and the protected DACL from the start. A path through a junction, or
    // a new file with a second link, is refused with ERROR_CANT_ACCESS_FILE.
    [[nodiscard]] inline rews::UniqueFile CreateDumpFile(const std::string& path, DWORD attrs, SECURITY_ATTRIBUTES& sa)
    {
        if (PathHasLinkedDirectory(path))
        {
            SetLastError(ERROR_CANT_ACCESS_FILE);
            return rews::UniqueFile();
        }
        {
            const rews::UniqueFile old(CreateFileA(path.c_str(), DELETE,
                                                   FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                                   OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
            if (old)
            {
                // POSIX semantics drop the name at once even if someone holds the
                // file open, so the CREATE_NEW below does not meet a pending delete.
                FILE_DISPOSITION_INFO_EX gone{};
                gone.Flags = FILE_DISPOSITION_FLAG_DELETE | FILE_DISPOSITION_FLAG_POSIX_SEMANTICS |
                             FILE_DISPOSITION_FLAG_IGNORE_READONLY_ATTRIBUTE;
                FILE_DISPOSITION_INFO plain{};
                plain.DeleteFile = TRUE;
                if (!SetFileInformationByHandle(old.get(), FileDispositionInfoEx, &gone, sizeof(gone)) &&
                    !SetFileInformationByHandle(old.get(), FileDispositionInfo, &plain, sizeof(plain)))
                {
                    return rews::UniqueFile();
                }
            }
        }
        rews::UniqueFile file(CreateFileA(path.c_str(), GENERIC_READ | GENERIC_WRITE | DELETE | WRITE_DAC, 0, &sa,
                                          CREATE_NEW, attrs | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
        if (!file)
        {
            return file;
        }
        BY_HANDLE_FILE_INFORMATION info{};
        if (!GetFileInformationByHandle(file.get(), &info) || info.nNumberOfLinks != 1)
        {
            FILE_DISPOSITION_INFO drop{};
            drop.DeleteFile = TRUE;
            static_cast<void>(SetFileInformationByHandle(file.get(), FileDispositionInfo, &drop, sizeof(drop)));
            SetLastError(ERROR_CANT_ACCESS_FILE);
            return rews::UniqueFile();
        }
        return file;
    }

    [[nodiscard]] inline bool BuildDumpSecurity(SECURITY_ATTRIBUTES& sa, PSECURITY_DESCRIPTOR& sd)
    {
        sd = nullptr;
        if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(kDumpSddl, SDDL_REVISION_1, &sd, nullptr))
        {
            return false;
        }
        sa.nLength = sizeof(sa);
        sa.lpSecurityDescriptor = sd;
        sa.bInheritHandle = FALSE;
        return true;
    }

    // Native live kernel dump (sub_140009830). Resolves NtSystemDebugControl,
    // creates the secured dump file, fills SYSDBG_LIVEDUMP_CONTROL and calls
    // SysDbgGetLiveKernelDump.
    [[nodiscard]] inline bool WriteLiveKernelDump(const std::string& path, HANDLE processHandle, bool normalFileAttr,
                                                  bool hypervisorPages, bool useDumpStorageStack)
    {
        if (!EnablePrivilege(L"SeDebugPrivilege"))
        {
            std::fputs("Unable to enable SeDebugPrivilege.  Administrator rights are required to use LiveKd.\n",
                       stdout);
            return false;
        }

        const rews::UniqueHandle cancelEvent(CreateEventW(nullptr, TRUE, FALSE, nullptr));
        if (!cancelEvent)
        {
            std::fprintf(stdout, "CreateEvent failed - error %lu.\n", GetLastError());
            return false;
        }

        const HMODULE ntdll = GetModuleHandleW(L"NTDLL.DLL");
        const auto ntSystemDebugControl =
            ntdll != nullptr ? reinterpret_cast<NtSystemDebugControlFn>(
                                   reinterpret_cast<void*>(GetProcAddress(ntdll, "NtSystemDebugControl")))
                             : nullptr;
        if (ntSystemDebugControl == nullptr)
        {
            std::fputs("Failed to link to NTDLL!NtSystemDebugControl.\n", stdout);
            return false;
        }

        SECURITY_ATTRIBUTES sa{};
        PSECURITY_DESCRIPTOR sd = nullptr;
        if (!BuildDumpSecurity(sa, sd))
        {
            std::fputs("Error preparing livekd dump file security:\n", stdout);
            return false;
        }

        const DWORD attrs = normalFileAttr ? FILE_ATTRIBUTE_NORMAL : (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM);
        const rews::UniqueFile dumpFile = CreateDumpFile(path, attrs, sa);
        LocalFree(sd);
        if (!dumpFile)
        {
            std::fputs("Error creating livekd dump data:\n", stdout);
            return false;
        }

        SysDbgLiveDumpControl control;
        control.version = 1;
        control.dumpFileHandle = dumpFile.get();
        control.cancelEventHandle = cancelEvent.get();
        if (processHandle != nullptr)
        {
            control.flags |= kFlagIncludeUserSpacePages;
        }
        if (useDumpStorageStack)
        {
            control.flags |= kFlagUseDumpStorageStack;
        }
        if (hypervisorPages)
        {
            control.addPagesControl |= kAddPagesHypervisor;
        }

        std::fprintf(stdout, "Saving live dump to %s...", path.c_str());
        std::fflush(stdout);
        const LONG status =
            ntSystemDebugControl(kSysDbgGetLiveKernelDump, &control, sizeof(control), nullptr, 0, nullptr);
        if (status >= 0)
        {
            std::fputs(" done.\n", stdout);
            return true;
        }
        std::fprintf(stdout, " failed (status %08X).\n", static_cast<unsigned int>(status));
        return false;
    }
} // namespace livekd
