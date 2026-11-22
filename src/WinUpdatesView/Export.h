// Export.h -- save-report builders for the WinUpdatesView export formats.
#pragma once
#include "UpdateRecord.h"
#include <vector>
#include <string>

enum class ExportFormat
{
    Text,            // /stext
    Tab,             // /stab
    Csv,             // /scomma
    HtmlHorizontal,  // /shtml
    HtmlVertical,    // /sverhtml
    Xml,             // /sxml
    Json,            // /sjson
};

struct ExportOptions
{
    bool addHeaderLine = true;   // AddExportHeaderLine (CSV / tab-delimited)
    DisplayOptions display;      // ShowTimeInGMT etc.
};

// Build the report body as UTF-16 text.
[[nodiscard]] std::wstring BuildReport(const std::vector<UpdateRecord>& items,
                                       const std::vector<int>& columns,
                                       ExportFormat format,
                                       const ExportOptions& opt);

// The file bytes: UTF-8 with a BOM for CSV, UTF-16LE with a BOM for the rest.
[[nodiscard]] std::string ReportBytes(const std::vector<UpdateRecord>& items,
                                      const std::vector<int>& columns,
                                      ExportFormat format,
                                      const ExportOptions& opt);

// True for an http or https URL, the only values the Open URL commands hand to
// the shell (S-L19).
[[nodiscard]] inline bool IsWebUrl(const std::wstring& s)
{
    return _wcsnicmp(s.c_str(), L"http://", 7) == 0 || _wcsnicmp(s.c_str(), L"https://", 8) == 0;
}

// Write ReportBytes to a file. Returns false when the file cannot be created or
// a write or the final flush fails.
bool WriteReport(const std::wstring& path,
                 const std::vector<UpdateRecord>& items,
                 const std::vector<int>& columns,
                 ExportFormat format,
                 const ExportOptions& opt);

// Map a /s* switch to a format. Returns false if the switch is not an export.
bool FormatFromSwitch(const std::wstring& sw, ExportFormat& out);
