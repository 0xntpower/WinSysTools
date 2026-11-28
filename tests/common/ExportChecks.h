// ExportChecks.h -- hostile sentinels and strict checks for the export writers (T-H5).
//
// A <Tool>Tests export test feeds WriteReport (or BuildReport) synthetic records
// whose text fields carry each kHostile string, writes every format, and then
// checks the bytes:
//
//   HasRawMarkup        no "<x-inj" reached the output unescaped
//   XmlParsesStrictly   IXmlReader with DTD processing prohibited reads the
//                       whole document without an error
//   JsonParsesStrictly  Windows.Data.Json accepts the text (rejects bad escapes
//                       and raw control characters)
//   CsvFormulaCells     cells that start with = + - @ (the S-L9 formula check,
//                       meaningful once a tool opts in to the prefix)
//   NarrowAnsi          what a writer that narrows with CP_ACP produces under a
//                       given code page. The ANSI case runs under cp1252 (the
//                       ACP of the dev box, see AnsiCodePageIs1252), where best
//                       fit turns the fullwidth sentinel into "<x-inj>".
//
// tests\common\ExportChecks.ps1 holds the same checks for export files that a
// tool binary wrote, for regress cases.
#pragma once
#include <windows.h>
#include <shlwapi.h>
#include <xmllite.h>
#include <wrl/client.h>
#include <winrt/Windows.Data.Json.h>
#include <string>
#include <string_view>
#include <vector>

#pragma comment(lib, "xmllite.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "windowsapp.lib")

namespace rews::exports
{
    // Markup, quotes, ampersands, C0 controls, a fullwidth form that best fit
    // turns into markup, formula starters, line breaks, tabs, a backslash and a
    // CDATA terminator. Every string is invented.
    inline const std::wstring kHostile[] = {
        L"<x-inj a=\"1\">", L"\"><x-inj>", L"a&b", L"\x0001\x0008\x001F", L"＜x-inj＞",
        L"=HYPERLINK(\"http://example.test\")", L"+1", L"-1", L"@SUM(1)", L"line1\r\nline2", L"tab\there",
        L"\"quoted\"", L"back\\slash", L"]]>",
    };

    [[nodiscard]] inline bool HasRawMarkup(std::string_view bytes)
    {
        return bytes.find("<x-inj") != std::string_view::npos;
    }

    [[nodiscard]] inline bool HasRawMarkup(std::wstring_view text)
    {
        return text.find(L"<x-inj") != std::wstring_view::npos;
    }

    // why receives "line L col C hr 0x..." on failure when not null.
    [[nodiscard]] inline bool XmlParsesStrictly(std::string_view bytes, std::wstring* why = nullptr)
    {
        using Microsoft::WRL::ComPtr;
        ComPtr<IStream> stream;
        stream.Attach(::SHCreateMemStream(reinterpret_cast<const BYTE*>(bytes.data()), static_cast<UINT>(bytes.size())));
        ComPtr<IXmlReader> reader;
        if (!stream || FAILED(::CreateXmlReader(__uuidof(IXmlReader), reinterpret_cast<void**>(reader.GetAddressOf()), nullptr)) ||
            FAILED(reader->SetProperty(XmlReaderProperty_DtdProcessing, DtdProcessing_Prohibit)) ||
            FAILED(reader->SetInput(stream.Get())))
        {
            if (why != nullptr)
            {
                *why = L"xmllite setup failed";
            }
            return false;
        }
        XmlNodeType type = XmlNodeType_None;
        HRESULT hr = S_OK;
        while ((hr = reader->Read(&type)) == S_OK)
        {
        }
        if (FAILED(hr))
        {
            if (why != nullptr)
            {
                UINT line = 0;
                UINT col = 0;
                (void)reader->GetLineNumber(&line);
                (void)reader->GetLinePosition(&col);
                wchar_t buf[96] = {};
                swprintf_s(buf, L"line %u col %u hr 0x%08lX", line, col, static_cast<unsigned long>(hr));
                *why = buf;
            }
            return false;
        }
        return true;
    }

    [[nodiscard]] inline bool JsonParsesStrictly(std::wstring_view text)
    {
        winrt::Windows::Data::Json::JsonValue value{nullptr};
        return winrt::Windows::Data::Json::JsonValue::TryParse(winrt::hstring(text), value);
    }

    // Returns every cell whose first character is = + - or @. Quoted fields are
    // unquoted first, "" inside quotes is one quote, sep is the field separator.
    [[nodiscard]] inline std::vector<std::string> CsvFormulaCells(std::string_view csv, char sep = ',')
    {
        constexpr std::string_view kStarters = "=+-@";
        std::vector<std::string> hits;
        std::string cell;
        bool quoted = false;
        bool fieldStart = true;
        const auto flush = [&] {
            if (!cell.empty() && kStarters.find(cell[0]) != std::string_view::npos)
            {
                hits.push_back(cell);
            }
            cell.clear();
            fieldStart = true;
        };
        for (size_t i = 0; i < csv.size(); ++i)
        {
            const char c = csv[i];
            if (quoted)
            {
                if (c != '"')
                {
                    cell += c;
                }
                else if (i + 1 < csv.size() && csv[i + 1] == '"')
                {
                    cell += '"';
                    ++i;
                }
                else
                {
                    quoted = false;
                }
                continue;
            }
            if (c == '"' && fieldStart)
            {
                quoted = true;
                fieldStart = false;
                continue;
            }
            if (c == sep || c == '\n')
            {
                flush();
                continue;
            }
            if (c == '\r' && i + 1 < csv.size() && csv[i + 1] == '\n')
            {
                continue;
            }
            cell += c;
            fieldStart = false;
        }
        flush();
        return hits;
    }

    [[nodiscard]] inline bool AnsiCodePageIs1252()
    {
        return ::GetACP() == 1252;
    }

    // noBestFit adds WC_NO_BEST_FIT_CHARS, so an unmappable character becomes '?'.
    [[nodiscard]] inline std::string NarrowAnsi(std::wstring_view w, UINT codePage, bool noBestFit = false)
    {
        if (w.empty())
        {
            return {};
        }
        const DWORD flags = noBestFit ? WC_NO_BEST_FIT_CHARS : 0;
        const int n = ::WideCharToMultiByte(codePage, flags, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
        if (n <= 0)
        {
            return {};
        }
        std::string s(static_cast<size_t>(n), '\0');
        if (::WideCharToMultiByte(codePage, flags, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr) != n)
        {
            return {};
        }
        return s;
    }
}
