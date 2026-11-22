// ColumnsDlg.h -- the Column Settings dialog shared by the NirSoft tools (A-H1).
//
// The 17 per-tool CColumnsDlg classes are the same dialog: a checkbox list of
// the column titles, visible columns first in display order, with Move Up, Move
// Down, Show, Hide and Default. Compared in CredentialsFileView, ShadowCopyView
// and smsniff, they differ only in the resource IDs, the width of the list's one
// header column (140 or 138), how the column state is passed in, and what
// Default restores. This template takes those as parameters and keeps the
// behaviour of the copies, including that OK resets each kept column to its
// table width.
//
// A tool supplies its IDs in a small traits struct, from its own resource.h:
//
//   struct ColumnsIds
//   {
//       static constexpr int kDialog = IDD_COLUMNS
//       static constexpr int kList = IDC_COL_LIST
//       static constexpr int kMoveUp = IDC_COL_MOVEUP
//       static constexpr int kMoveDown = IDC_COL_MOVEDOWN
//       static constexpr int kShow = IDC_COL_SHOW
//       static constexpr int kHide = IDC_COL_HIDE
//       static constexpr int kDefault = IDC_COL_DEFAULT
//       static constexpr int kHeaderWidth = 138
//   }
//   using CColumnsDlg = rews::CColumnsDlgT<ColumnsIds, ColumnDef>
//
// (each member line ends in a semicolon in real code). Def is the tool's column
// table type, which needs title (const wchar_t*) and width (int) members.
//
// A dialog with Select All and Deselect All buttons (ProductKeyScanner,
// TaskSchedulerView, SimpleWMIView, OutlookAttachView) adds kSelectAll and
// kDeselectAll to the traits. They check or clear every row. A traits struct
// without them, or with 0, has no such buttons.
//
// Construct it with the table, the default order (empty means every column in
// table order, as ShadowCopyView and smsniff reset), and the current visible
// indices and widths. After DoModal returns IDOK, read m_visible and m_widths.
// m_defaultsChosen tells a tool whose Default also resets its sort column
// (ShadowCopyView, smsniff) that the user pressed Default.
#pragma once

#include <atlbase.h>
#include <atlapp.h>
#include <atlwin.h>
#include <atlctrls.h>

#include <span>
#include <utility>
#include <vector>

namespace rews
{
    namespace detail
    {
        template <class Ids>
        [[nodiscard]] constexpr int SelectAllId() noexcept
        {
            if constexpr (requires { Ids::kSelectAll; })
            {
                return Ids::kSelectAll;
            }
            else
            {
                return 0;
            }
        }

        template <class Ids>
        [[nodiscard]] constexpr int DeselectAllId() noexcept
        {
            if constexpr (requires { Ids::kDeselectAll; })
            {
                return Ids::kDeselectAll;
            }
            else
            {
                return 0;
            }
        }
    }

    template <class Ids, class Def>
    class CColumnsDlgT : public ATL::CDialogImpl<CColumnsDlgT<Ids, Def>>
    {
      public:
        enum
        {
            IDD = Ids::kDialog
        };

        std::vector<int> m_visible;
        std::vector<int> m_widths;
        bool m_defaultsChosen = false;

        CColumnsDlgT(std::span<const Def> defs, std::span<const int> defaultOrder, std::vector<int> visible,
                     std::vector<int> widths)
            : m_visible(std::move(visible))
            , m_widths(std::move(widths))
            , m_defs(defs)
            , m_defaultOrder(defaultOrder)
        {
        }

        BEGIN_MSG_MAP(CColumnsDlgT)
        MESSAGE_HANDLER(WM_INITDIALOG, OnInitDialog)
        COMMAND_ID_HANDLER(Ids::kMoveUp, OnMoveUp)
        COMMAND_ID_HANDLER(Ids::kMoveDown, OnMoveDown)
        COMMAND_ID_HANDLER(Ids::kShow, OnShow)
        COMMAND_ID_HANDLER(Ids::kHide, OnHide)
        COMMAND_ID_HANDLER(Ids::kDefault, OnDefault)
        MESSAGE_HANDLER(WM_COMMAND, OnCheckAll)
        COMMAND_ID_HANDLER(IDOK, OnOK)
        COMMAND_ID_HANDLER(IDCANCEL, OnCancel)
        END_MSG_MAP()

      private:
        static constexpr int kSelectAll = detail::SelectAllId<Ids>();
        static constexpr int kDeselectAll = detail::DeselectAllId<Ids>();

        // Select All and Deselect All, when the traits name them. Any other
        // command falls through to the handlers after this one.
        LRESULT OnCheckAll(UINT, WPARAM wParam, LPARAM, BOOL& bHandled)
        {
            const int id = LOWORD(wParam);
            if constexpr (kSelectAll != 0)
            {
                if (id == kSelectAll)
                {
                    SetAllChecks(TRUE);
                    return 0;
                }
            }
            if constexpr (kDeselectAll != 0)
            {
                if (id == kDeselectAll)
                {
                    SetAllChecks(FALSE);
                    return 0;
                }
            }
            bHandled = FALSE;
            return 0;
        }

        void SetAllChecks(BOOL checked)
        {
            for (int r = 0; r < m_list.GetItemCount(); ++r)
            {
                m_list.SetCheckState(r, checked);
            }
        }

        LRESULT OnInitDialog(UINT, WPARAM, LPARAM, BOOL&)
        {
            m_list.Attach(this->GetDlgItem(Ids::kList));
            m_list.SetExtendedListViewStyle(LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT);
            m_list.InsertColumn(0, L"Column", LVCFMT_LEFT, Ids::kHeaderWidth);
            Populate();
            return TRUE;
        }

        [[nodiscard]] int Count() const noexcept
        {
            return static_cast<int>(m_defs.size());
        }

        void AddRow(int row, int column, BOOL checked)
        {
            m_list.InsertItem(row, m_defs[static_cast<size_t>(column)].title);
            m_list.SetItemData(row, static_cast<DWORD_PTR>(column));
            m_list.SetCheckState(row, checked);
        }

        // Visible columns first in display order, then the hidden ones in table
        // order. Indices outside the table are skipped.
        void Populate()
        {
            m_list.DeleteAllItems();
            std::vector<bool> shown(m_defs.size(), false);
            int row = 0;
            for (const int c : m_visible)
            {
                if (c < 0 || c >= Count())
                {
                    continue;
                }
                AddRow(row++, c, TRUE);
                shown[static_cast<size_t>(c)] = true;
            }
            for (int c = 0; c < Count(); ++c)
            {
                if (!shown[static_cast<size_t>(c)])
                {
                    AddRow(row++, c, FALSE);
                }
            }
        }

        [[nodiscard]] int Selected() const
        {
            return m_list.GetNextItem(-1, LVNI_SELECTED);
        }

        void SwapRows(int a, int b)
        {
            wchar_t ta[256] = {};
            wchar_t tb[256] = {};
            m_list.GetItemText(a, 0, ta, 256);
            m_list.GetItemText(b, 0, tb, 256);
            const DWORD_PTR da = m_list.GetItemData(a);
            const DWORD_PTR db = m_list.GetItemData(b);
            const BOOL ca = m_list.GetCheckState(a);
            const BOOL cb = m_list.GetCheckState(b);
            m_list.SetItemText(a, 0, tb);
            m_list.SetItemData(a, db);
            m_list.SetCheckState(a, cb);
            m_list.SetItemText(b, 0, ta);
            m_list.SetItemData(b, da);
            m_list.SetCheckState(b, ca);
        }

        LRESULT OnMoveUp(WORD, WORD, HWND, BOOL&)
        {
            const int i = Selected();
            if (i > 0)
            {
                SwapRows(i, i - 1);
                m_list.SetItemState(i - 1, LVIS_SELECTED, LVIS_SELECTED);
            }
            return 0;
        }

        LRESULT OnMoveDown(WORD, WORD, HWND, BOOL&)
        {
            const int i = Selected();
            if (i >= 0 && i < m_list.GetItemCount() - 1)
            {
                SwapRows(i, i + 1);
                m_list.SetItemState(i + 1, LVIS_SELECTED, LVIS_SELECTED);
            }
            return 0;
        }

        LRESULT OnShow(WORD, WORD, HWND, BOOL&)
        {
            if (const int i = Selected(); i >= 0)
            {
                m_list.SetCheckState(i, TRUE);
            }
            return 0;
        }

        LRESULT OnHide(WORD, WORD, HWND, BOOL&)
        {
            if (const int i = Selected(); i >= 0)
            {
                m_list.SetCheckState(i, FALSE);
            }
            return 0;
        }

        LRESULT OnDefault(WORD, WORD, HWND, BOOL&)
        {
            m_visible.clear();
            if (m_defaultOrder.empty())
            {
                for (int c = 0; c < Count(); ++c)
                {
                    m_visible.push_back(c);
                }
            }
            else
            {
                m_visible.assign(m_defaultOrder.begin(), m_defaultOrder.end());
            }
            m_widths.clear();
            for (const int c : m_visible)
            {
                m_widths.push_back(c >= 0 && c < Count() ? m_defs[static_cast<size_t>(c)].width : 0);
            }
            m_defaultsChosen = true;
            Populate();
            return 0;
        }

        // Keep the checked rows in list order. Nothing checked keeps the old state.
        LRESULT OnOK(WORD, WORD, HWND, BOOL&)
        {
            std::vector<int> vis;
            std::vector<int> wid;
            for (int r = 0; r < m_list.GetItemCount(); ++r)
            {
                if (m_list.GetCheckState(r))
                {
                    const int c = static_cast<int>(m_list.GetItemData(r));
                    vis.push_back(c);
                    wid.push_back(m_defs[static_cast<size_t>(c)].width);
                }
            }
            if (!vis.empty())
            {
                m_visible = std::move(vis);
                m_widths = std::move(wid);
            }
            this->EndDialog(IDOK);
            return 0;
        }

        LRESULT OnCancel(WORD, WORD, HWND, BOOL&)
        {
            this->EndDialog(IDCANCEL);
            return 0;
        }

        std::span<const Def> m_defs;
        std::span<const int> m_defaultOrder;
        WTL::CListViewCtrl m_list;
    };
}
