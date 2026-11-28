// Config.h -- the iconsext.cfg settings file (INI next to the executable), the
// store the original moved to in v1.42. Section and value names are taken verbatim
// from the shipped iconsext.cfg. WinPos and the Columns blob are kept as the
// original's space-separated uppercase hex-byte strings.
#pragma once
#include <windows.h>
#include <string>
#include <vector>
#include <cstdio>
#include "../common/CfgIni.h"
#include "ResourceScan.h"
#include "Columns.h"

struct AppConfig
{
    // [General]
    std::vector<BYTE> winPos;                  // WinPos (WINDOWPLACEMENT bytes)
    int               columnWidths[kColumnCount] = { 150, 70, 120, 60, 100, 300 };
    int               lvMode = 0;              // LVMode (0 large,1 small,2 list,3 details)
    int               sort = 0;                // Sort1
    std::wstring      saveFolder;              // Save.Folder
    bool              saveCursorsAsIco = false;// Save.CursorsAsico
    std::wstring      wildcard = L"C:\\WINDOWS\\system32\\shell32.dll"; // Search.Wildcard
    ScanOptions       search;                  // Search.*
    int               scanMode = 1;            // Search.ScanMode (1 files, 2 process)

    // <exe path without extension>.cfg, at any path length.
    std::wstring path() const { return cfgini::DefaultPath(); }

    static std::wstring toHex(const std::vector<BYTE>& bytes)
    {
        std::wstring out;
        wchar_t b[4];
        for (size_t i = 0; i < bytes.size(); ++i)
        {
            swprintf(b, 4, L"%02X", bytes[i]);
            if (i) out.push_back(L' ');
            out += b;
        }
        return out;
    }
    static std::vector<BYTE> fromHex(const std::wstring& s)
    {
        std::vector<BYTE> out;
        size_t i = 0;
        while (i < s.size())
        {
            while (i < s.size() && s[i] == L' ') ++i;
            if (i >= s.size()) break;
            out.push_back(static_cast<BYTE>(wcstoul(s.c_str() + i, nullptr, 16)));
            while (i < s.size() && s[i] != L' ') ++i;
        }
        return out;
    }

    void Load() { Load(path()); }
    void Save() { Save(path()); }

    // Values are read at any length (cfgini). The hex blobs keep the original's
    // "%02X" pairs with single spaces and no trailing space, which differs from
    // cfgini::PutBlob, so the blob helpers stay local.
    void Load(const std::wstring& f)
    {
        winPos = fromHex(cfgini::GetStr(f, L"WinPos"));

        if (auto blob = fromHex(cfgini::GetStr(f, L"Columns")); blob.size() >= 4)
            for (size_t i = 0; i + 3 < blob.size(); i += 4)
            {
                int width = blob[i] | (blob[i + 1] << 8);
                int col = blob[i + 2] | (blob[i + 3] << 8);
                if (col >= 0 && col < kColumnCount) columnWidths[col] = width;
            }

        lvMode = cfgini::GetInt(f, L"LVMode", 0);
        sort = cfgini::GetInt(f, L"Sort1", 0);
        scanMode = cfgini::GetInt(f, L"Search.ScanMode", 1);
        saveCursorsAsIco = cfgini::GetInt(f, L"Save.CursorsAsico", 0) != 0;

        saveFolder = cfgini::GetStr(f, L"Save.Folder");
        wildcard = cfgini::GetStr(f, L"Search.Wildcard", wildcard.c_str());

        search.icons = cfgini::GetInt(f, L"Search.SearchIcons", 1) != 0;
        search.cursors = cfgini::GetInt(f, L"Search.SearchCursors", 1) != 0;
        search.subdirs = cfgini::GetInt(f, L"Search.SubDir", 0) != 0;
        search.filterSize = cfgini::GetInt(f, L"Search.FindWidthHeight", 0) != 0;
        search.filterColor = cfgini::GetInt(f, L"Search.FindColors", 0) != 0;
        search.width = cfgini::GetInt(f, L"Search.FindWidthValue", 32);
        search.height = cfgini::GetInt(f, L"Search.FindHeightValue", 32);
        search.colorBits = cfgini::GetInt(f, L"Search.FindColorsValue", 8);
    }

    // Writes the keys in the original's order, so a new file matches it byte for byte.
    void Save(const std::wstring& f) const
    {
        cfgini::PutStr(f, L"WinPos", toHex(winPos));

        std::vector<BYTE> blob;
        for (int c = 0; c < kColumnCount; ++c)
        {
            blob.push_back(static_cast<BYTE>(columnWidths[c] & 0xFF));
            blob.push_back(static_cast<BYTE>((columnWidths[c] >> 8) & 0xFF));
            blob.push_back(static_cast<BYTE>(c & 0xFF));
            blob.push_back(static_cast<BYTE>((c >> 8) & 0xFF));
        }
        cfgini::PutStr(f, L"Columns", toHex(blob));

        cfgini::PutInt(f, L"LVMode", lvMode);
        cfgini::PutInt(f, L"Sort1", sort);
        cfgini::PutStr(f, L"Save.Folder", saveFolder);
        cfgini::PutInt(f, L"Save.CursorsAsico", saveCursorsAsIco ? 1 : 0);
        cfgini::PutStr(f, L"Search.Wildcard", wildcard);
        cfgini::PutInt(f, L"Search.FindColors", search.filterColor ? 1 : 0);
        cfgini::PutInt(f, L"Search.FindWidthHeight", search.filterSize ? 1 : 0);
        cfgini::PutInt(f, L"Search.SearchCursors", search.cursors ? 1 : 0);
        cfgini::PutInt(f, L"Search.SearchIcons", search.icons ? 1 : 0);
        cfgini::PutInt(f, L"Search.SubDir", search.subdirs ? 1 : 0);
        cfgini::PutInt(f, L"Search.FindColorsValue", search.colorBits);
        cfgini::PutInt(f, L"Search.FindHeightValue", search.height);
        cfgini::PutInt(f, L"Search.FindWidthValue", search.width);
        cfgini::PutInt(f, L"Search.ScanMode", scanMode);
    }
};
