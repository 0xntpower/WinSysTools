// Export.h -- the save formats behind File>Save and the /s* command-line switches.
#pragma once
#include "MimeType.h"
#include <string>
#include <vector>

enum class ExportFormat
{
    Text,           // /stext    -- "Title : Value" blocks
    Tab,            // /stab     -- tab-delimited, no header row
    Tabular,        // /stabular -- fixed-width columns
    HtmlHorizontal, // /shtml    -- one table, one row per item
    HtmlVertical,   // /sverhtml -- one small table per item
};

// Build the report text for the given items over the visible column indices.
std::wstring BuildReport(const std::vector<MimeType>& items,
                         const std::vector<int>& columns,
                         ExportFormat format);

// The bytes a report file holds: the report in the ANSI code page, as the ANSI
// original writes it.
[[nodiscard]] std::string EncodeReport(const std::vector<MimeType>& items,
                                       const std::vector<int>& columns,
                                       ExportFormat format);

// Write a report to a file in the ANSI code page. Returns false on I/O failure.
[[nodiscard]] bool WriteReport(const std::wstring& path,
                 const std::vector<MimeType>& items,
                 const std::vector<int>& columns,
                 ExportFormat format);

// The same into an open file, for a report made with rews::CreateTempReport.
[[nodiscard]] bool WriteReport(void* file,
                               const std::vector<MimeType>& items,
                               const std::vector<int>& columns,
                               ExportFormat format);

// Map a command-line switch such as L"/shtml" to a format. Returns false if unknown.
[[nodiscard]] bool FormatFromSwitch(const std::wstring& sw, ExportFormat& out);
