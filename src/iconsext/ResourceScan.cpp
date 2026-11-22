// ResourceScan.cpp -- see ResourceScan.h.
#include "ResourceScan.h"
#include "GroupDir.h"
#include "../common/UniqueHandle.h"
#include <tlhelp32.h>
#include <iterator>

namespace
{
    constexpr DWORD kIconFormatVersion = 0x00030000;   // the only version CreateIconFromResourceEx takes

    // Context threaded through EnumResourceNames as its LONG_PTR parameter.
    struct EnumCtx
    {
        IconScanner* scanner;
        HMODULE      hModule;
        const std::wstring* file;
        bool         cursor;
    };

    BOOL CALLBACK enumProc(HMODULE, LPCWSTR type, LPWSTR name, LONG_PTR param)
    {
        auto* ctx = reinterpret_cast<EnumCtx*>(param);
        IconScanner& s = *ctx->scanner;

        const GroupDir grp(LockResourceBytes(ctx->hModule, name, type));
        if (!grp.valid()) return TRUE;

        const ScanOptions& o = s.options;
        if (o.filterSize || o.filterColor)
        {
            int w = o.filterSize ? o.width : 0;
            int h = o.filterSize ? o.height : 0;
            int b = o.filterColor ? o.colorBits : 0;
            if (!grp.Matches(w, h, b)) return TRUE;   // sub_401610
        }

        IconEntry e;
        e.isCursor = ctx->cursor;
        e.filename = *ctx->file;
        if (IS_INTRESOURCE(name))
            e.resId = static_cast<int>(reinterpret_cast<ULONG_PTR>(name));
        else
            e.resName = name;

        e.images = grp.count();
        e.totalSize = grp.TotalSize();

        if (s.visit && !s.visit(ctx->hModule, e)) return TRUE;
        s.results.push_back(std::move(e));
        return TRUE;
    }
}

void IconScanner::enumModule(HMODULE hModule, const std::wstring& file)
{
    EnumCtx ctx{ this, hModule, &file, false };
    if (options.icons)
        EnumResourceNamesW(hModule, RT_GROUP_ICON, enumProc, reinterpret_cast<LONG_PTR>(&ctx));
    ctx.cursor = true;
    if (options.cursors)
        EnumResourceNamesW(hModule, RT_GROUP_CURSOR, enumProc, reinterpret_cast<LONG_PTR>(&ctx));
}

void IconScanner::scanFile(const std::wstring& file)
{
    const rews::UniqueModule hModule(LoadLibraryExW(file.c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE));
    if (!hModule) return;
    enumModule(hModule.get(), file);
}

void IconScanner::scanPath(const std::wstring& path)
{
    std::wstring p = path;
    // A '%' means the path still holds environment strings (sub_405015).
    if (p.find(L'%') != std::wstring::npos)
    {
        // The result is used only when it fits, terminator included (S-L17).
        wchar_t buf[1024] = {};
        const DWORD n = ExpandEnvironmentStringsW(p.c_str(), buf, static_cast<DWORD>(std::size(buf)));
        if (n != 0 && n <= std::size(buf)) p = buf;
    }
    // A bare directory is expanded to "\\*.*" (sub_4051F2 tail).
    DWORD attr = GetFileAttributesW(p.c_str());
    if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY))
    {
        if (!p.empty() && p.back() != L'\\') p.push_back(L'\\');
        p += L"*.*";
    }
    scanWildcard(p);
}

void IconScanner::scanWildcard(const std::wstring& wildcard)
{
    if (cancelled()) return;

    size_t slash = wildcard.find_last_of(L"\\/");
    std::wstring dir = slash == std::wstring::npos ? std::wstring() : wildcard.substr(0, slash + 1);
    std::wstring pattern = slash == std::wstring::npos ? wildcard : wildcard.substr(slash + 1);

    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW(wildcard.c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE)
    {
        do
        {
            if (cancelled()) break;
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
                scanFile(dir + fd.cFileName);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }

    if (!options.subdirs || cancelled()) return;

    HANDLE hd = FindFirstFileW((dir + L"*.*").c_str(), &fd);
    if (hd == INVALID_HANDLE_VALUE) return;
    do
    {
        if (cancelled()) break;
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && fd.cFileName[0] != L'.')
            scanWildcard(dir + fd.cFileName + L"\\" + pattern);
    } while (FindNextFileW(hd, &fd));
    FindClose(hd);
}

void IconScanner::scanProcess(DWORD pid)
{
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, pid);
    if (snap == INVALID_HANDLE_VALUE) return;
    MODULEENTRY32W me{ sizeof(me) };
    if (Module32FirstW(snap, &me))
    {
        do
        {
            if (cancelled()) break;
            scanFile(me.szExePath);
        } while (Module32NextW(snap, &me));
    }
    CloseHandle(snap);
}

HICON ExtractGroupIcon(HMODULE hModule, const wchar_t* name, bool cursor, int cx, int cy)
{
    const wchar_t* grpType = cursor ? RT_GROUP_CURSOR : RT_GROUP_ICON;
    const wchar_t* memType = cursor ? RT_CURSOR : RT_ICON;

    const GroupDir grp(LockResourceBytes(hModule, name, grpType));
    if (grp.count() == 0) return nullptr;

    // LookupIconIdFromDirectoryEx takes no size, so it gets a copy holding only
    // the entries that fit. fIcon is TRUE even for cursors (sub_401599).
    std::vector<BYTE> dir = grp.BoundedCopy();
    const int id = LookupIconIdFromDirectoryEx(dir.data(), TRUE, cx, cy, LR_DEFAULTCOLOR);
    const auto mem = LockResourceBytes(hModule, MAKEINTRESOURCEW(id), memType);
    if (!mem || mem->Size() == 0) return nullptr;

    // CreateIconFromResourceEx takes the size and checks the image against it.
    const auto bytes = mem->Bytes();
    return CreateIconFromResourceEx(reinterpret_cast<PBYTE>(const_cast<std::byte*>(bytes.data())),
                                    static_cast<DWORD>(bytes.size()), cursor ? FALSE : TRUE,
                                    kIconFormatVersion, cx, cy, LR_DEFAULTCOLOR);
}
