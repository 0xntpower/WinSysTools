// Export.h -- save and clipboard report building.
// The main window formats each visible column into cells, because the time
// column depends on live view options, and this layer only joins and writes the
// cells. Tab-delimited output mirrors the original Save, and CSV is offered too.
//
// Copy builds one string. Save streams row by row through the shared UTF-8
// writer (2B.D-M2), so a large history is never held twice in memory, and it
// reports whether every byte reached the file.
#pragma once
#include <windows.h>
#include <string>
#include <vector>
#include "../common/FileOut.h"
#include "../common/UniqueHandle.h"

struct Report
{
    std::vector<std::wstring> headers;
    std::vector<std::vector<std::wstring>> rows;
};

enum class ExportFormat
{
    Tab,
    Csv
};

inline std::wstring csvField(const std::wstring& s)
{
    bool quote = s.find_first_of(L",\"\r\n") != std::wstring::npos;
    if (!quote)
    {
        return s;
    }
    std::wstring out = L"\"";
    for (wchar_t c : s)
    {
        if (c == L'"')
        {
            out += L'"';
        }
        out += c;
    }
    out += L'"';
    return out;
}

// Append one row: the cells joined by the format's separator, then CRLF.
inline void AppendRow(std::wstring& out, const std::vector<std::wstring>& cells, ExportFormat fmt)
{
    const wchar_t sep = (fmt == ExportFormat::Csv) ? L',' : L'\t';
    for (size_t c = 0; c < cells.size(); ++c)
    {
        if (c)
        {
            out += sep;
        }
        out += fmt == ExportFormat::Csv ? csvField(cells[c]) : cells[c];
    }
    out += L"\r\n";
}

inline std::wstring BuildReport(const Report& rep, ExportFormat fmt, bool withHeader)
{
    std::wstring out;
    if (withHeader && !rep.headers.empty())
    {
        AppendRow(out, rep.headers, fmt);
    }
    for (const auto& row : rep.rows)
    {
        AppendRow(out, row, fmt);
    }
    return out;
}

// Write a UTF-8 file with a BOM: the header when asked for, then rowCount rows,
// each produced by rowAt(i) as a vector of cells. Returns false when the file
// cannot be created or any write falls short.
template <class RowAt>
[[nodiscard]] bool SaveReport(const std::wstring& path, const std::vector<std::wstring>& headers, size_t rowCount,
                              RowAt rowAt, ExportFormat fmt, bool withHeader)
{
    const rews::UniqueFile h(
        ::CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!h)
    {
        return false;
    }
    static const BYTE bom[3] = {0xEF, 0xBB, 0xBF};
    if (!rews::WriteAll(h.get(), bom, sizeof(bom)))
    {
        return false;
    }
    rews::Utf8FileWriter w(h.get());
    std::wstring line;
    if (withHeader && !headers.empty())
    {
        AppendRow(line, headers, fmt);
        w.Put(line);
    }
    for (size_t i = 0; i < rowCount && w.ok(); ++i)
    {
        line.clear();
        AppendRow(line, rowAt(i), fmt);
        w.Put(line);
    }
    return w.Finish();
}
