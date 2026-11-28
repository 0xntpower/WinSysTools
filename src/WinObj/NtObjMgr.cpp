// NtObjMgr.cpp -- native Object Manager access for the WinObj recreation.
//
// The native calls are resolved once from ntdll by name. The structures are the
// documented native shapes from common\NtDefs.h (UnicodeString,
// ObjectAttributes, ObjectDirectoryInformation, ObjectBasicInformation), which
// carry size checks for both architectures.
#include "NtObjMgr.h"

#include "../common/NtDefs.h"

#include <vector>

namespace
{
    using rews::nt::NTSTATUS;
    using rews::nt::NtSuccess;
    using rews::nt::ObjectAttributes;
    using rews::nt::ObjectBasicInformation;
    using rews::nt::ObjectDirectoryInformation;
    using rews::nt::UnicodeString;

    constexpr NTSTATUS kStatusMoreEntries = static_cast<NTSTATUS>(0x00000105L);
    constexpr NTSTATUS kStatusNoMoreEntries = static_cast<NTSTATUS>(0x8000001AL);

    constexpr ULONG kObjCaseInsensitive = 0x00000040;
    constexpr ULONG kObjPermanent = 0x00000010;
    constexpr ULONG kObjExclusive = 0x00000020;

    constexpr ACCESS_MASK kDirectoryQuery = 0x0001;
    constexpr ACCESS_MASK kSymlinkQuery = 0x0001;

    constexpr size_t kDirBufferBytes = 64 * 1024;
    constexpr size_t kSymlinkChars = 2048;

    // ---- function pointers -----------------------------------------------
    using FnOpenByName = NTSTATUS(NTAPI*)(PHANDLE, ACCESS_MASK, ObjectAttributes*);
    using FnQueryDirectory = NTSTATUS(NTAPI*)(HANDLE, PVOID, ULONG, BOOLEAN, BOOLEAN, PULONG, PULONG);
    using FnQuerySymlink = NTSTATUS(NTAPI*)(HANDLE, UnicodeString*, PULONG);
    using FnQueryObject = NTSTATUS(NTAPI*)(HANDLE, ULONG, PVOID, ULONG, PULONG);
    using FnQuerySecurity = NTSTATUS(NTAPI*)(HANDLE, SECURITY_INFORMATION, PSECURITY_DESCRIPTOR, ULONG, PULONG);
    using FnSetSecurity = NTSTATUS(NTAPI*)(HANDLE, SECURITY_INFORMATION, PSECURITY_DESCRIPTOR);
    using FnStatusToDos = ULONG(NTAPI*)(NTSTATUS);

    struct Ntdll
    {
        FnOpenByName OpenDirectory = nullptr;
        FnQueryDirectory QueryDirectory = nullptr;
        FnOpenByName OpenSymlink = nullptr;
        FnQuerySymlink QuerySymlink = nullptr;
        FnQueryObject QueryObject = nullptr;
        FnQuerySecurity QuerySecurity = nullptr;
        FnSetSecurity SetSecurity = nullptr;
        FnStatusToDos StatusToDos = nullptr;

        // Per-type open routines. Every one of these shares the by-name open
        // signature (handle, access, attributes).
        FnOpenByName OpenMutant = nullptr;
        FnOpenByName OpenEvent = nullptr;
        FnOpenByName OpenSemaphore = nullptr;
        FnOpenByName OpenTimer = nullptr;
        FnOpenByName OpenSection = nullptr;
        FnOpenByName OpenJob = nullptr;
        FnOpenByName OpenKeyedEvent = nullptr;

        Ntdll()
        {
            HMODULE h = ::GetModuleHandleW(L"ntdll.dll");
            if (!h)
            {
                h = ::LoadLibraryW(L"ntdll.dll");
            }
            if (!h)
            {
                return;
            }
            auto get = [&](const char* n)
            {
                return ::GetProcAddress(h, n);
            };
            OpenDirectory = reinterpret_cast<FnOpenByName>(get("NtOpenDirectoryObject"));
            QueryDirectory = reinterpret_cast<FnQueryDirectory>(get("NtQueryDirectoryObject"));
            OpenSymlink = reinterpret_cast<FnOpenByName>(get("NtOpenSymbolicLinkObject"));
            QuerySymlink = reinterpret_cast<FnQuerySymlink>(get("NtQuerySymbolicLinkObject"));
            QueryObject = reinterpret_cast<FnQueryObject>(get("NtQueryObject"));
            QuerySecurity = reinterpret_cast<FnQuerySecurity>(get("NtQuerySecurityObject"));
            SetSecurity = reinterpret_cast<FnSetSecurity>(get("NtSetSecurityObject"));
            StatusToDos = reinterpret_cast<FnStatusToDos>(get("RtlNtStatusToDosError"));
            OpenMutant = reinterpret_cast<FnOpenByName>(get("NtOpenMutant"));
            OpenEvent = reinterpret_cast<FnOpenByName>(get("NtOpenEvent"));
            OpenSemaphore = reinterpret_cast<FnOpenByName>(get("NtOpenSemaphore"));
            OpenTimer = reinterpret_cast<FnOpenByName>(get("NtOpenTimer"));
            OpenSection = reinterpret_cast<FnOpenByName>(get("NtOpenSection"));
            OpenJob = reinterpret_cast<FnOpenByName>(get("NtOpenJobObject"));
            OpenKeyedEvent = reinterpret_cast<FnOpenByName>(get("NtOpenKeyedEvent"));
        }
    };

    const Ntdll& api()
    {
        static const Ntdll instance;
        return instance;
    }

    // Record a failed native call as its Win32 error, so the status bar shows
    // the system text ("Access is denied.") rather than a bare NTSTATUS.
    void failNt(rews::ScanResult<nt::ObjEntry>& r, NTSTATUS st, const wchar_t* step)
    {
        const Ntdll& nt = api();
        const ULONG code = nt.StatusToDos ? nt.StatusToDos(st) : ERROR_MR_MID_NOT_FOUND;
        if (code != ERROR_MR_MID_NOT_FOUND)
        {
            r.FailWin32(code, step);
        }
        else
        {
            r.Fail(HRESULT_FROM_NT(st), step);
        }
    }

    // Fill an ObjectAttributes for an absolute path. The UnicodeString it points
    // at must outlive the call, so the caller owns both. Returns false, and fills
    // nothing, for a path whose byte length does not fit the USHORT count (S-L28).
    [[nodiscard]] bool initObjectName(UnicodeString& us, ObjectAttributes& oa, const std::wstring& path)
    {
        if (path.size() > nt::kMaxPathChars)
        {
            return false;
        }
        us.Buffer = const_cast<PWSTR>(path.c_str());
        us.Length = static_cast<USHORT>(path.size() * sizeof(wchar_t));
        us.MaximumLength = us.Length;

        oa.Length = sizeof(oa);
        oa.RootDirectory = nullptr;
        oa.ObjectName = &us;
        oa.Attributes = kObjCaseInsensitive;
        oa.SecurityDescriptor = nullptr;
        oa.SecurityQualityOfService = nullptr;
        return true;
    }

    std::wstring fromCounted(const UnicodeString& us)
    {
        if (!us.Buffer || us.Length == 0)
        {
            return std::wstring();
        }
        return std::wstring(us.Buffer, us.Length / sizeof(wchar_t));
    }
} // namespace

namespace nt
{
    rews::ScanResult<ObjEntry> EnumerateDirectory(const std::wstring& path, bool resolveSymlinks)
    {
        rews::ScanResult<ObjEntry> result;
        std::vector<ObjEntry>& out = result.items;
        const Ntdll& nt = api();
        if (!nt.OpenDirectory || !nt.QueryDirectory)
        {
            result.FailWin32(ERROR_PROC_NOT_FOUND, L"NtQueryDirectoryObject");
            return result;
        }

        UnicodeString us{};
        ObjectAttributes oa{};
        if (!initObjectName(us, oa, path))
        {
            result.FailWin32(ERROR_FILENAME_EXCED_RANGE, L"NtOpenDirectoryObject");
            return result;
        }

        HANDLE raw = nullptr;
        const NTSTATUS openSt = nt.OpenDirectory(&raw, kDirectoryQuery, &oa);
        rews::UniqueHandle dir(raw);
        if (!NtSuccess(openSt) || !dir)
        {
            failNt(result, openSt, L"NtOpenDirectoryObject");
            return result;
        }

        std::vector<BYTE> buffer(kDirBufferBytes);
        ULONG context = 0;
        BOOLEAN restart = TRUE;

        for (;;)
        {
            ULONG retLen = 0;
            const NTSTATUS st = nt.QueryDirectory(dir.get(), buffer.data(), static_cast<ULONG>(buffer.size()), FALSE,
                                                  restart, &context, &retLen);
            restart = FALSE;

            if (st == kStatusNoMoreEntries)
            {
                break;
            }
            if (st == rews::nt::kStatusBufferTooSmall || retLen > buffer.size())
            {
                buffer.resize(retLen ? retLen + 4096 : buffer.size() * 2);
                restart = (out.empty()) ? TRUE : restart;
                continue;
            }
            if (!NtSuccess(st))
            {
                failNt(result, st, L"NtQueryDirectoryObject");
                break;
            }

            auto* info = reinterpret_cast<ObjectDirectoryInformation*>(buffer.data());
            size_t added = 0;
            for (; info->Name.Buffer != nullptr; ++info)
            {
                ObjEntry e;
                e.name = fromCounted(info->Name);
                e.type = fromCounted(info->TypeName);
                e.isDirectory = (_wcsicmp(e.type.c_str(), L"Directory") == 0);
                out.push_back(std::move(e));
                ++added;
            }

            if (st != kStatusMoreEntries)
            {
                break;
            }
            if (added == 0)
            {
                break; // guard against a non-advancing call
            }
        }

        dir.reset();

        if (resolveSymlinks)
        {
            const std::wstring base = (path == L"\\") ? std::wstring() : path;
            for (ObjEntry& e : out)
            {
                if (_wcsicmp(e.type.c_str(), L"SymbolicLink") == 0)
                {
                    std::wstring target;
                    if (ResolveSymlink(base + L"\\" + e.name, target))
                    {
                        e.symlink = target;
                    }
                }
            }
        }

        return result;
    }

    bool HasSubdirectory(const std::wstring& path)
    {
        const rews::ScanResult<ObjEntry> r = EnumerateDirectory(path, false);
        for (const ObjEntry& e : r.items)
        {
            if (e.isDirectory)
            {
                return true;
            }
        }
        return false;
    }

    bool ResolveSymlink(const std::wstring& path, std::wstring& target)
    {
        const Ntdll& nt = api();
        if (!nt.OpenSymlink || !nt.QuerySymlink)
        {
            return false;
        }

        UnicodeString us{};
        ObjectAttributes oa{};
        if (!initObjectName(us, oa, path))
        {
            return false;
        }

        HANDLE raw = nullptr;
        const NTSTATUS openSt = nt.OpenSymlink(&raw, kSymlinkQuery, &oa);
        const rews::UniqueHandle link(raw);
        if (!NtSuccess(openSt) || !link)
        {
            return false;
        }

        std::vector<wchar_t> buf(kSymlinkChars);
        UnicodeString result{};
        result.Buffer = buf.data();
        result.Length = 0;
        result.MaximumLength = static_cast<USHORT>(buf.size() * sizeof(wchar_t));

        ULONG retLen = 0;
        const NTSTATUS st = nt.QuerySymlink(link.get(), &result, &retLen);
        if (!NtSuccess(st))
        {
            return false;
        }

        target.assign(result.Buffer, result.Length / sizeof(wchar_t));
        return true;
    }

    HANDLE OpenForQuery(const std::wstring& path, const std::wstring& type, ACCESS_MASK access)
    {
        const Ntdll& nt = api();

        FnOpenByName open = nullptr;
        if (_wcsicmp(type.c_str(), L"Directory") == 0)
        {
            open = nt.OpenDirectory;
        }
        else if (_wcsicmp(type.c_str(), L"SymbolicLink") == 0)
        {
            open = nt.OpenSymlink;
        }
        else if (_wcsicmp(type.c_str(), L"Mutant") == 0)
        {
            open = nt.OpenMutant;
        }
        else if (_wcsicmp(type.c_str(), L"Event") == 0)
        {
            open = nt.OpenEvent;
        }
        else if (_wcsicmp(type.c_str(), L"Semaphore") == 0)
        {
            open = nt.OpenSemaphore;
        }
        else if (_wcsicmp(type.c_str(), L"Timer") == 0)
        {
            open = nt.OpenTimer;
        }
        else if (_wcsicmp(type.c_str(), L"Section") == 0)
        {
            open = nt.OpenSection;
        }
        else if (_wcsicmp(type.c_str(), L"Job") == 0)
        {
            open = nt.OpenJob;
        }
        else if (_wcsicmp(type.c_str(), L"KeyedEvent") == 0)
        {
            open = nt.OpenKeyedEvent;
        }

        if (!open)
        {
            return nullptr;
        }

        UnicodeString us{};
        ObjectAttributes oa{};
        if (!initObjectName(us, oa, path))
        {
            return nullptr;
        }

        HANDLE h = nullptr;
        if (!NtSuccess(open(&h, access, &oa)))
        {
            return nullptr;
        }
        return h;
    }

    ObjDetails QueryDetails(const std::wstring& path, const std::wstring& type)
    {
        ObjDetails d;
        const Ntdll& nt = api();

        if (_wcsicmp(type.c_str(), L"SymbolicLink") == 0)
        {
            d.isSymlink = true;
            if (!ResolveSymlink(path, d.symlinkTarget))
            {
                d.symlinkTarget.clear();
            }
        }

        // READ_CONTROL alone is enough for ObjectBasicInformation. The per-type
        // query access makes the open succeed on types that reject a bare
        // READ_CONTROL request.
        const ACCESS_MASK access = READ_CONTROL | 0x0001;
        rews::UniqueHandle h(OpenForQuery(path, type, access));
        if (!h)
        {
            h = rews::UniqueHandle(OpenForQuery(path, type, READ_CONTROL));
        }
        if (!h || !nt.QueryObject)
        {
            return d;
        }

        ObjectBasicInformation obi{};
        ULONG retLen = 0;
        const NTSTATUS st = nt.QueryObject(h.get(), rews::nt::kObjectBasicInformation, &obi, sizeof(obi), &retLen);
        if (NtSuccess(st))
        {
            d.haveBasic = true;
            d.attributes = obi.Attributes;
            d.handleCount = obi.HandleCount;
            d.pointerCount = obi.PointerCount;
            d.pagedQuota = obi.PagedPoolCharge;
            d.nonPagedQuota = obi.NonPagedPoolCharge;
            d.permanent = (obi.Attributes & kObjPermanent) != 0;
            d.exclusive = (obi.Attributes & kObjExclusive) != 0;
        }
        return d;
    }

    rews::UniqueLocal QuerySecurity(HANDLE object, SECURITY_INFORMATION si)
    {
        const Ntdll& nt = api();
        if (!object || !nt.QuerySecurity)
        {
            return {};
        }

        ULONG len = 0;
        static_cast<void>(nt.QuerySecurity(object, si, nullptr, 0, &len)); // sizing call, expected to fail
        if (len == 0)
        {
            return {};
        }

        rews::UniqueLocal sd(::LocalAlloc(LPTR, len));
        if (!sd)
        {
            return {};
        }
        if (!NtSuccess(nt.QuerySecurity(object, si, sd.get(), len, &len)))
        {
            return {};
        }
        return sd;
    }

    bool ApplySecurity(HANDLE object, SECURITY_INFORMATION si, PSECURITY_DESCRIPTOR sd)
    {
        const Ntdll& nt = api();
        if (!object || !nt.SetSecurity)
        {
            return false;
        }
        return NtSuccess(nt.SetSecurity(object, si, sd));
    }

    bool IsElevated()
    {
        HANDLE raw = nullptr;
        if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &raw))
        {
            return false;
        }
        const rews::UniqueHandle token(raw);
        TOKEN_ELEVATION elev{};
        DWORD cb = 0;
        if (::GetTokenInformation(token.get(), TokenElevation, &elev, sizeof(elev), &cb))
        {
            return elev.TokenIsElevated != 0;
        }
        return false;
    }
} // namespace nt
