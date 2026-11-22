// Config.h -- SimpleProgramDebugger settings. The original imports no registry API at all
// and keeps no registry key. It reads and writes a SimpleProgramDebugger.cfg INI file next
// to the executable, section [General], through WritePrivateProfileStringW. Value names
// recovered from the binary: MarkOddEvenRows, ShowGridLines, SaveFilterIndex, ShowInfoTip,
// ScrollDownOnNewLine, NewProcess.ProcessPath, NewProcess.Params, NewProcess.StartFolder,
// SortOnEveryUpdate, TrayIcon, StartAsHidden, AddExportHeaderLine, WinPos, Sort, Columns.
// The Columns blob is an array of (WORD width, WORD columnIndex) in display order, and the
// binary blobs WinPos and Columns are kept as hex strings the way the shared config
// layer encodes them.
//
// The original's defaults, read from the file it writes on a first run:
// ScrollDownOnNewLine 0, SaveFilterIndex 0, ShowInfoTip 1, AddExportHeaderLine 1,
// everything else 0. It writes the keys in the order save() uses, and a string
// value that holds a double quote is written wrapped in quotes (sub_14001193C), so
// GetPrivateProfileString gives the value back unchanged.
#pragma once
#include "Columns.h"
#include "../common/CfgIni.h"
#include <windows.h>
#include <vector>
#include <string>
#include <cstdlib>

struct Config
{
    bool markOddEvenRows = false;
    bool showGridLines = false;
    bool showInfoTip = true;
    bool listViewSortProcess = false;  // carried for config fidelity, original default 0
    bool scrollDownOnNewLine = false;
    bool sortOnEveryUpdate = false;
    bool addExportHeaderLine = true;
    bool trayIcon = false;
    bool startAsHidden = false;

    int  saveFilterIndex = 0;

    std::wstring newProcessPath;
    std::wstring newProcessParams;
    std::wstring newProcessStartFolder;

    bool sorted = false;               // false -> chronological insertion order
    int  sortColumn = 0;
    bool sortAscending = true;

    std::vector<int> visibleColumns;   // display order (internal indices)
    std::vector<int> columnWidths;     // per visible column

    bool havePlacement = false;
    WINDOWPLACEMENT placement{};

    std::wstring path;                 // the .cfg file, resolved once

    Config() { resetColumns(); }

    // <exe path without extension>.cfg, at any path length.
    [[nodiscard]] static std::wstring DefaultPath() { return cfgini::DefaultPath(); }

    void resetColumns()
    {
        visibleColumns.assign(std::begin(kDefaultOrder), std::end(kDefaultOrder));
        columnWidths.clear();
        for (int c : visibleColumns) columnWidths.push_back(kColumns[c].width);
    }

    void load()
    {
        if (path.empty()) path = DefaultPath();
        auto gi = [&](const wchar_t* n, int def) { return cfgini::GetInt(path, n, def); };
        auto gs = [&](const wchar_t* n) { return cfgini::GetStr(path, n); };

        markOddEvenRows     = gi(L"MarkOddEvenRows", markOddEvenRows) != 0;
        showGridLines       = gi(L"ShowGridLines", showGridLines) != 0;
        showInfoTip         = gi(L"ShowInfoTip", showInfoTip) != 0;
        listViewSortProcess = gi(L"ListViewSortProcess", listViewSortProcess) != 0;
        scrollDownOnNewLine = gi(L"ScrollDownOnNewLine", scrollDownOnNewLine) != 0;
        sortOnEveryUpdate   = gi(L"SortOnEveryUpdate", sortOnEveryUpdate) != 0;
        addExportHeaderLine = gi(L"AddExportHeaderLine", addExportHeaderLine) != 0;
        trayIcon            = gi(L"TrayIcon", trayIcon) != 0;
        startAsHidden       = gi(L"StartAsHidden", startAsHidden) != 0;
        saveFilterIndex     = gi(L"SaveFilterIndex", saveFilterIndex);

        if (std::wstring s = gs(L"NewProcess.ProcessPath"); !s.empty()) newProcessPath = s;
        if (std::wstring s = gs(L"NewProcess.Params"); !s.empty()) newProcessParams = s;
        if (std::wstring s = gs(L"NewProcess.StartFolder"); !s.empty()) newProcessStartFolder = s;

        int s = gi(L"Sort", encodedSort());
        if (s == 0)
        {
            sorted = false;
        }
        else
        {
            sorted = true;
            sortAscending = s > 0;
            sortColumn = std::abs(s) - 1;
        }
        if (sortColumn < 0 || sortColumn >= kColumnCount) { sorted = false; sortColumn = 0; }

        loadColumns(gs(L"Columns"));
        loadPlacement(gs(L"WinPos"));
    }

    void save() const
    {
        const std::wstring p = path.empty() ? DefaultPath() : path;
        auto si = [&](const wchar_t* n, int v) { cfgini::PutInt(p, n, v); };
        // sub_14001193C: a value holding a double quote is written wrapped in quotes.
        auto ss = [&](const wchar_t* n, const std::wstring& v) {
            cfgini::PutStr(p, n, v.find(L'"') != std::wstring::npos ? L"\"" + v + L"\"" : v);
        };

        // The original's order (its first-run file), so a new file matches it byte for byte.
        si(L"MarkOddEvenRows", markOddEvenRows);
        si(L"ShowGridLines", showGridLines);
        si(L"SaveFilterIndex", saveFilterIndex);
        si(L"ShowInfoTip", showInfoTip);
        si(L"ListViewSortProcess", listViewSortProcess);
        si(L"ScrollDownOnNewLine", scrollDownOnNewLine);
        ss(L"NewProcess.ProcessPath", newProcessPath);
        ss(L"NewProcess.Params", newProcessParams);
        ss(L"NewProcess.StartFolder", newProcessStartFolder);
        si(L"SortOnEveryUpdate", sortOnEveryUpdate);
        si(L"TrayIcon", trayIcon);
        si(L"StartAsHidden", startAsHidden);
        si(L"AddExportHeaderLine", addExportHeaderLine);
        if (havePlacement)
            cfgini::PutStr(p, L"WinPos", toHex(&placement, sizeof(placement)));
        cfgini::PutStr(p, L"Columns", saveColumns());
        si(L"Sort", encodedSort());
    }

    void deleteConfig() const
    {
        ::DeleteFileW((path.empty() ? DefaultPath() : path).c_str());
    }

private:
    [[nodiscard]] int encodedSort() const
    {
        if (!sorted) return 0;
        return sortAscending ? (sortColumn + 1) : -(sortColumn + 1);
    }

    // The INI layer encodes a blob as space-separated uppercase hex bytes ("%02X ").
    [[nodiscard]] static std::wstring toHex(const void* data, size_t bytes)
    {
        const BYTE* p = static_cast<const BYTE*>(data);
        std::wstring s;
        s.reserve(bytes * 3);
        static const wchar_t* hx = L"0123456789ABCDEF";
        for (size_t i = 0; i < bytes; ++i) { if (i) s += L' '; s += hx[p[i] >> 4]; s += hx[p[i] & 0xF]; }
        return s;
    }
    [[nodiscard]] static std::vector<BYTE> fromHex(const std::wstring& s)
    {
        auto nib = [](wchar_t c) -> int {
            if (c >= L'0' && c <= L'9') return c - L'0';
            if (c >= L'A' && c <= L'F') return c - L'A' + 10;
            if (c >= L'a' && c <= L'f') return c - L'a' + 10;
            return -1;
        };
        std::vector<BYTE> out;
        int hi = -1;
        for (wchar_t c : s)                      // tolerates spaced or continuous hex
        {
            int v = nib(c);
            if (v < 0) continue;
            if (hi < 0) { hi = v; }
            else { out.push_back(static_cast<BYTE>((hi << 4) | v)); hi = -1; }
        }
        return out;
    }

    [[nodiscard]] std::wstring saveColumns() const
    {
        std::vector<BYTE> blob;
        for (size_t i = 0; i < visibleColumns.size(); ++i)
        {
            WORD w = static_cast<WORD>(i < columnWidths.size() ? columnWidths[i] : kColumns[visibleColumns[i]].width);
            WORD c = static_cast<WORD>(visibleColumns[i]);
            blob.push_back(w & 0xFF); blob.push_back((w >> 8) & 0xFF);
            blob.push_back(c & 0xFF); blob.push_back((c >> 8) & 0xFF);
        }
        return toHex(blob.data(), blob.size());
    }
    void loadColumns(const std::wstring& hex)
    {
        std::vector<BYTE> blob = fromHex(hex);
        if (blob.size() < 4) return;
        std::vector<int> vis, wid;
        for (size_t i = 0; i + 3 < blob.size(); i += 4)
        {
            WORD w = static_cast<WORD>(blob[i] | (blob[i + 1] << 8));
            WORD c = static_cast<WORD>(blob[i + 2] | (blob[i + 3] << 8));
            if (c < kColumnCount) { vis.push_back(c); wid.push_back(w); }
        }
        if (!vis.empty()) { visibleColumns = vis; columnWidths = wid; }
    }
    void loadPlacement(const std::wstring& hex)
    {
        std::vector<BYTE> blob = fromHex(hex);
        if (blob.size() >= sizeof(WINDOWPLACEMENT))
        {
            memcpy(&placement, blob.data(), sizeof(placement));
            placement.length = sizeof(placement);
            havePlacement = true;
        }
    }
};
