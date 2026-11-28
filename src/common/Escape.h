// Escape.h -- report escapers with the per-tool policy made explicit (S-M16,
// S-M18, S-L9, S-L10, 1B H1 export row).
//
//   EscapeHtml(s, Quotes)     element content: & < > always, " only with
//                             Quotes::Escape (the copies differ, so the tool says
//                             what its original does)
//   EscapeHtmlAttr(s)         a value inside a double-quoted attribute such as
//                             href: & < > and " always (S-M18)
//   EscapeXml(s, Quotes, Controls)
//                             as EscapeHtml, and with Controls::DropC0 removes
//                             U+0000 to U+001F except tab, CR and LF, which XML
//                             1.0 does not allow (S-L10, lead decision: drop).
//                             The declared encoding stays each tool's business
//   CsvField(s)               the copies' rule: quote when the cell holds a comma,
//                             a quote, CR or LF, and double every quote. No
//                             formula prefix, by design (S-L9, lead decision)
//
// Every escaper exists for std::wstring_view and for std::string_view, so an
// ANSI export can narrow first and escape after (S-M16). Escaping UTF-16 and then
// narrowing lets best-fit mapping turn a fullwidth less-than sign into a real
// one after the escaper has run. Narrowing first keeps the original's bytes for
// every character and escapes whatever markup the narrowing produced:
//
//   ToAnsi(s, cp, AnsiMapping::BestFit)  the original's bytes (WideCharToMultiByte
//                                        with no flags)
//   ToAnsi(s, cp, AnsiMapping::Strict)   WC_NO_BEST_FIT_CHARS, unmappable
//                                        characters become '?'
//   EscapeHtmlAnsi, EscapeXmlAnsi, CsvFieldAnsi
//                                        narrow with BestFit, then escape
#pragma once

#include <windows.h>

#include <string>
#include <string_view>
#include <type_traits>

namespace rews
{
    enum class Quotes
    {
        Keep,
        Escape
    };

    enum class Controls
    {
        Keep,
        DropC0
    };

    enum class AnsiMapping
    {
        BestFit,
        Strict
    };

    namespace detail
    {
        template <class Ch>
        void AppendAscii(std::basic_string<Ch>& out, const char* text)
        {
            for (const char* p = text; *p != '\0'; ++p)
            {
                out += static_cast<Ch>(*p);
            }
        }

        template <class Ch>
        [[nodiscard]] std::basic_string<Ch> EscapeMarkup(std::basic_string_view<Ch> s, Quotes quotes,
                                                         Controls controls)
        {
            std::basic_string<Ch> out;
            out.reserve(s.size());
            for (const Ch c : s)
            {
                const auto u = static_cast<unsigned int>(static_cast<std::make_unsigned_t<Ch>>(c));
                switch (u)
                {
                case '&':
                    AppendAscii(out, "&amp;");
                    break;
                case '<':
                    AppendAscii(out, "&lt;");
                    break;
                case '>':
                    AppendAscii(out, "&gt;");
                    break;
                case '"':
                    if (quotes == Quotes::Escape)
                    {
                        AppendAscii(out, "&quot;");
                    }
                    else
                    {
                        out += c;
                    }
                    break;
                default:
                    if (controls == Controls::DropC0 && u < 0x20 && u != '\t' && u != '\r' && u != '\n')
                    {
                        break;
                    }
                    out += c;
                    break;
                }
            }
            return out;
        }

        template <class Ch>
        [[nodiscard]] std::basic_string<Ch> Csv(std::basic_string_view<Ch> s)
        {
            constexpr Ch kSpecial[] = {Ch(','), Ch('"'), Ch('\r'), Ch('\n'), Ch(0)};
            if (s.find_first_of(kSpecial) == std::basic_string_view<Ch>::npos)
            {
                return std::basic_string<Ch>(s);
            }
            std::basic_string<Ch> out;
            out.reserve(s.size() + 2);
            out += Ch('"');
            for (const Ch c : s)
            {
                if (c == Ch('"'))
                {
                    out += Ch('"');
                }
                out += c;
            }
            out += Ch('"');
            return out;
        }
    }

    [[nodiscard]] inline std::wstring EscapeHtml(std::wstring_view s, Quotes quotes)
    {
        return detail::EscapeMarkup(s, quotes, Controls::Keep);
    }

    [[nodiscard]] inline std::string EscapeHtml(std::string_view s, Quotes quotes)
    {
        return detail::EscapeMarkup(s, quotes, Controls::Keep);
    }

    [[nodiscard]] inline std::wstring EscapeHtmlAttr(std::wstring_view s)
    {
        return detail::EscapeMarkup(s, Quotes::Escape, Controls::Keep);
    }

    [[nodiscard]] inline std::string EscapeHtmlAttr(std::string_view s)
    {
        return detail::EscapeMarkup(s, Quotes::Escape, Controls::Keep);
    }

    [[nodiscard]] inline std::wstring EscapeXml(std::wstring_view s, Quotes quotes, Controls controls)
    {
        return detail::EscapeMarkup(s, quotes, controls);
    }

    [[nodiscard]] inline std::string EscapeXml(std::string_view s, Quotes quotes, Controls controls)
    {
        return detail::EscapeMarkup(s, quotes, controls);
    }

    [[nodiscard]] inline std::wstring CsvField(std::wstring_view s)
    {
        return detail::Csv(s);
    }

    [[nodiscard]] inline std::string CsvField(std::string_view s)
    {
        return detail::Csv(s);
    }

    // Narrow UTF-16 to a code page. BestFit reproduces the original's bytes,
    // Strict turns every character without an exact mapping into '?'. CP_UTF8
    // has no best fit and takes neither flag, so both mappings are exact there.
    [[nodiscard]] inline std::string ToAnsi(std::wstring_view s, UINT codePage, AnsiMapping mapping)
    {
        if (s.empty())
        {
            return {};
        }
        const bool strict = mapping == AnsiMapping::Strict && codePage != CP_UTF8;
        const DWORD flags = strict ? WC_NO_BEST_FIT_CHARS : 0;
        const char* const defaultChar = strict ? "?" : nullptr;
        const int n = ::WideCharToMultiByte(codePage, flags, s.data(), static_cast<int>(s.size()), nullptr, 0,
                                            defaultChar, nullptr);
        if (n <= 0)
        {
            return {};
        }
        std::string out(static_cast<size_t>(n), '\0');
        if (::WideCharToMultiByte(codePage, flags, s.data(), static_cast<int>(s.size()), out.data(), n, defaultChar,
                                  nullptr) != n)
        {
            return {};
        }
        return out;
    }

    [[nodiscard]] inline std::string EscapeHtmlAnsi(std::wstring_view s, UINT codePage, Quotes quotes)
    {
        return EscapeHtml(ToAnsi(s, codePage, AnsiMapping::BestFit), quotes);
    }

    [[nodiscard]] inline std::string EscapeXmlAnsi(std::wstring_view s, UINT codePage, Quotes quotes,
                                                   Controls controls)
    {
        return EscapeXml(ToAnsi(s, codePage, AnsiMapping::BestFit), quotes, controls);
    }

    [[nodiscard]] inline std::string CsvFieldAnsi(std::wstring_view s, UINT codePage)
    {
        return CsvField(ToAnsi(s, codePage, AnsiMapping::BestFit));
    }
}
