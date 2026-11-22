// Export.h -- the save formats behind File>Save and the /s* command-line switches.
// Formats recovered from the STRINGTABLE (501-506) and the CLI strings
// (/stext /stab /stabular /shtml /sverhtml /sxml).
#pragma once
#include "RdpPassword.h"
#include <string>
#include <vector>

enum class ExportFormat
{
    Text,           // /stext    -- "Title : Value" blocks between ===== lines
    Tab,            // /stab     -- tab-delimited
    Tabular,        // /stabular -- fixed columns from the column table, no header
    HtmlHorizontal, // /shtml    -- one table, one row per item
    HtmlVertical,   // /sverhtml -- one small table per item
    Xml,            // /sxml     -- one <item> per record
};

// The report as text. Every cell is first narrowed to the ANSI code page and read
// back, so the text is exactly what EncodeReport writes.
std::wstring BuildReport(const std::vector<RdpPassword>& items,
                         const std::vector<int>& columns,
                         ExportFormat format);

// The report as the bytes the ANSI original writes: the ANSI code page, no BOM.
[[nodiscard]] std::string EncodeReport(const std::vector<RdpPassword>& items,
                                       const std::vector<int>& columns,
                                       ExportFormat format);

[[nodiscard]] bool WriteReport(const std::wstring& path,
                               const std::vector<RdpPassword>& items,
                               const std::vector<int>& columns,
                               ExportFormat format);

[[nodiscard]] bool FormatFromSwitch(const std::wstring& sw, ExportFormat& out);
