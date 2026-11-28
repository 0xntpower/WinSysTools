// ShadowCopyViewTests -- ShadowCopyView's copy-out and report writers.
//
// The copy-out runs against a plain folder standing in for a snapshot device
// path, so no shadow copy is needed or touched. The folder holds a file, a
// subfolder and a junction that points outside it (S-M13): the copy must take
// the file and the subfolder, skip the junction, and never replace a file that
// already exists at the destination. The hostile sentinels then go through the
// report formats. The original's framing was compared byte for byte on this
// machine's empty snapshot list (see analysis\ShadowCopyView.md).
#include <windows.h>
#include <winioctl.h>
#include <filesystem>
#include <string>
#include <vector>
#include "check.h"
#include "ExportChecks.h"
#include "TempDir.h"
#include "ShadowCopyView/Columns.h"
#include "ShadowCopyView/Export.h"
#include "ShadowCopyView/Records.h"
#include "ShadowCopyView/VssEnumerator.h"

namespace
{
    // A directory junction at link pointing at target, made with
    // FSCTL_SET_REPARSE_POINT so no tool or privilege is needed.
    bool MakeJunction(const std::wstring& link, const std::wstring& target)
    {
        if (!::CreateDirectoryW(link.c_str(), nullptr))
        {
            return false;
        }
        HANDLE h = ::CreateFileW(link.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                 FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        if (h == INVALID_HANDLE_VALUE)
        {
            return false;
        }
        const std::wstring sub = L"\\??\\" + target;
        const std::wstring print = target;
        std::vector<BYTE> buf(8 + 8 + (sub.size() + 1 + print.size() + 1) * sizeof(wchar_t), 0);
        auto put16 = [&](size_t off, size_t v) { buf[off] = static_cast<BYTE>(v & 0xFF); buf[off + 1] = static_cast<BYTE>(v >> 8); };
        const DWORD tag = IO_REPARSE_TAG_MOUNT_POINT;
        memcpy(buf.data(), &tag, 4);
        put16(4, buf.size() - 8);                              // ReparseDataLength
        put16(8, 0);                                           // SubstituteNameOffset
        put16(10, sub.size() * sizeof(wchar_t));               // SubstituteNameLength
        put16(12, (sub.size() + 1) * sizeof(wchar_t));         // PrintNameOffset
        put16(14, print.size() * sizeof(wchar_t));             // PrintNameLength
        memcpy(buf.data() + 16, sub.c_str(), sub.size() * sizeof(wchar_t));
        memcpy(buf.data() + 16 + (sub.size() + 1) * sizeof(wchar_t), print.c_str(), print.size() * sizeof(wchar_t));
        DWORD got = 0;
        const BOOL ok = ::DeviceIoControl(h, FSCTL_SET_REPARSE_POINT, buf.data(), static_cast<DWORD>(buf.size()),
                                          nullptr, 0, &got, nullptr);
        ::CloseHandle(h);
        return ok != FALSE;
    }

    bool Exists(const std::filesystem::path& p)
    {
        return ::GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES;
    }

    ExportRequest SnapRequest(const std::vector<SnapshotRecord>& rows)
    {
        ExportRequest r;
        r.colDefs = kSnapColumns;
        for (int i = 0; i < kSnapColumnCount; ++i) r.columns.push_back(i);
        r.rowCount = static_cast<int>(rows.size());
        r.cell = [&rows](int row, int col) { return rows[static_cast<size_t>(row)].column(col); };
        return r;
    }
}

int main()
{
    // ---- copy-out skips reparse points and never overwrites (S-M13)
    {
        rews::test::TempDir dir;
        CHECK(dir.ok());
        const auto snapRoot = dir.path() / L"snap";
        const auto outside = dir.path() / L"outside";
        const auto dest = dir.path() / L"dest";
        std::filesystem::create_directories(snapRoot / L"folder" / L"sub");
        std::filesystem::create_directories(outside);
        std::filesystem::create_directories(dest);
        CHECK(rews::test::WriteAll(snapRoot / L"folder" / L"a.txt", std::string_view("snapshot copy")));
        CHECK(rews::test::WriteAll(snapRoot / L"folder" / L"sub" / L"b.txt", std::string_view("nested")));
        CHECK(rews::test::WriteAll(outside / L"secret.txt", std::string_view("live volume")));
        const bool junction = MakeJunction((snapRoot / L"folder" / L"link").wstring(), outside.wstring());
        CHECK(junction);

        SnapshotRecord snap;
        snap.deviceObject = snapRoot.wstring();
        const int copied = CopyItemsFromSnapshot(snap, L"", {L"folder"}, dest.wstring());
        CHECK(copied == 2);
        CHECK(Exists(dest / L"folder" / L"a.txt"));
        CHECK(Exists(dest / L"folder" / L"sub" / L"b.txt"));
        CHECK(!Exists(dest / L"folder" / L"link"));
        CHECK(!Exists(dest / L"folder" / L"link" / L"secret.txt"));

        // A second copy of the same item goes under a numbered name, the first stays.
        CHECK(rews::test::WriteAll(dest / L"a.txt", std::string_view("keep me")));
        CHECK(CopyItemsFromSnapshot(snap, L"\\folder", {L"a.txt"}, dest.wstring()) == 1);
        CHECK(rews::test::ReadAll(dest / L"a.txt") == std::vector<unsigned char>({'k', 'e', 'e', 'p', ' ', 'm', 'e'}));
        CHECK(Exists(dest / L"a0001.txt"));

        // A junction named directly is skipped too.
        CHECK(CopyItemsFromSnapshot(snap, L"\\folder", {L"link"}, dest.wstring()) == 0);
        CHECK(!Exists(dest / L"link" / L"secret.txt"));
    }

    // ---- hostile sentinels through the report formats
    std::vector<SnapshotRecord> rows;
    for (const auto& h : rews::exports::kHostile)
    {
        SnapshotRecord r;
        for (auto& c : r.cells) c = h;
        rows.push_back(r);
    }
    const ExportRequest req = SnapRequest(rows);
    for (const ExportFormat f : {ExportFormat::HtmlHorizontal, ExportFormat::HtmlVertical, ExportFormat::Xml})
        CHECK(!rews::exports::HasRawMarkup(BuildReport(req, f)));
    {
        std::vector<SnapshotRecord> plain;
        for (const auto& h : rews::exports::kHostile)
        {
            if (h.find_first_of(L"\x01\x08\x1F") != std::wstring::npos) continue; // C0 cannot be XML 1.0 text
            SnapshotRecord r;
            for (auto& c : r.cells) c = h;
            plain.push_back(r);
        }
        std::wstring why;
        CHECK(rews::exports::XmlParsesStrictly(ReportBytes(SnapRequest(plain), ExportFormat::Xml), &why));
        if (!why.empty()) std::wprintf(L"  xml: %s\n", why.c_str());
    }

    // ---- encodings: CSV is UTF-8 with a BOM, the rest UTF-16LE with a BOM
    CHECK(ReportBytes(SnapRequest({}), ExportFormat::Comma).rfind("\xEF\xBB\xBF", 0) == 0);
    CHECK(ReportBytes(SnapRequest({}), ExportFormat::Text) == "\xFF\xFE");
    CHECK(!WriteReport(L"C:\\rews-missing-81329b51\\sub\\x.txt", SnapRequest(rows), ExportFormat::Text));

    // ---- the GMT switch re-renders from the stored time (N-M2)
    {
        FILETIME ft{};
        ft.dwLowDateTime = 0x2A3B4C5D;
        ft.dwHighDateTime = 0x01DB1234;
        CHECK(!FormatTimeCell(ft, true).empty());
        CHECK(FormatTimeCell(FILETIME{}, true).empty());
    }

    return rews::test::Report("ShadowCopyViewTests");
}
