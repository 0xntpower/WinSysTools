// Sort.h -- the original's row sort: one CRT qsort over every sort key, the
// first /sort key first (the same NirSoft list code as WinUpdatesView and
// TaskSchedulerView, checked against the original on Win32_SystemDriver). qsort
// is not stable, so rows that compare equal land where the quicksort puts them,
// and the recreation runs the same qsort on the same order to match. Each key's
// text is computed once per row, not once per comparison (N-L2).
#pragma once
#include "WmiResult.h"
#include <cstdlib>
#include <string>
#include <vector>

struct SortSpec
{
    int col = 0;
    bool asc = true;
};

namespace detail
{
    struct PreparedKey
    {
        bool asc = true;
        std::vector<char> numeric;
        std::vector<long long> num;
        std::vector<std::wstring> text;
    };

    inline int __cdecl CompareRows(void* context, const void* a, const void* b)
    {
        const auto& keys = *static_cast<const std::vector<PreparedKey>*>(context);
        const size_t ia = static_cast<size_t>(*static_cast<const int*>(a));
        const size_t ib = static_cast<size_t>(*static_cast<const int*>(b));
        for (const PreparedKey& k : keys)
        {
            int c = 0;
            if (k.numeric[ia] && k.numeric[ib])
            {
                c = (k.num[ia] < k.num[ib]) ? -1 : (k.num[ia] > k.num[ib]) ? 1 : 0;
            }
            else
            {
                c = _wcsicmp(k.text[ia].c_str(), k.text[ib].c_str());
            }
            if (c != 0)
            {
                return k.asc ? c : -c;
            }
        }
        return 0;
    }
}

// Sort order (row indices) by keys, the first key first. Keys outside the
// column set are skipped.
inline void SortRows(const WmiResult& res, std::vector<int>& order, const std::vector<SortSpec>& keys,
                     const DisplayOptions& d)
{
    std::vector<detail::PreparedKey> prepared;
    for (const SortSpec& k : keys)
    {
        if (k.col < 0 || k.col >= static_cast<int>(res.columns.size()))
        {
            continue;
        }
        detail::PreparedKey p;
        p.asc = k.asc;
        p.numeric.resize(res.rows.size(), 0);
        p.num.resize(res.rows.size(), 0);
        p.text.resize(res.rows.size());
        for (int i : order)
        {
            const Cell& c = res.rows[static_cast<size_t>(i)].cells[static_cast<size_t>(k.col)];
            long long v = 0;
            if (c.numericKey(v))
            {
                p.numeric[static_cast<size_t>(i)] = 1;
                p.num[static_cast<size_t>(i)] = v;
            }
            p.text[static_cast<size_t>(i)] = c.text(d); // a mixed pair compares as text
        }
        prepared.push_back(std::move(p));
    }
    if (order.size() < 2 || prepared.empty())
    {
        return;
    }
    qsort_s(order.data(), order.size(), sizeof(int), detail::CompareRows, &prepared);
}
