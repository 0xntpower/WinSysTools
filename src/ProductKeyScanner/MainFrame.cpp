// MainFrame.cpp -- the ProductKeyScanner main window method bodies.
//
// Split out of MainFrame.h so the header carries only the class shape. The bodies
// are unchanged: the worker-thread scan over EnumerateProductKeys(), the owner-data
// ListView feed, the sort, the clipboard and save commands, the HTML report, the
// find dialog, the config load and save, and the toolbar-light fix (PinToolbarLight
// after the toolbar is made, LightToolbarFrame filling the frame with button-face).
#include "MainFrame.h"

#include "ProductKey.h"
#include "Columns.h"
#include "Export.h"
#include "Scanner.h"
#include "Dialogs.h"
#include "../common/UiUtil.h"
#include "../common/CfgIni.h"
#include "../common/Clipboard.h"
#include "../common/FileOut.h"
#include "../common/Format.h"
#include "../common/WorkerPost.h"

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

CMainFrame::CMainFrame()
{
    for (int i = 0; i < kColumnCount; ++i)
    {
        m_visible.push_back(i);
        m_widths.push_back(kColumns[i].width);
    }
}

BOOL CMainFrame::PreTranslateMessage(MSG* pMsg)
{
    if (pMsg->message == WM_KEYDOWN && pMsg->wParam == VK_ESCAPE && m_scanning.load())
    {
        m_scan.request_stop();
        return TRUE;
    }
    if (m_hAccel && ::TranslateAcceleratorW(m_hWnd, m_hAccel, pMsg))
    {
        return TRUE;
    }
    if (m_pFind && ::IsDialogMessageW(m_pFind->m_hWnd, pMsg))
    {
        return TRUE;
    }
    return CFrameWindowImpl<CMainFrame>::PreTranslateMessage(pMsg);
}

// ---- creation -----------------------------------------------------------
int CMainFrame::OnCreate(LPCREATESTRUCT)
{
    m_hAccel = ::LoadAcceleratorsW(ModuleHelper::GetResourceInstance(), MAKEINTRESOURCEW(IDR_ACCEL));

    CreateToolbar();
    m_hWndStatusBar = ::CreateStatusWindowW(WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP, L"", m_hWnd, IDC_STATUSBAR);

    m_hWndClient = m_list.Create(m_hWnd, rcDefault, nullptr,
                                 WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SHOWSELALWAYS | LVS_OWNERDATA,
                                 WS_EX_CLIENTEDGE, IDC_LISTVIEW);
    m_list.SetExtendedListViewStyle(LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_INFOTIP);

    m_images.Create(16, 16, ILC_COLOR32 | ILC_MASK, 1, 1);
    if (HICON hi = ::LoadIconW(ModuleHelper::GetResourceInstance(), MAKEINTRESOURCEW(IDI_TYPE)))
    {
        m_images.AddIcon(hi);
    }
    m_list.SetImageList(m_images, LVSIL_SMALL);

    SetWindowTextW(L"ProductKeyScanner");
    if (HICON hi = ::LoadIconW(ModuleHelper::GetResourceInstance(), MAKEINTRESOURCEW(IDI_APP)))
    {
        SetIcon(hi, TRUE);
        SetIcon(hi, FALSE);
    }

    LoadConfig();
    RebuildColumns();
    ApplyGridLines();
    ApplyFont();
    CreateSortMenu();
    UpdateMenuChecks();

    if (CMessageLoop* pLoop = _Module.GetMessageLoop())
    {
        pLoop->AddMessageFilter(this);
    }

    // The original shows the Scan Options dialog on startup (readme).
    PostMessageW(WM_COMMAND, MAKEWPARAM(ID_FILE_SCANOPTIONS, 0));
    return 0;
}

void CMainFrame::CreateToolbar()
{
    CToolBarCtrl tb;
    tb.Create(m_hWnd, rcDefault, nullptr, WS_CHILD | WS_VISIBLE | TBSTYLE_FLAT | TBSTYLE_TOOLTIPS | CCS_NODIVIDER, 0,
              IDC_TOOLBAR);
    tb.SetButtonStructSize(sizeof(TBBUTTON));
    PinToolbarLight(tb);
    tb.SetImageList(LoadToolbarImageList(ModuleHelper::GetResourceInstance(), IDB_TOOLBAR));
    // The original's nine buttons (sub_14000B5E4): a leading separator, then
    // strip image and command pairs, Sort By as a whole-button drop-down.
    struct Button
    {
        int image;
        int cmd;
        BYTE style;
    };
    constexpr Button kButtons[] = {
        {0, 0, BTNS_SEP},
        {6, ID_FILE_SCANOPTIONS, BTNS_BUTTON},
        {1, ID_FILE_SAVE, BTNS_BUTTON},
        {5, ID_VIEW_REFRESH, BTNS_BUTTON},
        {2, ID_EDIT_COPY, BTNS_BUTTON},
        {3, ID_FILE_PROPERTIES, BTNS_BUTTON},
        {0, ID_EDIT_FIND, BTNS_BUTTON},
        {7, ID_TB_SORTBY, BTNS_WHOLEDROPDOWN},
        {4, ID_FILE_EXIT, BTNS_BUTTON},
    };
    TBBUTTON b[std::size(kButtons)] = {};
    for (size_t i = 0; i < std::size(kButtons); ++i)
    {
        b[i].iBitmap = kButtons[i].image;
        b[i].idCommand = kButtons[i].cmd;
        b[i].fsState = kButtons[i].style == BTNS_SEP ? 0 : TBSTATE_ENABLED;
        b[i].fsStyle = kButtons[i].style;
    }
    tb.AddButtons(static_cast<int>(std::size(b)), b);
    m_hWndToolBar = tb;
}

// The original's Sort By submenu (sub_14000BAF0, sub_14000BFB4): one item per
// column of the table, ids from ID_SORTBY_BASE, inserted at the top of View
// with the title from string 10. The toolbar drop-down shows the same menu.
void CMainFrame::CreateSortMenu()
{
    m_sortMenu = ::CreatePopupMenu();
    if (!m_sortMenu)
    {
        return;
    }
    for (int i = 0; i < kColumnCount; ++i)
    {
        static_cast<void>(::AppendMenuW(m_sortMenu, MF_STRING, ID_SORTBY_BASE + i, kColumns[i].title));
    }
    wchar_t title[64] = {};
    if (::LoadStringW(ModuleHelper::GetResourceInstance(), IDS_SORTBY, title, static_cast<int>(std::size(title))) <= 0)
    {
        wcscpy_s(title, L"Sort By");
    }
    const HMENU view = ::GetSubMenu(GetMenu(), kViewMenuPos);
    if (!view || !::InsertMenuW(view, 0, MF_BYPOSITION | MF_POPUP, reinterpret_cast<UINT_PTR>(m_sortMenu), title))
    {
        ::DestroyMenu(m_sortMenu);
        m_sortMenu = nullptr;
    }
}

LRESULT CMainFrame::OnToolbarDropDown(int, LPNMHDR p, BOOL&)
{
    const auto* nm = reinterpret_cast<const NMTOOLBARW*>(p);
    if (nm->iItem != ID_TB_SORTBY || !m_sortMenu)
    {
        return TBDDRET_NODEFAULT;
    }
    RECT rc{};
    if (::SendMessageW(p->hwndFrom, TB_GETRECT, static_cast<WPARAM>(nm->iItem), reinterpret_cast<LPARAM>(&rc)))
    {
        ::MapWindowPoints(p->hwndFrom, nullptr, reinterpret_cast<POINT*>(&rc), 2);
        static_cast<void>(::TrackPopupMenu(m_sortMenu, TPM_VERTICAL, rc.left, rc.bottom, 0, m_hWnd, nullptr));
    }
    return TBDDRET_DEFAULT;
}

void CMainFrame::UpdateMenuChecks()
{
    if (HMENU menu = GetMenu())
    {
        ::CheckMenuItem(menu, ID_VIEW_GRIDLINES, MF_BYCOMMAND | (m_gridLines ? MF_CHECKED : MF_UNCHECKED));
        ::CheckMenuItem(menu, ID_VIEW_TOOLTIPS, MF_BYCOMMAND | (m_showInfoTip ? MF_CHECKED : MF_UNCHECKED));
        ::CheckMenuItem(menu, ID_VIEW_MARKODDEVEN, MF_BYCOMMAND | (m_markOddEven ? MF_CHECKED : MF_UNCHECKED));
        ::CheckMenuItem(menu, ID_OPTIONS_ADDHEADER, MF_BYCOMMAND | (m_addHeader ? MF_CHECKED : MF_UNCHECKED));
    }
    // The sort column carries the check, as sub_14000A828 does.
    if (m_sortMenu)
    {
        for (int i = 0; i < kColumnCount; ++i)
        {
            ::CheckMenuItem(m_sortMenu, i, MF_BYPOSITION | (i == m_sortCol ? MF_CHECKED : MF_UNCHECKED));
        }
    }
}

// ---- columns ------------------------------------------------------------
void CMainFrame::RebuildColumns()
{
    while (m_list.DeleteColumn(0))
    {
    }
    int i = 0;
    for (int c : m_visible)
    {
        const int w = (i < static_cast<int>(m_widths.size())) ? m_widths[i] : kColumns[c].width;
        m_list.InsertColumn(i, kColumns[c].title, kColumns[c].format, w);
        ++i;
    }
}

void CMainFrame::ApplyGridLines()
{
    DWORD ex = m_list.GetExtendedListViewStyle();
    ex = m_gridLines ? (ex | LVS_EX_GRIDLINES) : (ex & ~LVS_EX_GRIDLINES);
    m_list.SetExtendedListViewStyle(ex);
}

void CMainFrame::ApplyFont()
{
    if (m_font)
    {
        ::DeleteObject(m_font);
        m_font = nullptr;
    }
    if (m_haveFont)
    {
        m_font = ::CreateFontIndirectW(&m_logFont);
        m_list.SetFont(m_font, TRUE);
    }
    else
    {
        m_list.SetFont((HFONT)::GetStockObject(DEFAULT_GUI_FONT), TRUE);
    }
}

// ---- scanning (worker thread) ------------------------------------------
// The worker hands its rows over through PostOwned (Q-M17): the rows are freed
// here if the window is gone, never leaked. A stop request (Esc, Stop) ends the
// walk early and the rows found so far are still shown, as before.
void CMainFrame::StartScan()
{
    if (m_scanning.load())
    {
        return;
    }
    StopScan();
    m_items.clear();
    m_list.SetItemCount(0);
    m_list.Invalidate();
    m_scanning.store(true);
    ::SetWindowTextW(m_hWndStatusBar, L"Loading...");
    ::SetCursor(::LoadCursorW(nullptr, IDC_WAIT));
    const ScanOptions opts = m_opts;
    const HWND hwnd = m_hWnd;
    m_scan = std::jthread(
        [opts, hwnd](std::stop_token stop)
        {
            auto result = std::make_unique<std::vector<ProductKeyRecord>>(EnumerateProductKeys(opts, stop));
            static_cast<void>(rews::PostOwned(hwnd, WM_APP_SCANDONE, 0, std::move(result)));
        });
}

void CMainFrame::StopScan()
{
    m_scan.request_stop();
    if (m_scan.joinable())
    {
        m_scan.join();
    }
    rews::DrainPosted<std::vector<ProductKeyRecord>>(m_hWnd, WM_APP_SCANDONE);
}

LRESULT CMainFrame::OnScanDone(UINT, WPARAM, LPARAM lParam, BOOL&)
{
    std::unique_ptr<std::vector<ProductKeyRecord>> result = rews::TakePosted<std::vector<ProductKeyRecord>>(lParam);
    m_scanning.store(false);
    if (m_scan.joinable())
    {
        m_scan.join();
    }
    if (!result)
    {
        return 0;
    }
    m_items = std::move(*result);
    SortItems();
    m_list.SetItemCount(static_cast<int>(m_items.size()));
    m_list.Invalidate();
    UpdateStatus();
    ::SetCursor(::LoadCursorW(nullptr, IDC_ARROW));
    return 0;
}

// ---- sorting ------------------------------------------------------------
void CMainFrame::SortItems()
{
    const int col = m_sortCol, dir = m_sortAsc ? 1 : -1;
    std::stable_sort(m_items.begin(), m_items.end(),
                     [col, dir](const ProductKeyRecord& a, const ProductKeyRecord& b)
                     {
                         return dir * _wcsicmp(a.column(col).c_str(), b.column(col).c_str()) < 0;
                     });
}

LRESULT CMainFrame::OnColumnClick(int, LPNMHDR p, BOOL&)
{
    SortByColumn(m_visible[reinterpret_cast<LPNMLISTVIEW>(p)->iSubItem]);
    return 0;
}

LRESULT CMainFrame::OnSortBy(WORD, WORD id, HWND, BOOL&)
{
    SortByColumn(id - ID_SORTBY_BASE);
    return 0;
}

// A click on the sort column reverses the order, another column sorts by it.
void CMainFrame::SortByColumn(int clicked)
{
    if (clicked == m_sortCol)
    {
        m_sortAsc = !m_sortAsc;
    }
    else
    {
        m_sortCol = clicked;
        m_sortAsc = true;
    }
    SortItems();
    m_list.Invalidate();
    UpdateMenuChecks();
}

// ---- owner-data feed ----------------------------------------------------
LRESULT CMainFrame::OnGetDispInfo(int, LPNMHDR p, BOOL&)
{
    auto* di = reinterpret_cast<NMLVDISPINFOW*>(p);
    int item = di->item.iItem;
    if (item < 0 || item >= static_cast<int>(m_items.size()))
    {
        return 0;
    }
    int col = m_visible[di->item.iSubItem];
    if (di->item.mask & LVIF_TEXT)
    {
        static std::wstring text;
        text = m_items[item].column(col);
        di->item.pszText = const_cast<LPWSTR>(text.c_str());
    }
    if ((di->item.mask & LVIF_IMAGE) && di->item.iSubItem == 0)
    {
        di->item.iImage = 0;
    }
    return 0;
}

LRESULT CMainFrame::OnItemChanged(int, LPNMHDR, BOOL&)
{
    UpdateStatus();
    return 0;
}

LRESULT CMainFrame::OnCustomDraw(int, LPNMHDR p, BOOL&)
{
    auto* cd = reinterpret_cast<LPNMLVCUSTOMDRAW>(p);
    switch (cd->nmcd.dwDrawStage)
    {
    case CDDS_PREPAINT:
        return CDRF_NOTIFYITEMDRAW;
    case CDDS_ITEMPREPAINT:
        if (m_markOddEven && (cd->nmcd.dwItemSpec & 1))
        {
            cd->clrTextBk = RGB(240, 240, 240);
        }
        return CDRF_DODEFAULT;
    }
    return CDRF_DODEFAULT;
}

// ---- status -------------------------------------------------------------
void CMainFrame::UpdateStatus()
{
    const int count = static_cast<int>(m_items.size());
    const int sel = m_list.GetSelectedCount();
    const std::wstring text = sel > 0 ? rews::FormatW(L"%d item(s), %d Selected", count, sel)
                                      : rews::FormatW(L"%d item(s)", count);
    ::SetWindowTextW(m_hWndStatusBar, text.c_str());
}

// ---- selection helpers --------------------------------------------------
std::vector<int> CMainFrame::SelectedIndices()
{
    std::vector<int> v;
    for (int i = m_list.GetNextItem(-1, LVNI_SELECTED); i >= 0; i = m_list.GetNextItem(i, LVNI_SELECTED))
    {
        v.push_back(i);
    }
    return v;
}
std::vector<ProductKeyRecord> CMainFrame::SelectedItems()
{
    std::vector<ProductKeyRecord> v;
    for (int i : SelectedIndices())
    {
        v.push_back(m_items[i]);
    }
    return v;
}

// ---- commands -----------------------------------------------------------
LRESULT CMainFrame::OnScanOptions(WORD, WORD, HWND, BOOL&)
{
    CScanOptionsDlg dlg(m_opts);
    if (dlg.DoModal(m_hWnd) == IDOK)
    {
        m_opts = dlg.m_opts;
        StartScan();
    }
    return 0;
}
LRESULT CMainFrame::OnRefresh(WORD, WORD, HWND, BOOL&)
{
    StartScan();
    return 0;
}
LRESULT CMainFrame::OnStop(WORD, WORD, HWND, BOOL&)
{
    if (m_scanning.load())
    {
        m_scan.request_stop();
    }
    return 0;
}
LRESULT CMainFrame::OnExit(WORD, WORD, HWND, BOOL&)
{
    PostMessage(WM_CLOSE);
    return 0;
}

LRESULT CMainFrame::OnSelectAll(WORD, WORD, HWND, BOOL&)
{
    m_list.SetItemState(-1, LVIS_SELECTED, LVIS_SELECTED);
    UpdateStatus();
    return 0;
}
LRESULT CMainFrame::OnDeselectAll(WORD, WORD, HWND, BOOL&)
{
    m_list.SetItemState(-1, 0, LVIS_SELECTED);
    UpdateStatus();
    return 0;
}

LRESULT CMainFrame::OnGridLines(WORD, WORD, HWND, BOOL&)
{
    m_gridLines = !m_gridLines;
    ApplyGridLines();
    UpdateMenuChecks();
    return 0;
}
LRESULT CMainFrame::OnTooltips(WORD, WORD, HWND, BOOL&)
{
    m_showInfoTip = !m_showInfoTip;
    UpdateMenuChecks();
    return 0;
}
LRESULT CMainFrame::OnMarkOddEven(WORD, WORD, HWND, BOOL&)
{
    m_markOddEven = !m_markOddEven;
    UpdateMenuChecks();
    m_list.Invalidate();
    return 0;
}
LRESULT CMainFrame::OnAddHeader(WORD, WORD, HWND, BOOL&)
{
    m_addHeader = !m_addHeader;
    UpdateMenuChecks();
    return 0;
}

LRESULT CMainFrame::OnAutoSize(WORD, WORD, HWND, BOOL&)
{
    for (int i = 0; i < (int)m_visible.size(); ++i)
    {
        m_list.SetColumnWidth(i, LVSCW_AUTOSIZE);
    }
    return 0;
}
LRESULT CMainFrame::OnAutoSizeHdr(WORD, WORD, HWND, BOOL&)
{
    for (int i = 0; i < (int)m_visible.size(); ++i)
    {
        m_list.SetColumnWidth(i, LVSCW_AUTOSIZE_USEHEADER);
    }
    return 0;
}

LRESULT CMainFrame::OnSelectFont(WORD, WORD, HWND, BOOL&)
{
    LOGFONTW lf = m_haveFont ? m_logFont : LOGFONTW{};
    if (!m_haveFont)
    {
        HFONT cur = m_list.GetFont();
        if (!cur)
        {
            cur = (HFONT)::GetStockObject(DEFAULT_GUI_FONT);
        }
        ::GetObjectW(cur, sizeof(lf), &lf);
    }
    CHOOSEFONTW cf{sizeof(cf)};
    cf.hwndOwner = m_hWnd;
    cf.lpLogFont = &lf;
    cf.Flags = CF_SCREENFONTS | CF_INITTOLOGFONTSTRUCT;
    if (::ChooseFontW(&cf))
    {
        m_logFont = lf;
        m_haveFont = true;
        ApplyFont();
    }
    return 0;
}
LRESULT CMainFrame::OnDefaultFont(WORD, WORD, HWND, BOOL&)
{
    m_haveFont = false;
    ApplyFont();
    return 0;
}

LRESULT CMainFrame::OnCopy(WORD, WORD, HWND, BOOL&)
{
    auto sel = SelectedItems();
    if (sel.empty())
    {
        return 0;
    }
    static_cast<void>(rews::CopyTextToClipboard(m_hWnd, BuildReport(sel, m_visible, ExportFormat::Tab, {m_addHeader}),
                                                rews::Privacy::Secret));
    return 0;
}

// Copy Product Key (Ctrl+K): only the Product Key column of the selection.
LRESULT CMainFrame::OnCopyKey(WORD, WORD, HWND, BOOL&)
{
    std::wstring text;
    for (int i : SelectedIndices())
    {
        text += m_items[i].productKey + L"\r\n";
    }
    if (!text.empty())
    {
        static_cast<void>(rews::CopyTextToClipboard(m_hWnd, text, rews::Privacy::Secret));
    }
    return 0;
}

LRESULT CMainFrame::OnSave(WORD, WORD, HWND, BOOL&)
{
    auto sel = SelectedItems();
    if (sel.empty())
    {
        sel = m_items;
    }

    CFileDialog dlg(FALSE, L"txt", L"ProductKeys.txt", OFN_OVERWRITEPROMPT | OFN_HIDEREADONLY,
                    L"Text File (*.txt)\0*.txt\0Tab Delimited Text File (*.txt)\0*.txt\0"
                    L"JSON File (*.json)\0*.json\0HTML File - Horizontal (*.htm;*.html)\0*.htm;*.html\0"
                    L"HTML File - Vertical (*.htm;*.html)\0*.htm;*.html\0XML File (*.xml)\0*.xml\0"
                    L"Comma Delimited Text File (*.csv)\0*.csv\0",
                    m_hWnd);
    dlg.m_ofn.lpstrTitle = L"Select a filename to save";
    dlg.m_ofn.nFilterIndex = m_saveFilterIndex;
    if (dlg.DoModal() != IDOK)
    {
        return 0;
    }

    m_saveFilterIndex = dlg.m_ofn.nFilterIndex ? dlg.m_ofn.nFilterIndex : 1;
    static const ExportFormat byIndex[] = {
        ExportFormat::Text,         ExportFormat::Tab, ExportFormat::Json, ExportFormat::HtmlHorizontal,
        ExportFormat::HtmlVertical, ExportFormat::Xml, ExportFormat::Csv};
    ExportFormat fmt = byIndex[std::min<DWORD>(m_saveFilterIndex - 1, 6)];
    static_cast<void>(WriteReport(dlg.m_szFileName, sel, m_visible, fmt, {m_addHeader}));
    return 0;
}

LRESULT CMainFrame::OnHtmlAll(WORD, WORD, HWND, BOOL&)
{
    ShowHtmlReport(m_items);
    return 0;
}
LRESULT CMainFrame::OnHtmlSel(WORD, WORD, HWND, BOOL&)
{
    auto sel = SelectedItems();
    if (sel.empty())
    {
        sel = m_items;
    }
    ShowHtmlReport(sel);
    return 0;
}
void CMainFrame::ShowHtmlReport(const std::vector<ProductKeyRecord>& items)
{
    // The original writes %TEMP%\report.html. The name stays, the file is created
    // link-safe (S-M7) and deleted when the tool exits (S-M20).
    auto report = rews::CreateTempReportNamed(L"report.html");
    if (!report)
    {
        return;
    }
    const bool written = rews::WriteAll(report->file.get(), EncodeReport(items, m_visible, ExportFormat::HtmlHorizontal, {m_addHeader}));
    report->file.reset();
    m_reports.Add(report->path);
    if (written)
    {
        ::ShellExecuteW(m_hWnd, L"open", report->path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
}

LRESULT CMainFrame::OnChooseColumns(WORD, WORD, HWND, BOOL&)
{
    CColumnsDlg dlg(m_visible);
    if (dlg.DoModal(m_hWnd) == IDOK)
    {
        m_visible = dlg.m_visible;
        m_widths.clear();
        for (int c : m_visible)
        {
            m_widths.push_back(kColumns[c].width);
        }
        if (std::find(m_visible.begin(), m_visible.end(), m_sortCol) == m_visible.end() && !m_visible.empty())
        {
            m_sortCol = m_visible.front();
        }
        RebuildColumns();
        m_list.Invalidate();
    }
    return 0;
}

LRESULT CMainFrame::OnProperties(WORD, WORD, HWND, BOOL&)
{
    int i = m_list.GetNextItem(-1, LVNI_FOCUSED);
    if (i < 0 || i >= (int)m_items.size())
    {
        return 0;
    }
    CPropertiesDlg dlg(m_items[i], m_visible);
    dlg.DoModal(m_hWnd);
    return 0;
}

LRESULT CMainFrame::OnAbout(WORD, WORD, HWND, BOOL&)
{
    CAboutDlg().DoModal(m_hWnd);
    return 0;
}

LRESULT CMainFrame::OnFind(WORD, WORD, HWND, BOOL&)
{
    if (m_pFind)
    {
        m_pFind->SetFocus();
        return 0;
    }
    // WTL's find dialog deletes itself when its window goes, so ownership passes
    // to the window only once Create has made it.
    auto dlg = std::make_unique<CFindReplaceDialog>();
    if (dlg->Create(TRUE, L"", nullptr, FR_DOWN, m_hWnd) == nullptr)
    {
        return 0;
    }
    m_pFind = dlg.release();
    return 0;
}
LRESULT CMainFrame::OnFindReplace(UINT, WPARAM, LPARAM lParam, BOOL&)
{
    auto* fr = reinterpret_cast<LPFINDREPLACEW>(lParam);
    if (fr->Flags & FR_DIALOGTERM)
    {
        m_pFind = nullptr;
        return 0;
    }
    if (fr->Flags & FR_FINDNEXT)
    {
        FindNext(fr->lpstrFindWhat, (fr->Flags & FR_DOWN) != 0);
    }
    return 0;
}
void CMainFrame::FindNext(const std::wstring& needle, bool down)
{
    if (needle.empty() || m_items.empty())
    {
        return;
    }
    int start = m_list.GetNextItem(-1, LVNI_FOCUSED);
    int n = (int)m_items.size();
    std::wstring low = needle;
    std::transform(low.begin(), low.end(), low.begin(), towlower);
    for (int step = 1; step <= n; ++step)
    {
        int i = down ? (start + step) % n : (start - step + n) % n;
        std::wstring row;
        for (int c : m_visible)
        {
            row += m_items[i].column(c) + L" ";
        }
        std::transform(row.begin(), row.end(), row.begin(), towlower);
        if (row.find(low) != std::wstring::npos)
        {
            m_list.SetItemState(-1, 0, LVIS_SELECTED | LVIS_FOCUSED);
            m_list.SetItemState(i, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
            m_list.EnsureVisible(i, FALSE);
            return;
        }
    }
}

LRESULT CMainFrame::OnDblClk(int, LPNMHDR, BOOL&)
{
    BOOL b;
    OnProperties(0, 0, nullptr, b);
    return 0;
}
LRESULT CMainFrame::OnRClick(int, LPNMHDR, BOOL&)
{
    HMENU menu = ::LoadMenuW(ModuleHelper::GetResourceInstance(), MAKEINTRESOURCEW(IDR_CONTEXT_MENU));
    if (!menu)
    {
        return 0;
    }
    HMENU sub = ::GetSubMenu(menu, 0);
    POINT pt;
    ::GetCursorPos(&pt);
    ::TrackPopupMenu(sub, TPM_LEFTALIGN, pt.x, pt.y, 0, m_hWnd, nullptr);
    ::DestroyMenu(menu);
    return 0;
}

// ---- config -------------------------------------------------------------
// The original keeps settings in a .cfg INI file next to the executable,
// section [General] (path builder sub_14000D300, value table sub_1400021BC).
// Scalars are decimal, SoftwareHivePath is a string, and MainFont / Columns /
// WinPos are the original uppercase space-separated hex blobs. Columns is an
// array of (WORD width, WORD columnIndex) pairs in display order.
void CMainFrame::SetCfgPath(const std::wstring& arg)
{
    m_cfgPath = cfgini::Resolve(arg);
}

void CMainFrame::LoadConfig()
{
    m_opts.useWMI = true;
    m_opts.useBIOS = true;
    if (m_noSaveLoad)
    {
        return;
    }
    const std::wstring& p = m_cfgPath;
    m_sortCol = std::clamp(cfgini::GetInt(p, L"Sort", m_sortCol), 0, kColumnCount - 1);
    m_gridLines = cfgini::GetInt(p, L"ShowGridLines", m_gridLines) != 0;
    m_showInfoTip = cfgini::GetInt(p, L"ShowInfoTip", m_showInfoTip) != 0;
    m_markOddEven = cfgini::GetInt(p, L"MarkOddEvenRows", m_markOddEven) != 0;
    m_addHeader = cfgini::GetInt(p, L"AddExportHeaderLine", m_addHeader) != 0;
    m_saveFilterIndex = std::clamp(cfgini::GetInt(p, L"SaveFilterIndex", m_saveFilterIndex), 1, 7);
    m_opts.useWMI = cfgini::GetInt(p, L"UseWMI", m_opts.useWMI) != 0;
    m_opts.useBIOS = cfgini::GetInt(p, L"UseBIOS", m_opts.useBIOS) != 0;
    m_opts.source = (cfgini::GetInt(p, L"DataSource", 1) == 2) ? ScanSource::ExternalHive : ScanSource::CurrentSystem;
    if (std::wstring hive = cfgini::GetStr(p, L"SoftwareHivePath"); !hive.empty())
    {
        m_opts.hivePath = hive;
    }
    if (auto f = cfgini::GetBlob(p, L"MainFont"); f.size() >= sizeof(LOGFONTW))
    {
        memcpy(&m_logFont, f.data(), sizeof(LOGFONTW));
        m_haveFont = true;
    }
    if (auto cols = cfgini::GetBlob(p, L"Columns"); cols.size() >= 4)
    {
        std::vector<int> vis, wid;
        for (size_t i = 0; i + 4 <= cols.size(); i += 4)
        {
            const int w = cols[i] | (cols[i + 1] << 8);
            const int c = cols[i + 2] | (cols[i + 3] << 8);
            if (c >= 0 && c < kColumnCount)
            {
                vis.push_back(c);
                wid.push_back(w > 0 ? w : kColumns[c].width);
            }
        }
        if (!vis.empty())
        {
            m_visible = vis;
            m_widths = wid;
        }
    }
    if (auto wp = cfgini::GetBlob(p, L"WinPos"); wp.size() >= sizeof(WINDOWPLACEMENT))
    {
        WINDOWPLACEMENT pl{};
        memcpy(&pl, wp.data(), sizeof(pl));
        pl.length = sizeof(pl);
        SetWindowPlacement(&pl);
        m_startShowCmd = pl.showCmd;
    }
}

void CMainFrame::SaveConfig()
{
    if (m_noSaveLoad)
    {
        return;
    }
    const std::wstring& p = m_cfgPath;
    cfgini::PutInt(p, L"Sort", m_sortCol);
    cfgini::PutInt(p, L"ShowGridLines", m_gridLines ? 1 : 0);
    cfgini::PutInt(p, L"ShowInfoTip", m_showInfoTip ? 1 : 0);
    cfgini::PutInt(p, L"MarkOddEvenRows", m_markOddEven ? 1 : 0);
    cfgini::PutInt(p, L"AddExportHeaderLine", m_addHeader ? 1 : 0);
    cfgini::PutInt(p, L"SaveFilterIndex", m_saveFilterIndex);
    cfgini::PutInt(p, L"UseWMI", m_opts.useWMI ? 1 : 0);
    cfgini::PutInt(p, L"UseBIOS", m_opts.useBIOS ? 1 : 0);
    cfgini::PutInt(p, L"DataSource", m_opts.source == ScanSource::ExternalHive ? 2 : 1);
    cfgini::PutStr(p, L"SoftwareHivePath", m_opts.hivePath);
    // The original's one hex writer (sub_140004FE4) puts its terminator over the
    // last byte's space, so every blob ends without a trailing space.
    constexpr cfgini::BlobEnd kBlobEnd = cfgini::BlobEnd::NoTrailingSpace;
    if (m_haveFont)
    {
        cfgini::PutBlob(p, L"MainFont", &m_logFont, sizeof(m_logFont), kBlobEnd);
    }

    std::vector<BYTE> blob;
    for (size_t i = 0; i < m_visible.size(); ++i)
    {
        const int c = m_visible[i];
        int w = (i < m_widths.size()) ? m_widths[i] : kColumns[c].width;
        if (m_list.IsWindow())
        {
            const int live = m_list.GetColumnWidth(static_cast<int>(i));
            if (live > 0)
            {
                w = live;
            }
        }
        const WORD ww = static_cast<WORD>(w);
        const WORD cc = static_cast<WORD>(c);
        blob.push_back(ww & 0xFF);
        blob.push_back((ww >> 8) & 0xFF);
        blob.push_back(cc & 0xFF);
        blob.push_back((cc >> 8) & 0xFF);
    }
    if (!blob.empty())
    {
        cfgini::PutBlob(p, L"Columns", blob.data(), blob.size(), kBlobEnd);
    }

    WINDOWPLACEMENT pl{sizeof(pl)};
    GetWindowPlacement(&pl);
    cfgini::PutBlob(p, L"WinPos", &pl, sizeof(pl), kBlobEnd);
}

void CMainFrame::OnDestroy()
{
    StopScan();
    static_cast<void>(m_reports.DeleteAll());
    SaveConfig();
    if (m_font)
    {
        ::DeleteObject(m_font);
        m_font = nullptr;
    }
    PostQuitMessage(0);
}
