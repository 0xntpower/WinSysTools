// Sort.h -- the original's row sort (sub_14000ED60 for /sort, sub_14000D954 for a
// column click). The original runs one CRT qsort over every sort key, the first
// /sort key first, on the whole task list. qsort is not stable, so rows that
// compare equal end up where the quicksort puts them, and the recreation calls
// the same qsort algorithm on the same input order to land them in the same
// place. Rows are sorted as indices, each key's text computed once per row.
#pragma once
#include "TaskRecord.h"
#include <cstdlib>
#include <string>
#include <vector>

struct SortKey
{
    int col = 0;
    bool asc = true;
};

namespace detail
{
    struct PreparedKey
    {
        bool numeric = false;
        bool asc = true;
        std::vector<long long> num;
        std::vector<const std::wstring*> text;
    };

    inline int __cdecl CompareRows(void* context, const void* a, const void* b)
    {
        const auto& keys = *static_cast<const std::vector<PreparedKey>*>(context);
        const size_t ia = *static_cast<const size_t*>(a);
        const size_t ib = *static_cast<const size_t*>(b);
        for (const PreparedKey& k : keys)
        {
            int c = 0;
            if (k.numeric)
                c = (k.num[ia] < k.num[ib]) ? -1 : (k.num[ia] > k.num[ib]) ? 1 : 0;
            else
                c = _wcsicmp(k.text[ia]->c_str(), k.text[ib]->c_str());
            if (c != 0)
                return k.asc ? c : -c;
        }
        return 0;
    }
}

// Sort order (indices into rows) by keys, the first key first.
inline void SortRows(const std::vector<TaskRecord>& rows, std::vector<size_t>& order,
                     const std::vector<SortKey>& keys)
{
    if (order.size() < 2 || keys.empty())
        return;
    std::vector<detail::PreparedKey> prepared;
    prepared.reserve(keys.size());
    for (const SortKey& k : keys)
    {
        detail::PreparedKey p;
        p.asc = k.asc;
        bool numeric = false;
        (void)rows.front().sortKey(k.col, numeric);
        p.numeric = numeric;
        if (numeric)
        {
            p.num.resize(rows.size());
            for (size_t i : order)
                p.num[i] = rows[i].sortKey(k.col, numeric);
        }
        else
        {
            p.text.resize(rows.size(), nullptr);
            for (size_t i : order)
                p.text[i] = &rows[i].column(k.col);
        }
        prepared.push_back(std::move(p));
    }
    qsort_s(order.data(), order.size(), sizeof(size_t), detail::CompareRows, &prepared);
}

// Every row index in scan order.
inline std::vector<size_t> AllRowIndices(size_t n)
{
    std::vector<size_t> v(n);
    for (size_t i = 0; i < n; ++i) v[i] = i;
    return v;
}
