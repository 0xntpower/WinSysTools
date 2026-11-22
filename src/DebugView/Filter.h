// Filter.h -- include, exclude and highlight matching for the output list.
// Each field holds filter match strings separated by a semicolon, with '*' as a
// wildcard, the same grammar the original Filter dialog documents. A line is
// shown when it matches the include set and no exclude pattern, and is
// highlighted when it matches the highlight set.
//
// The three fields are parsed into lower-cased pattern pieces once, when they
// change, and each line is lower-cased into one reused buffer (2B.D-M1), so a
// flood no longer splits and lower-cases every pattern for every line. The
// fields stay plain public strings for the dialog and the config. A change to
// any of them is noticed on the next match, which recompiles.
#pragma once
#include <string>
#include <string_view>
#include <vector>
#include <cwctype>

class Filter
{
  public:
    std::wstring include = L"*";
    std::wstring exclude;
    std::wstring highlight;

    [[nodiscard]] bool shows(std::wstring_view line) const
    {
        ensureCompiled();
        if ((inc_.matchesAll || !inc_.any) && !exc_.any)
        {
            return true; // the default "*" with no exclude: nothing to look at
        }
        const std::wstring& lo = lowered(line);
        if (!inc_.matches(lo, true))
        {
            return false;
        }
        return !exc_.matches(lo, false);
    }

    [[nodiscard]] bool highlights(std::wstring_view line) const
    {
        ensureCompiled();
        if (!hi_.any)
        {
            return false;
        }
        return hi_.matches(lowered(line), false);
    }

  private:
    // One field, compiled: each pattern as its non-empty star-separated pieces.
    struct PatternSet
    {
        std::vector<std::vector<std::wstring>> pieces;
        bool any = false;        // the field held at least one pattern
        bool matchesAll = false; // one of them was "*"

        // emptyMatchesAll makes an empty field pass every line, which is what
        // the include field wants. The exclude and highlight fields pass
        // nothing when empty.
        [[nodiscard]] bool matches(const std::wstring& lowLine, bool emptyMatchesAll) const
        {
            if (!any)
            {
                return emptyMatchesAll;
            }
            if (matchesAll)
            {
                return true;
            }
            for (const std::vector<std::wstring>& p : pieces)
            {
                if (wildContains(lowLine, p))
                {
                    return true;
                }
            }
            return false;
        }
    };

    static std::wstring lower(std::wstring_view s)
    {
        std::wstring r(s);
        for (wchar_t& c : r)
        {
            c = static_cast<wchar_t>(towlower(c));
        }
        return r;
    }

    const std::wstring& lowered(std::wstring_view s) const
    {
        scratch_.assign(s);
        for (wchar_t& c : scratch_)
        {
            c = static_cast<wchar_t>(towlower(c));
        }
        return scratch_;
    }

    static std::vector<std::wstring> split(const std::wstring& s)
    {
        std::vector<std::wstring> out;
        size_t start = 0;
        for (size_t i = 0; i <= s.size(); ++i)
        {
            if (i == s.size() || s[i] == L';')
            {
                std::wstring tok = s.substr(start, i - start);
                size_t a = tok.find_first_not_of(L" \t");
                size_t b = tok.find_last_not_of(L" \t");
                if (a != std::wstring::npos)
                {
                    out.push_back(tok.substr(a, b - a + 1));
                }
                start = i + 1;
            }
        }
        return out;
    }

    static PatternSet compile(const std::wstring& field)
    {
        PatternSet set;
        for (const std::wstring& p : split(field))
        {
            set.any = true;
            if (p == L"*")
            {
                set.matchesAll = true;
            }
            std::vector<std::wstring> pieces;
            const std::wstring lp = lower(p);
            size_t seg = 0;
            while (seg <= lp.size())
            {
                const size_t star = lp.find(L'*', seg);
                const size_t end = star == std::wstring::npos ? lp.size() : star;
                if (end > seg)
                {
                    pieces.push_back(lp.substr(seg, end - seg));
                }
                if (star == std::wstring::npos)
                {
                    break;
                }
                seg = star + 1;
            }
            set.pieces.push_back(std::move(pieces));
        }
        return set;
    }

    void ensureCompiled() const
    {
        if (compiled_ && srcInclude_ == include && srcExclude_ == exclude && srcHighlight_ == highlight)
        {
            return;
        }
        inc_ = compile(include);
        exc_ = compile(exclude);
        hi_ = compile(highlight);
        srcInclude_ = include;
        srcExclude_ = exclude;
        srcHighlight_ = highlight;
        compiled_ = true;
    }

    // Match when every piece of the pattern appears in order, anywhere in the
    // line. A pattern with no star is a plain substring, and one made only of
    // stars has no pieces and matches every line.
    static bool wildContains(const std::wstring& line, const std::vector<std::wstring>& pieces)
    {
        size_t pos = 0;
        for (const std::wstring& piece : pieces)
        {
            const size_t at = line.find(piece, pos);
            if (at == std::wstring::npos)
            {
                return false;
            }
            pos = at + piece.size();
        }
        return true;
    }

    mutable bool compiled_ = false;
    mutable std::wstring srcInclude_;
    mutable std::wstring srcExclude_;
    mutable std::wstring srcHighlight_;
    mutable PatternSet inc_;
    mutable PatternSet exc_;
    mutable PatternSet hi_;
    mutable std::wstring scratch_;
};
