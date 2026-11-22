// CredFile.cpp -- Credentials file parsing and DPAPI decode.
#include "CredFile.h"
#include "resource.h"
#include "../common/ByteReader.h"
#include "../common/UniqueHandle.h"
#include <windows.h>
#include <dpapi.h>
#include <cstring>
#include <string>
#include <vector>

#pragma comment(lib, "crypt32.lib")

namespace
{
    // DPAPI provider GUID df9d8cd0-1501-11d1-8c7a-00c04fc297eb, little-endian bytes.
    const BYTE kDpapiProvider[16] = {0xD0, 0x8C, 0x9D, 0xDF, 0x01, 0x15, 0xD1, 0x11,
                                     0x8C, 0x7A, 0x00, 0xC0, 0x4F, 0xC2, 0x97, 0xEB};

    // sub_140019598 drops a file of 0x50 bytes or less, sub_1400193B8 a plaintext of 0x10 or less.
    constexpr size_t kMinFileBytes = 0x50;
    constexpr size_t kMinPlainBytes = 0x10;
    constexpr size_t kVistaHeaderBytes = 0x34;
    constexpr size_t kXpEntryGap = 16;

    std::wstring loadStr(UINT id)
    {
        wchar_t buf[256]{};
        ::LoadStringW(::GetModuleHandleW(nullptr), id, buf, 256);
        return buf;
    }

    DWORD rd32(const rews::ByteReader& r, size_t off)
    {
        return r.At<DWORD>(off).value_or(0);
    }

    long long fileTimeToLL(FILETIME ft)
    {
        return (static_cast<long long>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
    }

    std::wstring formatFileTime(long long ll, bool gmt)
    {
        if (ll == 0)
        {
            return L"";
        }
        FILETIME ft{static_cast<DWORD>(ll & 0xFFFFFFFF), static_cast<DWORD>((ll >> 32) & 0xFFFFFFFF)};
        FILETIME shown = ft;
        if (!gmt && !::FileTimeToLocalFileTime(&ft, &shown))
        {
            shown = ft; // as before: an unconvertible time shows as stored
        }
        SYSTEMTIME st{};
        if (!::FileTimeToSystemTime(&shown, &st))
        {
            return L"";
        }
        wchar_t date[64]{}, time[64]{};
        ::GetDateFormatW(LOCALE_USER_DEFAULT, DATE_SHORTDATE, &st, nullptr, date, 64);
        ::GetTimeFormatW(LOCALE_USER_DEFAULT, 0, &st, nullptr, time, 64);
        return std::wstring(date) + L" " + time;
    }

    // A length-prefixed unicode string -- DWORD byte length, then the bytes. A
    // length that runs past the buffer poisons the cursor, so every later field
    // reads empty too.
    std::wstring readLpwstr(const rews::ByteReader& r, size_t& cursor)
    {
        const std::optional<DWORD> len = r.At<DWORD>(cursor);
        if (!len)
        {
            cursor = r.Size() + 1;
            return L"";
        }
        cursor += sizeof(DWORD);
        if (*len == 0)
        {
            return L"";
        }
        const auto bytes = r.Slice(cursor, *len);
        if (!bytes)
        {
            cursor = r.Size() + 1;
            return L"";
        }
        cursor += *len;
        std::wstring s(*len / sizeof(wchar_t), L'\0');
        std::memcpy(s.data(), bytes->data(), s.size() * sizeof(wchar_t));
        if (!s.empty() && s.back() == L'\0')
        {
            s.pop_back();
        }
        return s;
    }

    // The credential blob holds the password, usually UTF-16 but sometimes ASCII
    // (the v1.12 fix). Treat it as UTF-16 when a high byte is zero, else ANSI.
    std::wstring passwordFromBlob(std::span<const std::byte> blob)
    {
        const auto* p = reinterpret_cast<const BYTE*>(blob.data());
        const size_t n = blob.size();
        if (n == 0)
        {
            return L"";
        }
        if (n >= 2 && (n % 2) == 0)
        {
            bool utf16 = false;
            for (size_t i = 1; i < n; i += 2)
            {
                if (p[i] == 0)
                {
                    utf16 = true;
                    break;
                }
            }
            if (utf16)
            {
                std::wstring s(n / 2, L'\0');
                std::memcpy(s.data(), p, s.size() * sizeof(wchar_t));
                const size_t z = s.find(L'\0');
                if (z != std::wstring::npos)
                {
                    s.resize(z);
                }
                return s;
            }
        }
        const int wn = ::MultiByteToWideChar(CP_ACP, 0, reinterpret_cast<const char*>(p), static_cast<int>(n), nullptr, 0);
        if (wn <= 0)
        {
            return L"";
        }
        std::wstring w(static_cast<size_t>(wn), L'\0');
        if (::MultiByteToWideChar(CP_ACP, 0, reinterpret_cast<const char*>(p), static_cast<int>(n), w.data(), wn) != wn)
        {
            return L"";
        }
        const size_t z = w.find(L'\0');
        if (z != std::wstring::npos)
        {
            w.resize(z);
        }
        return w;
    }

    std::wstring entryTypeName(DWORD type)
    {
        if (type >= 1 && type <= 6)
        {
            return loadStr(IDS_TYPE_BASE + type);
        }
        return std::to_wstring(type);
    }

    std::wstring persistName(DWORD persist)
    {
        if (persist >= 1 && persist <= 3)
        {
            return loadStr(IDS_PERSIST_BASE + persist);
        }
        return std::to_wstring(persist);
    }

    std::wstring fileNameOf(const std::wstring& path)
    {
        size_t slash = path.find_last_of(L"\\/");
        return slash == std::wstring::npos ? path : path.substr(slash + 1);
    }

    // Reads the whole file in one call. A file over kMaxCredFileBytes is not a
    // Credentials file and is skipped before anything is read (error stays 0).
    bool readWholeFile(const std::wstring& path, std::vector<BYTE>& out, FILETIME& created, FILETIME& modified,
                       long long& size, DWORD& error)
    {
        error = 0;
        const rews::UniqueFile h{::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                               OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)};
        if (!h)
        {
            error = ::GetLastError();
            return false;
        }
        LARGE_INTEGER li{};
        if (!::GetFileSizeEx(h.get(), &li) || !::GetFileTime(h.get(), &created, nullptr, &modified))
        {
            error = ::GetLastError();
            return false;
        }
        if (li.QuadPart < 0 || li.QuadPart > kMaxCredFileBytes)
        {
            return false;
        }
        size = li.QuadPart;
        out.resize(static_cast<size_t>(li.QuadPart));
        DWORD got = 0;
        if (!out.empty() && (!::ReadFile(h.get(), out.data(), static_cast<DWORD>(out.size()), &got, nullptr) || got != out.size()))
        {
            error = ::GetLastError();
            return false;
        }
        return true;
    }

    // Wipes a plaintext buffer before it is freed (S-L38).
    void wipe(std::vector<BYTE>& v) noexcept
    {
        if (!v.empty())
        {
            ::SecureZeroMemory(v.data(), v.size());
        }
        v.clear();
    }
} // namespace

void RenderTimes(CredRecord& rec, bool gmt)
{
    rec.cells[3] = formatFileTime(rec.modifiedKey, gmt);
    rec.cells[11] = formatFileTime(rec.fileModifiedKey, gmt);
    rec.cells[12] = formatFileTime(rec.fileCreatedKey, gmt);
}

int LocateDpapiBlob(const BYTE* data, size_t size)
{
    const rews::ByteReader r(data, size);
    for (int off = 0; off < 16; ++off)
    {
        const auto guid = r.Slice(static_cast<size_t>(off) + 4, sizeof(kDpapiProvider));
        if (!guid)
        {
            break;
        }
        if (std::memcmp(guid->data(), kDpapiProvider, sizeof(kDpapiProvider)) == 0)
        {
            return off;
        }
    }
    return -1;
}

bool ParseVistaEntry(const BYTE* plain, size_t size, const DisplayOptions& disp, CredRecord& rec)
{
    const rews::ByteReader r(plain, size);
    if (r.Size() < kVistaHeaderBytes)
    {
        return false;
    }

    const DWORD type = rd32(r, 0x0C);
    const long long lastWritten = static_cast<long long>(rd32(r, 0x14)) | (static_cast<long long>(rd32(r, 0x18)) << 32);
    const DWORD persist = rd32(r, 0x20);

    size_t cursor = 0x30;
    const std::wstring target = readLpwstr(r, cursor);   // Entry Name
    static_cast<void>(readLpwstr(r, cursor));             // TargetAlias
    static_cast<void>(readLpwstr(r, cursor));             // Comment
    static_cast<void>(readLpwstr(r, cursor));             // UnkData
    const std::wstring userName = readLpwstr(r, cursor); // User Name

    std::wstring password;
    if (const std::optional<DWORD> blobSize = r.At<DWORD>(cursor))
    {
        if (const auto blob = r.Slice(cursor + sizeof(DWORD), *blobSize))
        {
            password = passwordFromBlob(*blob);
        }
    }

    rec.cells[3] = formatFileTime(lastWritten, disp.showTimeInGmt); // Modified Time
    rec.cells[4] = entryTypeName(type);                             // Entry Type
    rec.cells[5] = persistName(persist);                            // Persist
    rec.cells[6] = target;                                          // Entry Name
    rec.cells[7] = userName;                                        // User Name
    rec.cells[8] = password;                                        // Password
    rec.modifiedKey = lastWritten;
    rec.decryptedSize = static_cast<long long>(size);
    rec.cells[2] = std::to_wstring(size); // Decrypted Size
    return true;
}

std::vector<CredRecord> ParsePlaintext(const std::vector<BYTE>& plain, const DisplayOptions& disp, bool& xp)
{
    std::vector<CredRecord> out;
    const rews::ByteReader r(plain.data(), plain.size());
    xp = rd32(r, 0) == 1 && r.Size() >= sizeof(DWORD);
    if (xp)
    {
        // XP -- several entries, each prefixed, advancing by the entry size plus 16.
        size_t cursor = 8;
        while (cursor < r.Size() && r.Size() - cursor > sizeof(DWORD))
        {
            const size_t entrySize = rd32(r, cursor);
            const auto entry = r.Slice(cursor, entrySize);
            if (entrySize == 0 || !entry)
            {
                break;
            }
            CredRecord rec;
            const auto* p = reinterpret_cast<const BYTE*>(entry->data());
            if (ParseVistaEntry(p, entrySize, disp, rec))
            {
                rec.plain.assign(p, p + entrySize);
                out.push_back(std::move(rec));
            }
            cursor += entrySize + kXpEntryGap;
        }
    }
    else
    {
        CredRecord rec;
        if (ParseVistaEntry(plain.data(), plain.size(), disp, rec))
        {
            rec.plain = plain;
            out.push_back(std::move(rec));
        }
    }
    return out;
}

namespace
{
    // Decrypt a DPAPI blob with the running system's key. The original passes no
    // flags (sub_140018D58). UI_FORBIDDEN makes a blob that wants a prompt fail
    // instead of raising one. The output is wiped before it is freed.
    bool decryptBlob(const BYTE* blob, size_t size, std::vector<BYTE>& out)
    {
        DATA_BLOB in{static_cast<DWORD>(size), const_cast<BYTE*>(blob)};
        DATA_BLOB res{};
        if (!::CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &res))
        {
            return false;
        }
        if (res.pbData != nullptr)
        {
            out.assign(res.pbData, res.pbData + res.cbData);
            ::SecureZeroMemory(res.pbData, res.cbData);
            ::LocalFree(res.pbData);
        }
        return true;
    }

    void fillFileColumns(CredRecord& rec, const std::wstring& path, long long fileSize, FILETIME created,
                         FILETIME modified, bool xp, bool gmt)
    {
        rec.cells[0] = fileNameOf(path);           // Filename
        rec.cells[1] = loadStr(xp ? 551 : 552);    // Version
        rec.cells[9] = path;                       // Full Path
        rec.cells[10] = std::to_wstring(fileSize); // File Size
        rec.fileSize = fileSize;
        rec.fileCreatedKey = fileTimeToLL(created);
        rec.fileModifiedKey = fileTimeToLL(modified);
        rec.cells[11] = formatFileTime(rec.fileModifiedKey, gmt); // File Modified Time
        rec.cells[12] = formatFileTime(rec.fileCreatedKey, gmt);  // File Created Time
    }
} // namespace

int DecodeFile(const std::wstring& path, const DecodeRequest& req, std::vector<CredRecord>& out, DWORD* readError)
{
    std::vector<BYTE> raw;
    FILETIME created{}, modified{};
    long long fileSize = 0;
    DWORD error = 0;
    const bool read = readWholeFile(path, raw, created, modified, fileSize, error);
    if (readError != nullptr)
    {
        *readError = error;
    }
    if (!read || raw.size() <= kMinFileBytes)
    {
        return 0;
    }

    const int blobOff = LocateDpapiBlob(raw.data(), raw.size());
    if (blobOff < 0)
    {
        return 0;
    }

    std::vector<BYTE> plain;
    if (!decryptBlob(raw.data() + blobOff, raw.size() - static_cast<size_t>(blobOff), plain) || plain.size() <= kMinPlainBytes)
    {
        wipe(plain);
        return 0;
    }

    bool xp = false;
    std::vector<CredRecord> recs = ParsePlaintext(plain, req.display, xp);
    wipe(plain);
    for (CredRecord& rec : recs)
    {
        fillFileColumns(rec, path, fileSize, created, modified, xp, req.display.showTimeInGmt);
        out.push_back(std::move(rec));
    }
    return static_cast<int>(recs.size());
}

rews::ScanResult<CredRecord> DecodeFolders(const DecodeRequest& req, rews::CancelToken stop)
{
    rews::ScanResult<CredRecord> result;
    for (const std::wstring& folder : req.credFolders)
    {
        if (folder.empty() || stop.stop_requested())
        {
            continue;
        }
        std::wstring spec = folder;
        if (spec.back() != L'\\' && spec.back() != L'/')
        {
            spec += L"\\";
        }
        const std::wstring pattern = spec + L"*";
        WIN32_FIND_DATAW fd{};
        HANDLE h = ::FindFirstFileW(pattern.c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE)
        {
            // A folder that does not exist is normal (each source lists several).
            const DWORD e = ::GetLastError();
            if (e != ERROR_FILE_NOT_FOUND && e != ERROR_PATH_NOT_FOUND)
            {
                result.FailWin32(e, folder);
            }
            continue;
        }
        do
        {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            {
                continue;
            }
            // The find data already gives the size, so an oversize file is never opened.
            const unsigned long long size = (static_cast<unsigned long long>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
            if (size > static_cast<unsigned long long>(kMaxCredFileBytes))
            {
                continue;
            }
            DWORD readError = 0;
            static_cast<void>(DecodeFile(spec + fd.cFileName, req, result.items, &readError));
            if (readError != 0)
            {
                result.FailWin32(readError, spec + fd.cFileName);
            }
        } while (!stop.stop_requested() && ::FindNextFileW(h, &fd));
        ::FindClose(h);
    }
    return result;
}

bool CredSelfTest(std::wstring& detail)
{
    // Build a synthetic decrypted Vista CREDENTIAL structure with known,
    // non-secret values and confirm every decoded column. No real credential
    // is read, written or displayed.
    auto putW = [](std::vector<BYTE>& b, const std::wstring& s)
    {
        DWORD bytes = static_cast<DWORD>(s.size() * sizeof(wchar_t));
        b.push_back(static_cast<BYTE>(bytes & 0xFF));
        b.push_back(static_cast<BYTE>((bytes >> 8) & 0xFF));
        b.push_back(static_cast<BYTE>((bytes >> 16) & 0xFF));
        b.push_back(static_cast<BYTE>((bytes >> 24) & 0xFF));
        const BYTE* p = reinterpret_cast<const BYTE*>(s.data());
        b.insert(b.end(), p, p + bytes);
    };
    auto put32 = [](std::vector<BYTE>& b, DWORD v)
    {
        b.push_back(static_cast<BYTE>(v & 0xFF));
        b.push_back(static_cast<BYTE>((v >> 8) & 0xFF));
        b.push_back(static_cast<BYTE>((v >> 16) & 0xFF));
        b.push_back(static_cast<BYTE>((v >> 24) & 0xFF));
    };

    const long long knownTime = 0x01D9A1B2C3D4E5F6LL; // arbitrary fixed FILETIME
    std::vector<BYTE> blob;
    put32(blob, 0);                                                   // 0x00 credFlags
    put32(blob, 0);                                                   // 0x04 credSize
    put32(blob, 0);                                                   // 0x08 credUnk0
    put32(blob, 1);                                                   // 0x0C type = Generic
    put32(blob, 0);                                                   // 0x10 flags
    put32(blob, static_cast<DWORD>(knownTime & 0xFFFFFFFF));         // 0x14 lastWritten low
    put32(blob, static_cast<DWORD>((knownTime >> 32) & 0xFFFFFFFF)); // 0x18 lastWritten high
    put32(blob, 0);                                                   // 0x1C unk
    put32(blob, 2);                                                   // 0x20 persist = Local Machine
    put32(blob, 0);                                                   // 0x24 attributeCount
    put32(blob, 0);                                                   // 0x28 unk0
    put32(blob, 0);                                                   // 0x2C unk1
    putW(blob, L"SelfTestEntry");                                     // Target -> Entry Name
    putW(blob, L"");                                                  // TargetAlias
    putW(blob, L"");                                                  // Comment
    putW(blob, L"");                                                  // UnkData
    putW(blob, L"SelfTestUser");                                      // UserName
    std::wstring pw = L"SyntheticPass123";                            // synthetic, not a real secret
    put32(blob, static_cast<DWORD>(pw.size() * sizeof(wchar_t)));
    const BYTE* pwb = reinterpret_cast<const BYTE*>(pw.data());
    blob.insert(blob.end(), pwb, pwb + pw.size() * sizeof(wchar_t));

    DisplayOptions disp;
    CredRecord rec;
    bool ok = ParseVistaEntry(blob.data(), blob.size(), disp, rec);
    ok = ok && rec.cells[4] == L"Generic" && rec.cells[5] == L"Local Machine" && rec.cells[6] == L"SelfTestEntry" &&
         rec.cells[7] == L"SelfTestUser" && rec.cells[8] == L"SyntheticPass123" && rec.modifiedKey == knownTime;

    // Also confirm the DPAPI blob locator finds a provider GUID past a header.
    std::vector<BYTE> fileBytes = {1, 0, 0, 0, 0x20, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0};
    fileBytes.insert(fileBytes.end(), kDpapiProvider, kDpapiProvider + 16);
    bool locOk = LocateDpapiBlob(fileBytes.data(), fileBytes.size()) == 12;

    detail = (ok && locOk) ? L"self-check passed" : L"self-check FAILED";
    return ok && locOk;
}
