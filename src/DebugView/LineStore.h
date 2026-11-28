// LineStore.h -- the captured lines and the filtered view over them (2B.D-H2).
//
// Rows live in a deque in capture order, each with its absolute sequence number.
// The view is a deque of the sequence numbers that pass the filter. Trimming to
// the history depth pops both fronts, so it costs the rows dropped, never a
// rebuild of the view, and the filter is never run again for rows already
// seen. Only a filter change refilters, once, over every row kept.
#pragma once
#include <cstddef>
#include <deque>
#include <vector>
#include "DbgRow.h"
#include "Filter.h"

class LineStore
{
  public:
    struct AddResult
    {
        size_t visible = 0;   // rows of this batch that passed the filter
        bool trimmed = false; // older rows were dropped, so view indices moved
    };

    // Number the rows in order, keep them, extend the view with the ones the
    // filter shows, then trim to depth (0 keeps everything).
    AddResult add(std::vector<DbgRow>&& batch, const Filter& filter, int depth)
    {
        AddResult r;
        for (DbgRow& row : batch)
        {
            row.seq = next_++;
            bytes_ += cost(row);
            if (filter.shows(row.message))
            {
                view_.push_back(row.seq);
                ++r.visible;
            }
            rows_.push_back(std::move(row));
        }
        r.trimmed = trim(depth);
        return r;
    }

    // Drop the oldest rows beyond depth. Returns whether any row was dropped.
    bool trim(int depth)
    {
        if (depth <= 0 || rows_.size() <= static_cast<size_t>(depth))
        {
            return false;
        }
        while (rows_.size() > static_cast<size_t>(depth))
        {
            bytes_ -= cost(rows_.front());
            rows_.pop_front();
            ++base_;
        }
        while (!view_.empty() && view_.front() < base_)
        {
            view_.pop_front();
        }
        return true;
    }

    // Rebuild the view from every kept row, after the filter changed.
    void refilter(const Filter& filter)
    {
        view_.clear();
        for (const DbgRow& row : rows_)
        {
            if (filter.shows(row.message))
            {
                view_.push_back(row.seq);
            }
        }
    }

    void clear()
    {
        rows_.clear();
        view_.clear();
        base_ = 0;
        next_ = 0;
        bytes_ = 0;
    }

    [[nodiscard]] size_t viewSize() const noexcept
    {
        return view_.size();
    }

    // The visible row at view index i, which the caller has bounds-checked.
    [[nodiscard]] const DbgRow& viewAt(size_t i) const
    {
        return rows_[static_cast<size_t>(view_[i] - base_)];
    }

    [[nodiscard]] size_t rowCount() const noexcept
    {
        return rows_.size();
    }

    // Roughly what the kept rows hold in memory, for the history warning.
    [[nodiscard]] size_t bytes() const noexcept
    {
        return bytes_;
    }

  private:
    static size_t cost(const DbgRow& row) noexcept
    {
        return sizeof(DbgRow) + row.message.capacity() * sizeof(wchar_t);
    }

    std::deque<DbgRow> rows_;
    std::deque<unsigned long long> view_; // sequence numbers of the visible rows
    unsigned long long base_ = 0;         // sequence number of rows_.front()
    unsigned long long next_ = 0;
    size_t bytes_ = 0;
};
