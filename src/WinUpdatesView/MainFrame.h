// MainFrame.h -- WTL main window for the WinUpdatesView recreation.
// Visual layout (menu 102, toolbar bitmap 110, status bar, owner-data report
// ListView) matches the original resources. Logic is clean C++20 over the
// EnumerateUpdateHistory() model rather than the decompiled offset code.
#pragma once
#include <atlbase.h>
#include <atlapp.h>
#include <atlwin.h>
#include <atlcrack.h>
#include <atlframe.h>
#include <atlctrls.h>
#include <atldlgs.h>
#include <atlmisc.h>
#include <vector>
#include <string>
#include <algorithm>
#include <memory>
#include <numeric>
#include "resource.h"
#include "../common/UiUtil.h"
#include "../common/Clipboard.h"
#include "../common/FileOut.h"
#include "../common/Format.h"
#include "Sort.h"
#include "UpdateRecord.h"
#include "UpdateEnumerator.h"
#include "Columns.h"
#include "Export.h"
#include "Config.h"
#include "Dialogs.h"

extern CAppModule _Module;

class CMainFrame : public CFrameWindowImpl<CMainFrame>, public CMessageFilter
{
public:
    DECLARE_FRAME_WND_CLASS(L"WinUpdatesView", IDR_MAIN_MENU)

    CListViewCtrl m_list;
    std::vector<UpdateRecord> m_all;       // everything the data source returned
    std::vector<size_t> m_order;           // indices into m_all after filtering, in display order
    std::wstring m_scanError;              // why the last scan failed, for the status bar (A-M5)
    Config m_cfg;
    HACCEL m_hAccel = nullptr;
    CFindReplaceDialog* m_pFind = nullptr;
    int m_rclickRow = -1, m_rclickCol = -1;
    UINT m_uFindMsg = ::RegisterWindowMessageW(FINDMSGSTRINGW);

    BOOL PreTranslateMessage(MSG* pMsg) override
    {
        if (m_hAccel && ::TranslateAcceleratorW(m_hWnd, m_hAccel, pMsg)) return TRUE;
        if (m_pFind && ::IsDialogMessageW(m_pFind->m_hWnd, pMsg)) return TRUE;
        return CFrameWindowImpl<CMainFrame>::PreTranslateMessage(pMsg);
    }

    BEGIN_MSG_MAP(CMainFrame)
        MSG_WM_ERASEBKGND(OnEraseBkgnd)
        if (uMsg == m_uFindMsg) { OnFindReplaceMsg(lParam); lResult = 0; return TRUE; }
        MSG_WM_CREATE(OnCreate)
        MSG_WM_DESTROY(OnDestroy)
        NOTIFY_HANDLER(IDC_LISTVIEW, LVN_GETDISPINFO, OnGetDispInfo)
        NOTIFY_HANDLER(IDC_LISTVIEW, LVN_COLUMNCLICK, OnColumnClick)
        NOTIFY_HANDLER(IDC_LISTVIEW, LVN_ODSTATECHANGED, OnStateChanged)
        NOTIFY_HANDLER(IDC_LISTVIEW, LVN_ITEMCHANGED, OnItemChanged)
        NOTIFY_HANDLER(IDC_LISTVIEW, NM_DBLCLK, OnDblClk)
        NOTIFY_HANDLER(IDC_LISTVIEW, NM_RCLICK, OnRClick)
        COMMAND_ID_HANDLER(ID_WUV_REFRESH, OnRefresh)
        COMMAND_ID_HANDLER(ID_WUV_SAVE, OnSaveSelected)
        COMMAND_ID_HANDLER(ID_WUV_SAVEALL, OnSaveAll)
        COMMAND_ID_HANDLER(ID_WUV_COPY, OnCopy)
        COMMAND_ID_HANDLER(ID_WUV_COPYCELL, OnCopyCell)
        COMMAND_ID_HANDLER(ID_WUV_SELECTALL, OnSelectAll)
        COMMAND_ID_HANDLER(ID_WUV_DESELECTALL, OnDeselectAll)
        COMMAND_ID_HANDLER(ID_WUV_FIND, OnFind)
        COMMAND_ID_HANDLER(ID_WUV_GRIDLINES, OnGridLines)
        COMMAND_ID_HANDLER(ID_WUV_MARKODDEVEN, OnMarkOddEven)
        COMMAND_ID_HANDLER(ID_WUV_AUTOSIZE, OnAutoSize)
        COMMAND_ID_HANDLER(ID_WUV_AUTOSIZE_HDR, OnAutoSizeHdr)
        COMMAND_ID_HANDLER(ID_WUV_CHOOSECOLS, OnChooseColumns)
        COMMAND_ID_HANDLER(ID_WUV_HTML_ALL, OnHtmlAll)
        COMMAND_ID_HANDLER(ID_WUV_HTML_SEL, OnHtmlSel)
        COMMAND_ID_HANDLER(ID_WUV_PROPERTIES, OnProperties)
        COMMAND_ID_HANDLER(ID_WUV_ADVANCED, OnAdvanced)
        COMMAND_ID_HANDLER(ID_WUV_SHOWTIMEGMT, OnShowTimeGmt)
        COMMAND_ID_HANDLER(ID_WUV_HIDE_DEFENDER, OnHideDefender)
        COMMAND_ID_HANDLER(ID_WUV_HIDE_APICOMPAT, OnHideApiCompat)
        COMMAND_ID_HANDLER(ID_WUV_ADDHEADER, OnAddHeader)
        COMMAND_ID_HANDLER(ID_WUV_OPEN_INFO, OnOpenInfoUrl)
        COMMAND_ID_HANDLER(ID_WUV_OPEN_SUPPORT, OnOpenSupportUrl)
        COMMAND_ID_HANDLER(ID_WUV_ABOUT, OnAbout)
        COMMAND_ID_HANDLER(ID_WUV_EXIT, OnExit)
        CHAIN_MSG_MAP(CFrameWindowImpl<CMainFrame>)
    END_MSG_MAP()
    LRESULT OnEraseBkgnd(CDCHandle dc) { return FillFrameBtnFace(m_hWnd, dc); }

    // ---- creation -------------------------------------------------------
    int OnCreate(LPCREATESTRUCT)
    {
        m_cfg.load();
        m_hAccel = ::LoadAcceleratorsW(ModuleHelper::GetResourceInstance(), MAKEINTRESOURCEW(IDR_ACCEL));

        CreateToolbar();
        m_hWndStatusBar = ::CreateStatusWindowW(WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP, L"", m_hWnd, IDC_STATUSBAR);
        int parts[] = { 400, -1 };
        ::SendMessageW(m_hWndStatusBar, SB_SETPARTS, 2, (LPARAM)parts);

        m_hWndClient = m_list.Create(m_hWnd, rcDefault, nullptr,
            WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SHOWSELALWAYS | LVS_OWNERDATA,
            WS_EX_CLIENTEDGE, IDC_LISTVIEW);
        m_list.SetExtendedListViewStyle(LVS_EX_FULLROWSELECT | LVS_EX_HEADERDRAGDROP | LVS_EX_LABELTIP);

        SetWindowTextW(L"WinUpdatesView");
        if (HICON hi = ::LoadIconW(ModuleHelper::GetResourceInstance(), MAKEINTRESOURCEW(IDI_APP)))
        {
            SetIcon(hi, TRUE);
            SetIcon(hi, FALSE);
        }

        RebuildColumns();
        ApplyGridLines();
        SyncMenuChecks();

        if (m_cfg.havePlacement)
            SetWindowPlacement(&m_cfg.placement);

        if (CMessageLoop* pLoop = _Module.GetMessageLoop())
            pLoop->AddMessageFilter(this);

        SetMsgHandled(FALSE);
        PostMessage(WM_COMMAND, MAKEWPARAM(ID_WUV_REFRESH, 0));
        return 0;
    }

    void CreateToolbar()
    {
        CToolBarCtrl tb;
        tb.Create(m_hWnd, rcDefault, nullptr,
                  WS_CHILD | WS_VISIBLE | TBSTYLE_FLAT | TBSTYLE_TOOLTIPS | CCS_NODIVIDER, 0, IDC_TOOLBAR);
        tb.SetButtonStructSize(sizeof(TBBUTTON));
        PinToolbarLight(tb);
        tb.SetImageList(LoadToolbarImageList(ModuleHelper::GetResourceInstance(), IDB_TOOLBAR));
        struct { int bmp, cmd; } btns[] = {
            { 0, ID_WUV_SAVE }, { 1, ID_WUV_COPY }, { 2, ID_WUV_REFRESH },
            { 3, ID_WUV_PROPERTIES }, { 4, ID_WUV_ADVANCED }, { 5, ID_WUV_CHOOSECOLS },
        };
        std::vector<TBBUTTON> b;
        for (auto& x : btns)
        {
            TBBUTTON t{}; t.iBitmap = x.bmp; t.idCommand = x.cmd;
            t.fsState = TBSTATE_ENABLED; t.fsStyle = TBSTYLE_BUTTON;
            b.push_back(t);
        }
        tb.AddButtons((int)b.size(), b.data());
        m_hWndToolBar = tb;
    }

    // ---- columns --------------------------------------------------------
    void RebuildColumns()
    {
        while (m_list.DeleteColumn(0)) {}
        int i = 0;
        for (size_t k = 0; k < m_cfg.visibleColumns.size(); ++k)
        {
            int c = m_cfg.visibleColumns[k];
            int w = k < m_cfg.columnWidths.size() ? m_cfg.columnWidths[k] : kColumns[c].width;
            m_list.InsertColumn(i++, kColumns[c].title, kColumns[c].format, w);
        }
    }

    void ApplyGridLines()
    {
        DWORD ex = m_list.GetExtendedListViewStyle();
        ex = m_cfg.showGridLines ? (ex | LVS_EX_GRIDLINES) : (ex & ~LVS_EX_GRIDLINES);
        m_list.SetExtendedListViewStyle(ex);
    }

    void SyncMenuChecks()
    {
        CMenuHandle menu = GetMenu();
        if (menu.IsNull()) return;
        menu.CheckMenuItem(ID_WUV_GRIDLINES, MF_BYCOMMAND | (m_cfg.showGridLines ? MF_CHECKED : MF_UNCHECKED));
        menu.CheckMenuItem(ID_WUV_MARKODDEVEN, MF_BYCOMMAND | (m_cfg.markOddEvenRows ? MF_CHECKED : MF_UNCHECKED));
        menu.CheckMenuItem(ID_WUV_SHOWTIMEGMT, MF_BYCOMMAND | (m_cfg.showTimeInGmt ? MF_CHECKED : MF_UNCHECKED));
        menu.CheckMenuItem(ID_WUV_HIDE_DEFENDER, MF_BYCOMMAND | (m_cfg.hideWindowsDefender ? MF_CHECKED : MF_UNCHECKED));
        menu.CheckMenuItem(ID_WUV_HIDE_APICOMPAT, MF_BYCOMMAND | (m_cfg.hideItemsCompatibility ? MF_CHECKED : MF_UNCHECKED));
        menu.CheckMenuItem(ID_WUV_ADDHEADER, MF_BYCOMMAND | (m_cfg.addExportHeaderLine ? MF_CHECKED : MF_UNCHECKED));
        menu.CheckMenuItem(ID_WUV_TOOLTIPS, MF_BYCOMMAND | (m_cfg.showInfoTip ? MF_CHECKED : MF_UNCHECKED));
    }

    DisplayOptions disp() const { DisplayOptions d; d.showTimeInGmt = m_cfg.showTimeInGmt; return d; }

    // ---- data -----------------------------------------------------------
    void Refresh()
    {
        HCURSOR prev = ::SetCursor(::LoadCursorW(nullptr, IDC_WAIT));
        m_scanError.clear();
        if (m_cfg.loadFrom == 1)
        {
            auto scan = EnumerateUpdateHistory();
            m_scanError = scan.Describe();
            m_all = std::move(scan.items);
        }
        else
        {
            m_all.clear();
            MessageBoxW(L"Reading the Windows updates database directly (local database, external file or "
                        L"remote computer) is not implemented in this reconstruction. Use 'This computer, "
                        L"using API' in Advanced Options (F9).",
                        L"WinUpdatesView", MB_OK | MB_ICONINFORMATION);
        }
        ApplyFilterAndSort();
        ::SetCursor(prev);
    }

    bool passesFilter(const UpdateRecord& r) const
    {
        if (m_cfg.hideWindowsDefender &&
            (r.category == L"Microsoft Defender Antivirus" || r.category == L"Windows Defender"))
            return false;
        return true;
    }

    void ApplyFilterAndSort()
    {
        // Sort every row, then hide, as the original does (equal rows land by
        // the whole array).
        std::vector<size_t> all(m_all.size());
        std::iota(all.begin(), all.end(), size_t{0});
        SortRows(m_all, all, { { m_cfg.sortColumn, m_cfg.sortAscending } }, disp());
        m_order.clear();
        for (size_t i : all)
            if (passesFilter(m_all[i])) m_order.push_back(i);
        m_list.SetItemCount(Count());
        m_list.Invalidate();
        UpdateStatus();
    }

    [[nodiscard]] int Count() const { return static_cast<int>(m_order.size()); }
    [[nodiscard]] const UpdateRecord& Row(int i) const { return m_all[m_order[static_cast<size_t>(i)]]; }

    [[nodiscard]] std::vector<UpdateRecord> AllRows() const
    {
        std::vector<UpdateRecord> v;
        v.reserve(m_order.size());
        for (size_t i : m_order) v.push_back(m_all[i]);
        return v;
    }

    LRESULT OnColumnClick(int, LPNMHDR p, BOOL&)
    {
        int disp = reinterpret_cast<LPNMLISTVIEW>(p)->iSubItem;
        if (disp < 0 || disp >= (int)m_cfg.visibleColumns.size()) return 0;
        int clicked = m_cfg.visibleColumns[disp];
        if (clicked == m_cfg.sortColumn)
        {
            // A second click on the same column reverses the rows (sub_14000D5B0).
            m_cfg.sortAscending = !m_cfg.sortAscending;
            std::reverse(m_order.begin(), m_order.end());
            m_list.Invalidate();
            return 0;
        }
        m_cfg.sortColumn = clicked;
        m_cfg.sortAscending = true;
        ApplyFilterAndSort();
        return 0;
    }

    // ---- owner-data feed ------------------------------------------------
    LRESULT OnGetDispInfo(int, LPNMHDR p, BOOL&)
    {
        auto* di = reinterpret_cast<NMLVDISPINFOW*>(p);
        int item = di->item.iItem;
        if (item < 0 || item >= Count()) return 0;
        if (di->item.mask & LVIF_TEXT)
        {
            int col = m_cfg.visibleColumns[di->item.iSubItem];
            static std::wstring text;
            text = Row(item).column(col, disp());
            di->item.pszText = const_cast<LPWSTR>(text.c_str());
        }
        return 0;
    }

    LRESULT OnStateChanged(int, LPNMHDR, BOOL&) { UpdateStatus(); return 0; }
    LRESULT OnItemChanged(int, LPNMHDR, BOOL&) { UpdateStatus(); return 0; }

    // ---- status ---------------------------------------------------------
    void UpdateStatus()
    {
        const int sel = m_list.GetSelectedCount();
        // A failed scan shows why in the first part (A-M5, lead decision).
        const std::wstring text = !m_scanError.empty() ? m_scanError
                                : sel > 0 ? rews::FormatW(L"%d item(s), %d Selected", Count(), sel)
                                          : rews::FormatW(L"%d item(s)", Count());
        ::SendMessageW(m_hWndStatusBar, SB_SETTEXTW, 0, reinterpret_cast<LPARAM>(text.c_str()));
        const std::wstring os = osVersion();
        ::SendMessageW(m_hWndStatusBar, SB_SETTEXTW, 1, reinterpret_cast<LPARAM>(os.c_str()));
    }

    std::wstring osVersion() const
    {
        // GetVersionExW as the original: the manifest declares Windows 10, so it
        // reports the real version.
        OSVERSIONINFOEXW vi{ sizeof(vi) };
        #pragma warning(suppress : 4996)
        if (::GetVersionExW(reinterpret_cast<LPOSVERSIONINFOW>(&vi)))
            return rews::FormatW(L"Windows %u.%u Build %u", vi.dwMajorVersion, vi.dwMinorVersion, vi.dwBuildNumber);
        return L"";
    }

    // ---- selection helpers ---------------------------------------------
    std::vector<int> SelectedIndices()
    {
        std::vector<int> v;
        for (int i = m_list.GetNextItem(-1, LVNI_SELECTED); i >= 0; i = m_list.GetNextItem(i, LVNI_SELECTED))
            v.push_back(i);
        return v;
    }
    std::vector<UpdateRecord> SelectedItems()
    {
        std::vector<UpdateRecord> v;
        for (int i : SelectedIndices()) v.push_back(Row(i));
        return v;
    }

    ExportOptions expOpt() { ExportOptions o; o.addHeaderLine = m_cfg.addExportHeaderLine; o.display = disp(); return o; }

    // ---- commands -------------------------------------------------------
    LRESULT OnRefresh(WORD, WORD, HWND, BOOL&) { Refresh(); return 0; }
    LRESULT OnExit(WORD, WORD, HWND, BOOL&) { PostMessage(WM_CLOSE); return 0; }

    LRESULT OnSelectAll(WORD, WORD, HWND, BOOL&) { m_list.SetItemState(-1, LVIS_SELECTED, LVIS_SELECTED); UpdateStatus(); return 0; }
    LRESULT OnDeselectAll(WORD, WORD, HWND, BOOL&) { m_list.SetItemState(-1, 0, LVIS_SELECTED); UpdateStatus(); return 0; }

    LRESULT OnGridLines(WORD, WORD, HWND, BOOL&) { m_cfg.showGridLines = !m_cfg.showGridLines; ApplyGridLines(); SyncMenuChecks(); return 0; }
    LRESULT OnMarkOddEven(WORD, WORD, HWND, BOOL&) { m_cfg.markOddEvenRows = !m_cfg.markOddEvenRows; m_list.Invalidate(); SyncMenuChecks(); return 0; }
    LRESULT OnAddHeader(WORD, WORD, HWND, BOOL&) { m_cfg.addExportHeaderLine = !m_cfg.addExportHeaderLine; SyncMenuChecks(); return 0; }
    LRESULT OnShowTimeGmt(WORD, WORD, HWND, BOOL&) { m_cfg.showTimeInGmt = !m_cfg.showTimeInGmt; m_list.Invalidate(); SyncMenuChecks(); return 0; }
    LRESULT OnHideDefender(WORD, WORD, HWND, BOOL&) { m_cfg.hideWindowsDefender = !m_cfg.hideWindowsDefender; ApplyFilterAndSort(); SyncMenuChecks(); return 0; }
    LRESULT OnHideApiCompat(WORD, WORD, HWND, BOOL&) { m_cfg.hideItemsCompatibility = !m_cfg.hideItemsCompatibility; ApplyFilterAndSort(); SyncMenuChecks(); return 0; }

    LRESULT OnAutoSize(WORD, WORD, HWND, BOOL&)
    {
        for (int i = 0; i < (int)m_cfg.visibleColumns.size(); ++i) m_list.SetColumnWidth(i, LVSCW_AUTOSIZE);
        SyncWidths();
        return 0;
    }
    LRESULT OnAutoSizeHdr(WORD, WORD, HWND, BOOL&)
    {
        for (int i = 0; i < (int)m_cfg.visibleColumns.size(); ++i) m_list.SetColumnWidth(i, LVSCW_AUTOSIZE_USEHEADER);
        SyncWidths();
        return 0;
    }
    void SyncWidths()
    {
        for (size_t i = 0; i < m_cfg.visibleColumns.size(); ++i)
            if (i < m_cfg.columnWidths.size()) m_cfg.columnWidths[i] = m_list.GetColumnWidth((int)i);
    }

    LRESULT OnCopy(WORD, WORD, HWND, BOOL&)
    {
        auto sel = SelectedItems();
        if (sel.empty()) return 0;
        (void)rews::CopyTextToClipboard(m_hWnd, BuildReport(sel, m_cfg.visibleColumns, ExportFormat::Tab, expOpt()),
                                        rews::Privacy::Normal);
        return 0;
    }

    LRESULT OnCopyCell(WORD, WORD, HWND, BOOL&)
    {
        if (m_rclickRow >= 0 && m_rclickRow < Count() &&
            m_rclickCol >= 0 && m_rclickCol < (int)m_cfg.visibleColumns.size())
            (void)rews::CopyTextToClipboard(m_hWnd, Row(m_rclickRow).column(m_cfg.visibleColumns[m_rclickCol], disp()),
                                            rews::Privacy::Normal);
        return 0;
    }

    LRESULT OnSaveSelected(WORD, WORD, HWND, BOOL&) { return DoSave(SelectedItems()); }
    LRESULT OnSaveAll(WORD, WORD, HWND, BOOL&) { return DoSave(AllRows()); }

    LRESULT DoSave(std::vector<UpdateRecord> items)
    {
        if (items.empty()) items = AllRows();
        CFileDialog dlg(FALSE, L"txt", L"WinUpdatesView.txt",
            OFN_OVERWRITEPROMPT | OFN_HIDEREADONLY | OFN_PATHMUSTEXIST,
            L"Text File (*.txt)\0*.txt\0Tab Delimited Text File (*.txt)\0*.txt\0"
            L"Comma Delimited Text File (*.csv)\0*.csv\0HTML File - Horizontal (*.html)\0*.html\0"
            L"HTML File - Vertical (*.html)\0*.html\0XML File (*.xml)\0*.xml\0JSON File (*.json)\0*.json\0", m_hWnd);
        dlg.m_ofn.lpstrTitle = L"Select a filename to save";
        if (dlg.DoModal() != IDOK) return 0;
        static const ExportFormat byIdx[] = { ExportFormat::Text, ExportFormat::Tab, ExportFormat::Csv,
            ExportFormat::HtmlHorizontal, ExportFormat::HtmlVertical, ExportFormat::Xml, ExportFormat::Json };
        DWORD fi = dlg.m_ofn.nFilterIndex ? dlg.m_ofn.nFilterIndex - 1 : 0;
        WriteReport(dlg.m_szFileName, items, m_cfg.visibleColumns, byIdx[std::min<DWORD>(fi, 6)], expOpt());
        return 0;
    }

    LRESULT OnHtmlAll(WORD, WORD, HWND, BOOL&) { ShowHtml(AllRows(), ExportFormat::HtmlHorizontal); return 0; }
    LRESULT OnHtmlSel(WORD, WORD, HWND, BOOL&) { auto s = SelectedItems(); ShowHtml(s.empty() ? AllRows() : s, ExportFormat::HtmlHorizontal); return 0; }

    void ShowHtml(const std::vector<UpdateRecord>& items, ExportFormat fmt)
    {
        // Created link-safe in %TEMP% (S-M7), written, closed, then opened.
        auto report = rews::CreateTempReport(L"wuv");
        if (!report) return;
        const bool written = rews::WriteAll(report->file.get(),
                                            ReportBytes(items, m_cfg.visibleColumns, fmt, expOpt()));
        report->file.reset();
        if (written)
            ::ShellExecuteW(m_hWnd, L"open", report->path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }

    LRESULT OnChooseColumns(WORD, WORD, HWND, BOOL&)
    {
        CColumnsDlg dlg(m_cfg.visibleColumns, m_cfg.columnWidths);
        if (dlg.DoModal(m_hWnd) == IDOK)
        {
            m_cfg.visibleColumns = dlg.m_visible;
            m_cfg.columnWidths = dlg.m_widths;
            if (std::find(m_cfg.visibleColumns.begin(), m_cfg.visibleColumns.end(), m_cfg.sortColumn) == m_cfg.visibleColumns.end()
                && !m_cfg.visibleColumns.empty())
                m_cfg.sortColumn = m_cfg.visibleColumns.front();
            RebuildColumns();
            m_list.Invalidate();
        }
        return 0;
    }

    LRESULT OnProperties(WORD, WORD, HWND, BOOL&)
    {
        int i = m_list.GetNextItem(-1, LVNI_FOCUSED);
        if (i < 0 || i >= Count()) return 0;
        CPropertiesDlg dlg(Row(i), m_cfg.visibleColumns, disp());
        dlg.DoModal(m_hWnd);
        return 0;
    }

    LRESULT OnAdvanced(WORD, WORD, HWND, BOOL&)
    {
        int before = m_cfg.loadFrom;
        CAdvancedDlg dlg(m_cfg);
        if (dlg.DoModal(m_hWnd) == IDOK && m_cfg.loadFrom != before)
            Refresh();
        return 0;
    }

    LRESULT OnAbout(WORD, WORD, HWND, BOOL&) { CAboutDlg().DoModal(m_hWnd); return 0; }

    // Information URL is column 6, Support URL column 7 (S-L19). Only web links
    // are handed to the shell, never a file or command from the update data.
    LRESULT OnOpenInfoUrl(WORD, WORD, HWND, BOOL&) { OpenUrl(6); return 0; }
    LRESULT OnOpenSupportUrl(WORD, WORD, HWND, BOOL&) { OpenUrl(7); return 0; }
    void OpenUrl(int col)
    {
        int i = m_list.GetNextItem(-1, LVNI_FOCUSED);
        if (i < 0 || i >= Count()) return;
        const std::wstring url = Row(i).column(col, disp());
        if (IsWebUrl(url)) ::ShellExecuteW(m_hWnd, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }

    // ---- find -----------------------------------------------------------
    LRESULT OnFind(WORD, WORD, HWND, BOOL&)
    {
        if (m_pFind) { m_pFind->SetFocus(); return 0; }
        // The dialog deletes itself in OnFinalMessage once it exists. Until
        // Create succeeds it is owned here, so a failed Create frees it (B-L12).
        auto dlg = std::make_unique<CFindReplaceDialog>();
        if (dlg->Create(TRUE, L"", nullptr, FR_DOWN, m_hWnd) == nullptr) return 0;
        m_pFind = dlg.release();
        return 0;
    }

    void OnFindReplaceMsg(LPARAM lParam)
    {
        auto* fr = reinterpret_cast<LPFINDREPLACEW>(lParam);
        if (fr->Flags & FR_DIALOGTERM) { m_pFind = nullptr; return; }
        if (fr->Flags & FR_FINDNEXT) FindText(fr->lpstrFindWhat, (fr->Flags & FR_DOWN) != 0);
    }

    void FindText(const std::wstring& what, bool down)
    {
        if (what.empty() || m_order.empty()) return;
        std::wstring needle = what;
        std::transform(needle.begin(), needle.end(), needle.begin(), towlower);
        int start = m_list.GetNextItem(-1, LVNI_FOCUSED);
        int n = Count();
        for (int step = 1; step <= n; ++step)
        {
            int i = down ? (start + step) % n : ((start - step) % n + n) % n;
            for (int c : m_cfg.visibleColumns)
            {
                std::wstring v = Row(i).column(c, disp());
                std::transform(v.begin(), v.end(), v.begin(), towlower);
                if (v.find(needle) != std::wstring::npos)
                {
                    m_list.SetItemState(-1, 0, LVIS_SELECTED | LVIS_FOCUSED);
                    m_list.SetItemState(i, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
                    m_list.EnsureVisible(i, FALSE);
                    return;
                }
            }
        }
    }

    // ---- notifications --------------------------------------------------
    LRESULT OnDblClk(int, LPNMHDR, BOOL&) { BOOL b; OnProperties(0, 0, nullptr, b); return 0; }

    LRESULT OnRClick(int, LPNMHDR p, BOOL&)
    {
        auto* ia = reinterpret_cast<LPNMITEMACTIVATE>(p);
        m_rclickRow = ia->iItem;
        m_rclickCol = ia->iSubItem;
        HMENU menu = ::LoadMenuW(ModuleHelper::GetResourceInstance(), MAKEINTRESOURCEW(IDR_CONTEXT_MENU));
        if (!menu) return 0;
        HMENU sub = ::GetSubMenu(menu, 0);
        POINT pt; ::GetCursorPos(&pt);
        ::TrackPopupMenu(sub, TPM_LEFTALIGN, pt.x, pt.y, 0, m_hWnd, nullptr);
        ::DestroyMenu(menu);
        return 0;
    }

    void OnDestroy()
    {
        SyncWidths();
        m_cfg.placement.length = sizeof(m_cfg.placement);
        if (GetWindowPlacement(&m_cfg.placement)) m_cfg.havePlacement = true;
        m_cfg.save();
        PostQuitMessage(0);
    }
};
