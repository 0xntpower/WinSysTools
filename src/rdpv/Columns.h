// Columns.h -- the five RemoteDesktopPassView columns, titles and order exactly as
// recovered from the STRINGTABLE (1001 "Computer Name", 1002 "Domain",
// 1003 "User Name", 1004 "Password", 1005 "Filename").
#pragma once
#include <windows.h>
#include <commctrl.h>

struct ColumnDef
{
    const wchar_t* title;
    int            width;
    int            format;  // LVCFMT_*
};

// The default widths are the original's column table at 0x40B010 (file offset
// 0xA210, 36 bytes a column: index, mask 6, format 0, width, title string id,
// 0, 1, tabular width, 0): 140 for the first four, 320 for Filename.
inline constexpr ColumnDef kColumns[] = {
    { L"Computer Name", 140, LVCFMT_LEFT },  // string 1001 -> "full address"
    { L"Domain",        140, LVCFMT_LEFT },  // string 1002 -> "domain"
    { L"User Name",     140, LVCFMT_LEFT },  // string 1003 -> "username"
    { L"Password",      140, LVCFMT_LEFT },  // string 1004 -> recovered plaintext
    { L"Filename",      320, LVCFMT_LEFT },  // string 1005 -> source .rdp path
};

inline constexpr int kColumnCount = static_cast<int>(std::size(kColumns));
