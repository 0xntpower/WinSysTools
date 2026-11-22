// IconSave.cpp -- see IconSave.h. The GRPICONDIR -> ICONDIR conversion below is a
// clean rewrite of sub_401807, confirmed line-for-line by IDA Hex-Rays and by
// rea/Ghidra. Layouts (fields comma-separated, byte sizes in parentheses):
//   GRPICONDIR = reserved(2), type(2), count(2), then GRPICONDIRENTRY[count]
//   GRPICONDIRENTRY (14) = w(1), h(1), colorCount(1), reserved(1), planes(2),
//                          bitCount(2), bytesInRes(4), id(2)
//   ICONDIR = reserved(2), type(2), count(2), then ICONDIRENTRY[count]
//   ICONDIRENTRY (16) = w(1), h(1), colorCount(1), reserved(1), planes(2),
//                       bitCount(2), bytesInRes(4), imageOffset(4)
// Input is any PE the user points at. Counts and sizes from RT_GROUP_ICON and the
// member sizes are untrusted and are checked against SizeofResource (GroupDir.h).
#include "IconSave.h"
#include "GroupDir.h"
#include "../common/FileOut.h"
#include "../common/UniqueHandle.h"
#include <cstring>
#include <unordered_map>

namespace
{
    // A cursor's RT_CURSOR member begins with a 4-byte hotspot (two WORDs) that is
    // not part of the written .cur image data.
    constexpr DWORD kHotspotBytes = 4;
    constexpr int kMaxNameTries = 1000;   // sub_405646 gives up after 1000 names

    template <class T> T read(const BYTE* p) { T v; memcpy(&v, p, sizeof(T)); return v; }
    template <class T> void write(BYTE* p, T v) { memcpy(p, &v, sizeof(T)); }

    // A string resource name is any UTF-16 text. Characters that cannot appear in
    // a file name, path separators included, become '_' (S-L16).
    std::wstring safeName(const std::wstring& name)
    {
        std::wstring out = name;
        for (wchar_t& c : out)
            if (c < 0x20 || wcschr(L"\\/:*?\"<>|", c) != nullptr) c = L'_';
        return out;
    }

    // sub_405646 builds <base>_<id><ext>, colliding as <base>_<n>_<id><ext>.
    struct NameParts
    {
        std::wstring base;
        std::wstring id;
        const wchar_t* ext;
    };

    NameParts nameParts(const IconEntry& e, bool asCur)
    {
        // Basename with everything from the first '.' dropped (sub_402815 '.' -> NUL).
        std::wstring base = IconEntry::baseName(e.filename);
        if (auto dot = base.find(L'.'); dot != std::wstring::npos) base.erase(dot);
        std::wstring id = e.resName.empty() ? std::to_wstring(e.resId) : safeName(e.resName);
        return { std::move(base), std::move(id), asCur ? L".cur" : L".ico" };
    }
}

bool WriteIconToFile(HANDLE hFile, HMODULE hModule, const wchar_t* resName,
                     bool srcIsCursor, int outType)
{
    const wchar_t* grpType = srcIsCursor ? RT_GROUP_CURSOR : RT_GROUP_ICON;
    const wchar_t* memType = srcIsCursor ? RT_CURSOR : RT_ICON;

    const GroupDir grp(LockResourceBytes(hModule, resName, grpType));
    const WORD count = grp.count();
    if (count == 0) return false;

    const DWORD headerSize = 6u + 16u * count;        // ICONDIR + ICONDIRENTRY[count]
    std::vector<BYTE> dir(headerSize, 0);
    write<WORD>(&dir[0], 0);                           // reserved
    write<WORD>(&dir[2], static_cast<WORD>(outType));  // 1 = icon, 2 = cursor
    write<WORD>(&dir[4], count);

    DWORD running = 0;
    for (WORD i = 0; i < count; ++i)
    {
        BYTE* e = &dir[6 + 16u * i];
        memcpy(e, grp.Entry(i).data(), 12);            // through bytesInRes

        if (srcIsCursor)
        {
            // GRPCURSORDIRENTRY stores WORD width / WORD height. The .cur entry
            // keeps the low byte of width and half the low byte of height, and the
            // image is 4 bytes shorter (the hotspot is stripped from the member).
            e[0] = grp.Field<BYTE>(i, 0);
            e[1] = static_cast<BYTE>(grp.Field<BYTE>(i, 2) >> 1);
            e[2] = 0;                                  // colorCount
            e[3] = 0;                                  // reserved
            write<DWORD>(e + 8, read<DWORD>(e + 8) - kHotspotBytes);

            if (outType == 2)                          // saving as .cur: carry the hotspot
            {
                const auto mem = LockResourceBytes(hModule, MAKEINTRESOURCEW(grp.MemberId(i)), RT_CURSOR);
                const auto hotX = mem ? mem->At<WORD>(0) : std::nullopt;
                const auto hotY = mem ? mem->At<WORD>(2) : std::nullopt;
                if (hotX && hotY)
                {
                    write<WORD>(e + 4, *hotX);         // hotspot X -> planes field
                    write<WORD>(e + 6, *hotY);         // hotspot Y -> bitCount field
                }
            }
        }

        write<DWORD>(e + 12, running + headerSize);    // imageOffset
        running += read<DWORD>(e + 8);
        if (srcIsCursor) running -= kHotspotBytes;     // mirrors the original's accumulator
    }

    // dir holds [ICONDIR header (6)][ICONDIRENTRY[count]] contiguously, which is the
    // exact on-disk directory. (The original split this into two writes because its
    // scratch buffer kept a 2-byte alignment gap that is never emitted.)
    if (!rews::WriteAll(hFile, dir.data(), dir.size())) return false;

    // Append each member image (RT_ICON / RT_CURSOR), stripping the cursor hotspot.
    // The original skipped a missing member and ignored short writes, so it reported
    // a cut file as saved. Here either one fails the save (Q-M13), and a cursor
    // member under 4 bytes is refused instead of wrapping the size (S-M1).
    for (WORD i = 0; i < count; ++i)
    {
        const auto mem = LockResourceBytes(hModule, MAKEINTRESOURCEW(grp.MemberId(i)), memType);
        if (!mem) return false;
        const auto image = srcIsCursor ? mem->From(kHotspotBytes) : mem->From(0);
        if (!image) return false;
        if (!rews::WriteAll(hFile, image->data(), image->size())) return false;
    }
    return true;
}

bool SaveIconToPath(const std::wstring& path, HMODULE hModule, const wchar_t* resName,
                    bool srcIsCursor, int outType)
{
    // CREATE_NEW: BuildSavePath picked a free name, so a file that appeared there
    // since is never overwritten (S-L16).
    bool ok = false;
    {
        const rews::UniqueFile file(CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr,
                                                CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
        if (!file) return false;
        ok = WriteIconToFile(file.get(), hModule, resName, srcIsCursor, outType);
    }
    // The file is ours (CREATE_NEW), so a failed save leaves no cut icon behind.
    if (!ok) DeleteFileW(path.c_str());
    return ok;
}

std::wstring BuildSavePath(const std::wstring& folder, const IconEntry& e, bool asCur)
{
    int first = 0;
    return BuildSavePath(folder, e, asCur, first);
}

std::wstring BuildSavePath(const std::wstring& folder, const IconEntry& e, bool asCur, int& next)
{
    const NameParts parts = nameParts(e, asCur);
    const std::wstring& base = parts.base;
    const std::wstring& id = parts.id;
    const wchar_t* ext = parts.ext;

    std::wstring dir = folder;
    if (!dir.empty() && dir.back() != L'\\' && dir.back() != L'/') dir.push_back(L'\\');

    // next starts where the last search for the same name ended, since every
    // earlier candidate was taken then. A first call passes 0 (N-L7).
    for (int n = next; n < kMaxNameTries; ++n)
    {
        std::wstring name = n == 0
            ? base + L"_" + id + ext
            : base + L"_" + std::to_wstring(n) + L"_" + id + ext;
        std::wstring full = dir + name;
        if (GetFileAttributesW(full.c_str()) == INVALID_FILE_ATTRIBUTES)
        {
            next = n + 1;
            return full;
        }
    }
    next = kMaxNameTries;
    return {};
}

SaveStats SaveEntries(const std::wstring& folder, const std::vector<IconEntry>& entries,
                      bool saveCursorsAsIco)
{
    SaveStats stats;
    rews::UniqueModule hModule;
    std::wstring loaded;
    // Where the name search for each output name stopped, so saving many icons
    // with one name probes each candidate once (N-L7).
    std::unordered_map<std::wstring, int> nextTry;

    for (const auto& e : entries)
    {
        const bool asCur = e.isCursor && !saveCursorsAsIco;
        const int outType = asCur ? 2 : 1;

        if (e.filename != loaded)
        {
            hModule.reset(LoadLibraryExW(e.filename.c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE));
            loaded = e.filename;
        }
        if (!hModule) { ++stats.failed; continue; }

        const NameParts parts = nameParts(e, asCur);
        int& next = nextTry[parts.base + L"_" + parts.id + parts.ext];
        std::wstring path = BuildSavePath(folder, e, asCur, next);
        if (path.empty() || !SaveIconToPath(path, hModule.get(), e.resourceId(), e.isCursor, outType))
            ++stats.failed;
        else
            ++stats.saved;
    }
    return stats;
}
