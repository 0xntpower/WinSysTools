// Columns.h -- the two list panes' columns, titles and widths exactly as recovered
// from the binary's static column tables (unk_140023230 upper, dword_1400235F0 lower).
// The array index is the field index the per-record getter switches on, matching the
// original. Titles come from STRINGTABLE 1001.. (upper) and 1101.. (lower). All columns
// are visible by default, in this order.
#pragma once
#include <windows.h>
#include <commctrl.h>
#include <cstdlib>
#include <cwchar>
#include <iterator>
#include <numeric>
#include <string>
#include <vector>

struct ColumnDef
{
    const wchar_t* title;
    int width;
    int format;        // LVCFMT_*
    int tabular = 20;  // characters in the Tabular export, the +36 field of each 48-byte entry
};

// Upper pane -- file types / extensions (20 columns).
inline constexpr ColumnDef kTypeColumns[] = {
    {L"Extension", 110, LVCFMT_LEFT},            // 0
    {L"Type Name", 130, LVCFMT_LEFT},            // 1
    {L"Description", 150, LVCFMT_LEFT},          // 2
    {L"MIME Type", 100, LVCFMT_LEFT},            // 3
    {L"Perceived Type", 110, LVCFMT_LEFT},       // 4
    {L"In New Menu", 90, LVCFMT_LEFT},           // 5
    {L"Excluded", 90, LVCFMT_LEFT},              // 6
    {L"Always Show Extension", 90, LVCFMT_LEFT}, // 7
    {L"Flags", 100, LVCFMT_LEFT},                // 8
    {L"Browser Flags", 100, LVCFMT_LEFT},        // 9
    {L"Default Icon", 250, LVCFMT_LEFT},         // 10
    {L"Modified Time", 120, LVCFMT_LEFT},        // 11
    {L"File Type Group", 90, LVCFMT_LEFT},       // 12
    {L"User Choice", 90, LVCFMT_LEFT},           // 13
    {L"Icon Handler CLSID", 150, LVCFMT_LEFT},   // 14
    {L"Product Name", 150, LVCFMT_LEFT},         // 15
    {L"Product Version", 120, LVCFMT_LEFT},      // 16
    {L"Product Description", 150, LVCFMT_LEFT},  // 17
    {L"Company Name", 120, LVCFMT_LEFT},         // 18
    {L"Registry Key Owner", 150, LVCFMT_LEFT},   // 19
};
inline constexpr int kTypeColumnCount = static_cast<int>(std::size(kTypeColumns));

// Lower pane -- actions of the selected type (20 columns). Field 10 keeps the original's
// STRINGTABLE title (1109) and carries the DDE Topic value.
inline constexpr ColumnDef kActionColumns[] = {
    {L"Name", 100, LVCFMT_LEFT},                      // 0
    {L"Caption", 130, LVCFMT_LEFT},                   // 1
    {L"Default", 70, LVCFMT_LEFT},                    // 2
    {L"Disabled", 70, LVCFMT_LEFT},                   // 3
    {L"Last Modified", 120, LVCFMT_LEFT},             // 4
    {L"Command-Line", 350, LVCFMT_LEFT, 100},         // 5
    {L"Icon", 250, LVCFMT_LEFT, 100},                 // 6
    {L"DDE Message", 100, LVCFMT_LEFT, 32},           // 7
    {L"DDE Application", 100, LVCFMT_LEFT, 32},       // 8
    {L"DDE Ifexec", 100, LVCFMT_LEFT, 32},            // 9
    {L"Select executable file", 100, LVCFMT_LEFT, 32}, // 10 (DDE Topic)
    {L"Process Filename", 240, LVCFMT_LEFT, 100},     // 11
    {L"In SystemFileAssociations", 100, LVCFMT_LEFT, 10}, // 12
    {L"Registry Key", 350, LVCFMT_LEFT, 10},          // 13
    {L"Extended", 80, LVCFMT_LEFT, 10},               // 14
    {L"Product Name", 150, LVCFMT_LEFT},              // 15
    {L"Product Version", 120, LVCFMT_LEFT},           // 16
    {L"Product Description", 150, LVCFMT_LEFT},       // 17
    {L"Company Name", 150, LVCFMT_LEFT},              // 18
    {L"Registry Key Owner", 150, LVCFMT_LEFT},        // 19
};
inline constexpr int kActionColumnCount = static_cast<int>(std::size(kActionColumns));

// The column each pane compares by time instead of text (the record compare at
// vtable slot 1: sub_140002214 for types, sub_1400032C0 for actions).
inline constexpr int kTypeTimeColumn = 11;
inline constexpr int kActionTimeColumn = 4;

struct SortKey
{
    int column = 0;
    bool ascending = true;
};

// sub_14000F1B8: qsort over the rows in their current order. CompareFunction
// tries the keys in turn (sub_14000F080): CompareFileTime on the time column,
// _wcsicmp on the column text otherwise, negated for a descending key. qsort is
// not stable, so rows that tie on every key end in the order qsort leaves them,
// as the original's do. The UCRT qsort_s runs the same algorithm as the msvcrt
// qsort the original imports (FileTypesManTests checks this).
template <class T>
void SortRowsLikeOriginal(std::vector<T>& rows, const std::vector<SortKey>& keys, int timeColumn)
{
    if (rows.size() < 2 || keys.empty())
    {
        return;
    }
    struct Context
    {
        const std::vector<T>* rows;
        const std::vector<SortKey>* keys;
        std::vector<std::vector<std::wstring>> text; // per row, one per key
        int timeColumn;
    };
    Context ctx{&rows, &keys, std::vector<std::vector<std::wstring>>(rows.size()), timeColumn};
    for (size_t r = 0; r < rows.size(); ++r)
    {
        for (const SortKey& k : keys)
        {
            ctx.text[r].push_back(k.column == timeColumn ? std::wstring() : rows[r].column(k.column));
        }
    }
    std::vector<size_t> order(rows.size());
    std::iota(order.begin(), order.end(), size_t{0});
    qsort_s(
        order.data(), order.size(), sizeof(size_t),
        [](void* c, const void* a, const void* b) -> int
        {
            const auto& x = *static_cast<const Context*>(c);
            const size_t ia = *static_cast<const size_t*>(a);
            const size_t ib = *static_cast<const size_t*>(b);
            int result = 0;
            for (size_t k = 0; k < x.keys->size(); ++k)
            {
                const SortKey& key = (*x.keys)[k];
                result = key.column == x.timeColumn
                             ? ::CompareFileTime(&(*x.rows)[ia].modifiedTime, &(*x.rows)[ib].modifiedTime)
                             : _wcsicmp(x.text[ia][k].c_str(), x.text[ib][k].c_str());
                if (!key.ascending)
                {
                    result = -result;
                }
                if (result != 0)
                {
                    break;
                }
            }
            return result;
        },
        &ctx);
    std::vector<T> sorted;
    sorted.reserve(rows.size());
    for (const size_t i : order)
    {
        sorted.push_back(std::move(rows[i]));
    }
    rows.swap(sorted);
}
