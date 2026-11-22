// MimeEnumerator.cpp -- reconstructs the registry walk that populates the list.
// Mirrors sub_40391E (enumerate HKCR\MIME\Database\Content Type), sub_40150B
// (enrich from HKCR\CLSID\<clsid>) and sub_401614 (enrich from the extension's
// ProgID key), written as straight-line C++ instead of offset arithmetic.
//
// Every value read here is registry data any program can write, so each read
// goes through rews::RegKey, which checks the type and terminates the string.
#include <windows.h>
#include <iterator>
#include "MimeType.h"
#include "../common/RegKey.h"

namespace
{
    using rews::DwordFrom;
    using rews::ExpandSz;
    using rews::RegKey;

    constexpr DWORD FTA_OpenIsSafe = 0x00010000; // EditFlags bit the original tests
    constexpr wchar_t kContentTypeDb[] = L"MIME\\Database\\Content Type";

    // sub_40150B: HKCR\CLSID\<clsid> -> name / version / progid / server dll.
    void enrichFromClsid(MimeType& m)
    {
        if (m.clsid.empty()) return;
        RegKey clsid;
        if (!clsid.open(HKEY_CLASSES_ROOT, L"CLSID\\" + m.clsid)) return;

        if (auto v = clsid.queryString(L"", ExpandSz::Expand)) m.pluginName = *v;
        if (auto v = clsid.queryString(L"Version", ExpandSz::Expand)) m.pluginVersion = *v;
        if (auto v = clsid.queryString(L"ProgID", ExpandSz::Expand)) m.pluginProgId = *v;

        RegKey server;
        if (server.open(HKEY_CLASSES_ROOT, L"CLSID\\" + m.clsid + L"\\InProcServer32"))
            if (auto v = server.queryString(L"", ExpandSz::Expand)) m.pluginFile = *v;

        // Version and ProgID also appear as subkeys whose default value holds the text.
        if (m.pluginVersion.empty())
        {
            RegKey ver;
            if (ver.open(HKEY_CLASSES_ROOT, L"CLSID\\" + m.clsid + L"\\Version"))
                if (auto v = ver.queryString(L"", ExpandSz::Expand)) m.pluginVersion = *v;
        }
        if (m.pluginProgId.empty())
        {
            RegKey pid;
            if (pid.open(HKEY_CLASSES_ROOT, L"CLSID\\" + m.clsid + L"\\ProgID"))
                if (auto v = pid.queryString(L"", ExpandSz::Expand)) m.pluginProgId = *v;
        }
    }

    // sub_401614: extension -> its default ProgID -> HKCR\<progid> for EditFlags,
    // shell\open\command and DefaultIcon.
    void enrichFromExtension(MimeType& m)
    {
        m.fileDialog = true;
        if (m.extension.empty()) return;

        RegKey ext;
        if (!ext.open(HKEY_CLASSES_ROOT, m.extension)) return;
        std::wstring progId;
        if (auto v = ext.queryString(L"", ExpandSz::Expand)) progId = *v;
        if (progId.empty()) return;

        RegKey prog;
        if (!prog.open(HKEY_CLASSES_ROOT, progId)) return;

        if (auto flags = prog.queryDword(L"EditFlags", DwordFrom::DwordOrBinary))
            if (*flags & FTA_OpenIsSafe) m.fileDialog = false;

        RegKey cmd;
        if (cmd.open(HKEY_CLASSES_ROOT, progId + L"\\shell\\open\\command"))
            if (auto v = cmd.queryString(L"", ExpandSz::Expand)) m.openCommand = *v;

        RegKey icon;
        if (icon.open(HKEY_CLASSES_ROOT, progId + L"\\DefaultIcon"))
            if (auto v = icon.queryString(L"", ExpandSz::Expand)) m.defaultIcon = *v;
    }
}

rews::ScanResult<MimeType> EnumerateMimeTypes()
{
    rews::ScanResult<MimeType> result;

    HKEY raw = nullptr;
    const LSTATUS openStatus = ::RegOpenKeyExW(HKEY_CLASSES_ROOT, kContentTypeDb, 0, KEY_READ, &raw);
    if (openStatus != ERROR_SUCCESS)
    {
        result.FailWin32(static_cast<DWORD>(openStatus), L"HKCR\\MIME\\Database\\Content Type");
        return result;
    }
    RegKey db;
    db.adopt(raw);

    // A key name is at most 255 characters, so the buffer always fits. Any status
    // other than the normal end of the list is reported, with the rows read so far.
    for (DWORD i = 0;; ++i)
    {
        wchar_t name[256] = {};
        DWORD cch = static_cast<DWORD>(std::size(name));
        const LSTATUS st = ::RegEnumKeyExW(db.get(), i, name, &cch, nullptr, nullptr, nullptr, nullptr);
        if (st == ERROR_NO_MORE_ITEMS)
            break;
        if (st != ERROR_SUCCESS)
        {
            result.FailWin32(static_cast<DWORD>(st), L"HKCR\\MIME\\Database\\Content Type");
            break;
        }

        RegKey type;
        if (!type.open(db.get(), std::wstring(name, cch)))
            continue;

        MimeType m;
        m.contentType.assign(name, cch);
        if (auto v = type.queryString(L"Extension", ExpandSz::Expand)) m.extension = *v;
        if (auto v = type.queryString(L"CLSID", ExpandSz::Expand)) m.clsid = *v;

        enrichFromClsid(m);
        enrichFromExtension(m);

        result.items.push_back(std::move(m));
    }

    return result;
}
