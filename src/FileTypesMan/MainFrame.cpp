// MainFrame.cpp -- the FileTypesMan main window method bodies.
//
// Split out of MainFrame.h so the header carries only the class shape. The
// bodies are unchanged: the HKCR scan that fills the two panes, the sorting and
// selection, the export and clipboard commands, the find band, the option
// toggles, the config load and save, and the toolbar-light fix (PinToolbarLight
// after the toolbar is made, OnEraseBkgnd filling the frame with button-face).
#include "MainFrame.h"

#include "FileType.h"
#include "FileAction.h"
#include "Columns.h"
#include "Export.h"
#include "Dialogs.h"
#include "../common/UiUtil.h"
#include "../common/CfgIni.h"
#include "../common/Clipboard.h"
#include "../common/FileOut.h"
#include "../common/Format.h"
#include "../common/WorkerPost.h"

#include <algorithm>
#include <memory>
#include <numeric>
#include <optional>
#include <string>
#include <vector>

CMainFrame::CMainFrame()
{
    for (int i = 0; i < kTypeColumnCount; ++i)
    {
        m_typeVis.push_back(i);
        m_typeW[i] = kTypeColumns[i].width;
    }
    for (int i = 0; i < kActionColumnCount; ++i)
    {
        m_actVis.push_back(i);
        m_actW[i] = kActionColumns[i].width;
    }
    m_cfgPath = ConfigPath();
}

std::wstring CMainFrame::ConfigPath()
{
    wchar_t exe[MAX_PATH] = {};
    ::GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring p = exe;
    size_t dot = p.find_last_of(L'.');
    if (dot != std::wstring::npos)
    {
        p.resize(dot);
    }
    return p + L".cfg";
}

BOOL CMainFrame::PreTranslateMessage(MSG* pMsg)
{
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

LRESULT CMainFrame::OnEraseBkgnd(CDCHandle dc)
{
    return FillFrameBtnFace(m_hWnd, dc);
}

// ---- creation -------------------------------------------------------
int CMainFrame::OnCreate(LPCREATESTRUCT)
{
    m_hAccel = ::LoadAcceleratorsW(ModuleHelper::GetResourceInstance(), MAKEINTRESOURCEW(IDR_ACCEL));
    CreateToolbar();
    m_hWndStatusBar = ::CreateStatusWindowW(WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP, L"", m_hWnd, IDC_STATUSBAR);
    {
        int parts[2] = {300, -1};
        ::SendMessageW(m_hWndStatusBar, SB_SETPARTS, 2, (LPARAM)parts);
    }

    m_hWndClient = m_split.Create(m_hWnd, rcDefault, nullptr, WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN);
    DWORD lvStyle = WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SHOWSELALWAYS | LVS_OWNERDATA;
    m_types.Create(m_split, rcDefault, nullptr, lvStyle, WS_EX_CLIENTEDGE, IDC_LIST_TYPES);
    m_actions.Create(m_split, rcDefault, nullptr, lvStyle, WS_EX_CLIENTEDGE, IDC_LIST_ACTIONS);
    m_types.SetExtendedListViewStyle(LVS_EX_FULLROWSELECT);
    m_actions.SetExtendedListViewStyle(LVS_EX_FULLROWSELECT);
    // The bar between the panes is 4 pixels in the original (measured on the hidden
    // desktop, 2026-11-22). Pinned, so a WTL with another default keeps it (O-H3).
    m_split.SetSplitterExtendedStyle(m_split.GetSplitterExtendedStyle() | SPLIT_FIXEDBARSIZE);
    m_split.m_cxySplitBar = kSplitBarPixels;
    m_split.SetSplitterPanes(m_types, m_actions);

    m_images.Create(16, 16, ILC_COLOR32 | ILC_MASK, 2, 2);
    if (HICON hi = (HICON)::LoadImageW(ModuleHelper::GetResourceInstance(), MAKEINTRESOURCEW(IDI_SMALL), IMAGE_ICON, 16,
                                       16, 0))
    {
        m_images.AddIcon(hi);
    }
    m_types.SetImageList(m_images, LVSIL_SMALL);
    m_actions.SetImageList(m_images, LVSIL_SMALL);

    SetWindowTextW(L"FileTypesMan");
    if (HICON hi = ::LoadIconW(ModuleHelper::GetResourceInstance(), MAKEINTRESOURCEW(IDI_APP)))
    {
        SetIcon(hi, TRUE);
        SetIcon(hi, FALSE);
    }

    LoadConfig();
    RebuildColumns(m_types, kTypeColumns, m_typeVis, m_typeW);
    RebuildColumns(m_actions, kActionColumns, m_actVis, m_actW);
    ApplyGridLines();
    UpdateMenuChecks();

    if (CMessageLoop* pLoop = _Module.GetMessageLoop())
    {
        pLoop->AddMessageFilter(this);
    }
    Refresh();
    return 0;
}

// sub_1400106C4 and sub_14001B458: the panes start one pixel below the toolbar
// and end one pixel above the status bar. The bar top sits at area * VerSplitLoc
// / 0x7FFF, recomputed at every size. A drag sets VerSplitLoc from where the bar
// was left, and once used it is kept between 2000 and 30000, as the original
// does.
void CMainFrame::UpdateLayout(BOOL bResizeBars)
{
    RECT rc{};
    GetClientRect(&rc);
    RECT bars = rc;
    UpdateBarsPosition(bars, bResizeBars);
    if (!m_split.IsWindow())
    {
        return;
    }
    const int top = bars.top + 1;
    const int area = std::max(1, static_cast<int>(bars.bottom - bars.top) - 2);
    if (m_splitPosSet >= 0 && m_splitArea > 0 && m_split.GetSplitterPos() != m_splitPosSet)
    {
        m_splitLoc = static_cast<int>(static_cast<long long>(kSplitLocScale) * m_split.GetSplitterPos() / m_splitArea);
    }
    const long long loc = std::max(0, m_splitLoc);
    const int pos = static_cast<int>(std::min<long long>(area * loc / kSplitLocScale, area));
    m_splitLoc = std::clamp(m_splitLoc, kSplitLocMin, kSplitLocMax);
    m_split.SetWindowPos(nullptr, rc.left, top, rc.right - rc.left, area, SWP_NOZORDER | SWP_NOACTIVATE);
    m_split.SetSplitterPos(pos);
    m_splitPosSet = m_split.GetSplitterPos();
    m_splitArea = area;
}

void CMainFrame::CreateToolbar()
{
    CToolBarCtrl tb;
    // The original's CreateToolbarEx style 0x50010900 has no CCS_NODIVIDER, so the
    // band carries the two-pixel divider at its top.
    tb.Create(m_hWnd, rcDefault, nullptr, WS_CHILD | WS_VISIBLE | WS_TABSTOP | TBSTYLE_FLAT | TBSTYLE_TOOLTIPS, 0,
              IDC_TOOLBAR);
    tb.SetButtonStructSize(sizeof(TBBUTTON));
    PinToolbarLight(tb);
    tb.SetImageList(LoadToolbarImageList(ModuleHelper::GetResourceInstance(), IDB_TOOLBAR));
    TBBUTTON b[9] = {};
    int n = 0;
    auto add = [&](int bmp, int cmd)
    {
        b[n].iBitmap = bmp;
        b[n].idCommand = cmd;
        b[n].fsState = TBSTATE_ENABLED;
        b[n].fsStyle = TBSTYLE_BUTTON;
        ++n;
    };
    auto sep = [&]
    {
        b[n].fsStyle = TBSTYLE_SEP;
        ++n;
    };
    add(1, ID_FILE_SAVE);
    add(5, ID_VIEW_REFRESH);
    add(2, ID_EDIT_COPY);
    add(3, ID_FILE_PROPERTIES);
    add(0, ID_EDIT_FIND);
    sep();
    add(6, ID_TB_SORT_TYPES);
    add(7, ID_TB_SORT_ACTIONS);
    add(4, ID_FILE_EXIT);
    tb.AddButtons(n, b);
    m_hWndToolBar = tb;
}

void CMainFrame::UpdateMenuChecks()
{
    HMENU m = GetMenu();
    if (!m)
    {
        return;
    }
    auto chk = [&](UINT id, bool on)
    {
        ::CheckMenuItem(m, id, MF_BYCOMMAND | (on ? MF_CHECKED : MF_UNCHECKED));
    };
    chk(ID_VIEW_GRIDLINES, m_opt.showGridLines);
    chk(ID_VIEW_TOOLTIPS, m_opt.showInfoTip);
    chk(ID_OPT_DONTLOADICONS, m_opt.dontLoadIcons);
    chk(ID_OPT_DONTLOADHANG, m_opt.dontLoadHang);
    chk(ID_OPT_MARKDISABLED, m_opt.markDisabled);
    chk(ID_OPT_AUTODESKREFRESH, m_opt.autoDeskRefresh);
    chk(ID_OPT_SHOWURL, m_opt.showUrl);
    chk(ID_OPT_EXTRACTCAPTION, m_opt.extractCaption);
    chk(ID_OPT_SHOWAPPS, m_opt.showApps);
    chk(ID_OPT_HIDEDOT, m_opt.removeDot);
    chk(ID_OPT_ADDHEADER, m_opt.addHeaderLine);
    chk(ID_VIEW_MARKODDEVEN, m_opt.markOddEven);
    chk(ID_VIEW_BLACKBG, m_opt.blackBackground);
}

// ---- columns --------------------------------------------------------
void CMainFrame::RebuildColumns(CListViewCtrl& lv, const ColumnDef* defs, const std::vector<int>& vis, const int* w)
{
    while (lv.DeleteColumn(0))
    {
    }
    int i = 0;
    for (int c : vis)
    {
        lv.InsertColumn(i++, defs[c].title, defs[c].format, w[c]);
    }
}

void CMainFrame::ApplyGridLines()
{
    for (CListViewCtrl* lv : {&m_types, &m_actions})
    {
        DWORD ex = lv->GetExtendedListViewStyle();
        ex = m_opt.showGridLines ? (ex | LVS_EX_GRIDLINES) : (ex & ~LVS_EX_GRIDLINES);
        lv->SetExtendedListViewStyle(ex);
    }
}

// ---- cell text ------------------------------------------------------
std::wstring CMainFrame::TypeCell(int row, int col) const
{
    std::wstring v = m_items[row].column(col);
    if (col == 0 && m_opt.removeDot && !v.empty() && v.front() == L'.')
    {
        v.erase(0, 1);
    }
    return v;
}

std::wstring CMainFrame::ActionCell(int row, int col) const
{
    return m_acts[row].column(col);
}

// ---- data -----------------------------------------------------------
EnumOptions CMainFrame::enumOpts() const
{
    EnumOptions e;
    e.showUrlProtocols = m_opt.showUrl;
    e.showApplications = m_opt.showApps;
    e.loadVersionInfo = true;
    e.loadOwner = true;
    return e;
}

// The HKCR scan runs on a worker (Q-M18) and hands its records back with
// PostOwned. A Refresh asked for while one runs is done once that one is in.
void CMainFrame::Refresh()
{
    if (m_scan.joinable())
    {
        m_rescan = true;
        return;
    }
    const EnumOptions opt = enumOpts();
    const HWND hwnd = m_hWnd;
    const WPARAM number = ++m_scanNumber;
    m_scan = std::jthread(
        [opt, hwnd, number]
        {
            auto items = std::make_unique<std::vector<FileType>>(EnumerateFileTypes(opt));
            static_cast<void>(rews::PostOwned(hwnd, WM_APP_TYPES, number, std::move(items)));
        });
}

LRESULT CMainFrame::OnTypesScanned(UINT, WPARAM wParam, LPARAM lParam, BOOL&)
{
    std::unique_ptr<std::vector<FileType>> items = rews::TakePosted<std::vector<FileType>>(lParam);
    if (m_scan.joinable())
    {
        m_scan.join();
    }
    if (!items || wParam != m_scanNumber)
    {
        return 0;
    }
    m_items = std::move(*items);
    ShowTypes();
    if (m_rescan)
    {
        m_rescan = false;
        Refresh();
    }
    return 0;
}

void CMainFrame::ShowTypes()
{
    HCURSOR prev = ::SetCursor(::LoadCursorW(nullptr, IDC_WAIT));
    SortTypes();
    m_types.SetItemCount((int)m_items.size());
    m_acts.clear();
    m_actions.SetItemCount(0);
    m_selectedType = -1;
    m_types.Invalidate();
    m_actions.Invalidate();
    UpdateStatus();
    ::SetCursor(prev);
    if (!m_startSelectExt.empty())
    {
        SelectExt(m_startSelectExt);
        m_startSelectExt.clear();
    }
}

void CMainFrame::RefreshActions(int typeIndex)
{
    m_selectedType = typeIndex;
    if (typeIndex < 0 || typeIndex >= (int)m_items.size())
    {
        m_acts.clear();
    }
    else
    {
        m_acts = EnumerateActions(m_items[typeIndex], m_opt.extractCaption, true);
    }
    SortActions();
    m_actions.SetItemCount((int)m_acts.size());
    m_actions.Invalidate();
    UpdateStatus();
}

// The column text is formatted once per row instead of twice per comparison
// (N-M3). The order is the original's qsort order (Columns.h).
void CMainFrame::SortTypes()
{
    SortRowsLikeOriginal(m_items, {SortKey{m_typeSort, m_typeAsc}}, kTypeTimeColumn);
}

void CMainFrame::SortActions()
{
    SortRowsLikeOriginal(m_acts, {SortKey{m_actSort, m_actAsc}}, kActionTimeColumn);
}

void CMainFrame::SelectExt(const std::wstring& ext)
{
    for (int i = 0; i < (int)m_items.size(); ++i)
    {
        if (_wcsicmp(m_items[i].key.c_str(), ext.c_str()) == 0)
        {
            m_types.SetItemState(i, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
            m_types.EnsureVisible(i, FALSE);
            RefreshActions(i);
            return;
        }
    }
}

// ---- notifications --------------------------------------------------
LRESULT CMainFrame::OnTypesDispInfo(int, LPNMHDR p, BOOL&)
{
    return FeedDispInfo(p, true);
}
LRESULT CMainFrame::OnActionsDispInfo(int, LPNMHDR p, BOOL&)
{
    return FeedDispInfo(p, false);
}

LRESULT CMainFrame::FeedDispInfo(LPNMHDR p, bool types)
{
    auto* di = reinterpret_cast<NMLVDISPINFOW*>(p);
    int item = di->item.iItem;
    const auto& vis = types ? m_typeVis : m_actVis;
    int rows = types ? (int)m_items.size() : (int)m_acts.size();
    if (item < 0 || item >= rows)
    {
        return 0;
    }
    if (di->item.iSubItem < 0 || di->item.iSubItem >= (int)vis.size())
    {
        return 0;
    }
    int col = vis[di->item.iSubItem];
    if (di->item.mask & LVIF_TEXT)
    {
        static std::wstring text;
        text = types ? TypeCell(item, col) : ActionCell(item, col);
        di->item.pszText = const_cast<LPWSTR>(text.c_str());
    }
    if ((di->item.mask & LVIF_IMAGE) && di->item.iSubItem == 0)
    {
        di->item.iImage = 0;
    }
    return 0;
}

LRESULT CMainFrame::OnTypesChanged(int, LPNMHDR p, BOOL&)
{
    auto* nm = reinterpret_cast<LPNMLISTVIEW>(p);
    if ((nm->uChanged & LVIF_STATE) && (nm->uNewState & LVIS_FOCUSED))
    {
        RefreshActions(nm->iItem);
    }
    else
    {
        UpdateStatus();
    }
    return 0;
}

LRESULT CMainFrame::OnTypesFocus(int, LPNMHDR, BOOL&)
{
    m_lastFocus = IDC_LIST_TYPES;
    return 0;
}
LRESULT CMainFrame::OnActionsFocus(int, LPNMHDR, BOOL&)
{
    m_lastFocus = IDC_LIST_ACTIONS;
    return 0;
}

LRESULT CMainFrame::OnTypesColumnClick(int, LPNMHDR p, BOOL&)
{
    int c = m_typeVis[reinterpret_cast<LPNMLISTVIEW>(p)->iSubItem];
    if (c == m_typeSort)
    {
        m_typeAsc = !m_typeAsc;
    }
    else
    {
        m_typeSort = c;
        m_typeAsc = true;
    }
    SortTypes();
    m_types.Invalidate();
    return 0;
}

LRESULT CMainFrame::OnActionsColumnClick(int, LPNMHDR p, BOOL&)
{
    int c = m_actVis[reinterpret_cast<LPNMLISTVIEW>(p)->iSubItem];
    if (c == m_actSort)
    {
        m_actAsc = !m_actAsc;
    }
    else
    {
        m_actSort = c;
        m_actAsc = true;
    }
    SortActions();
    m_actions.Invalidate();
    return 0;
}

LRESULT CMainFrame::OnTypesDblClk(int, LPNMHDR, BOOL&)
{
    BOOL b;
    OnProperties(0, 0, nullptr, b);
    return 0;
}

LRESULT CMainFrame::OnTypesRClick(int, LPNMHDR, BOOL&)
{
    ShowContext(IDR_CONTEXT_TYPES);
    return 0;
}
LRESULT CMainFrame::OnActionsRClick(int, LPNMHDR, BOOL&)
{
    ShowContext(IDR_CONTEXT_ACTIONS);
    return 0;
}

void CMainFrame::ShowContext(UINT menuId)
{
    HMENU menu = ::LoadMenuW(ModuleHelper::GetResourceInstance(), MAKEINTRESOURCEW(menuId));
    if (!menu)
    {
        return;
    }
    HMENU sub = ::GetSubMenu(menu, 0);
    POINT pt;
    ::GetCursorPos(&pt);
    ::TrackPopupMenu(sub, TPM_LEFTALIGN, pt.x, pt.y, 0, m_hWnd, nullptr);
    ::DestroyMenu(menu);
}

void CMainFrame::UpdateStatus()
{
    const int sel = m_types.GetSelectedCount();
    const int types = static_cast<int>(m_items.size());
    const std::wstring first = sel > 0 ? rews::FormatW(L"%d File Types, %d Selected", types, sel)
                                       : rews::FormatW(L"%d File Types", types);
    ::SendMessageW(m_hWndStatusBar, SB_SETTEXTW, 0, reinterpret_cast<LPARAM>(first.c_str()));
    const std::wstring second = rews::FormatW(L"%d Actions", static_cast<int>(m_acts.size()));
    ::SendMessageW(m_hWndStatusBar, SB_SETTEXTW, 1, reinterpret_cast<LPARAM>(second.c_str()));
}

// ---- focused pane helpers -------------------------------------------
bool CMainFrame::typesFocused() const
{
    return m_lastFocus == IDC_LIST_TYPES;
}
CListViewCtrl& CMainFrame::activeList()
{
    return typesFocused() ? m_types : m_actions;
}

std::vector<int> CMainFrame::SelectedIndices(CListViewCtrl& lv)
{
    std::vector<int> v;
    for (int i = lv.GetNextItem(-1, LVNI_SELECTED); i >= 0; i = lv.GetNextItem(i, LVNI_SELECTED))
    {
        v.push_back(i);
    }
    return v;
}

int CMainFrame::FocusedIndex(CListViewCtrl& lv)
{
    return lv.GetNextItem(-1, LVNI_FOCUSED);
}

ExportRequest CMainFrame::TypesRequest(bool selectedOnly)
{
    ExportRequest r;
    r.colDefs = kTypeColumns;
    r.columns = m_typeVis;
    r.reportTitle = L"File Types List";
    r.headerLine = m_opt.addHeaderLine;
    if (selectedOnly)
    {
        auto sel = SelectedIndices(m_types);
        auto rows = std::make_shared<std::vector<int>>(sel);
        r.rowCount = (int)rows->size();
        r.cell = [this, rows](int row, int col)
        {
            return TypeCell((*rows)[row], col);
        };
    }
    else
    {
        r.rowCount = (int)m_items.size();
        r.cell = [this](int row, int col)
        {
            return TypeCell(row, col);
        };
    }
    return r;
}

ExportRequest CMainFrame::ActionsRequest(bool selectedOnly)
{
    ExportRequest r;
    r.colDefs = kActionColumns;
    r.columns = m_actVis;
    r.reportTitle = L"File Types List"; // the original titles both panes so
    r.headerLine = m_opt.addHeaderLine;
    if (selectedOnly)
    {
        auto sel = SelectedIndices(m_actions);
        auto rows = std::make_shared<std::vector<int>>(sel);
        r.rowCount = (int)rows->size();
        r.cell = [this, rows](int row, int col)
        {
            return ActionCell((*rows)[row], col);
        };
    }
    else
    {
        r.rowCount = (int)m_acts.size();
        r.cell = [this](int row, int col)
        {
            return ActionCell(row, col);
        };
    }
    return r;
}

// ---- commands -------------------------------------------------------
LRESULT CMainFrame::OnRefresh(WORD, WORD, HWND, BOOL&)
{
    Refresh();
    return 0;
}
LRESULT CMainFrame::OnExit(WORD, WORD, HWND, BOOL&)
{
    PostMessage(WM_CLOSE);
    return 0;
}

LRESULT CMainFrame::OnSelectAll(WORD, WORD, HWND, BOOL&)
{
    activeList().SetItemState(-1, LVIS_SELECTED, LVIS_SELECTED);
    UpdateStatus();
    return 0;
}
LRESULT CMainFrame::OnDeselectAll(WORD, WORD, HWND, BOOL&)
{
    activeList().SetItemState(-1, 0, LVIS_SELECTED);
    UpdateStatus();
    return 0;
}

LRESULT CMainFrame::OnGridLines(WORD, WORD, HWND, BOOL&)
{
    m_opt.showGridLines = !m_opt.showGridLines;
    ApplyGridLines();
    UpdateMenuChecks();
    return 0;
}

LRESULT CMainFrame::OnAutoSize(WORD, WORD, HWND, BOOL&)
{
    CListViewCtrl& lv = activeList();
    int n = lv.GetHeader().GetItemCount();
    for (int i = 0; i < n; ++i)
    {
        lv.SetColumnWidth(i, LVSCW_AUTOSIZE);
    }
    return 0;
}

LRESULT CMainFrame::OnCopy(WORD, WORD, HWND, BOOL&)
{
    ExportRequest r = typesFocused() ? TypesRequest(true) : ActionsRequest(true);
    if (r.rowCount == 0)
    {
        r = typesFocused() ? TypesRequest(false) : ActionsRequest(false);
    }
    static_cast<void>(rews::CopyTextToClipboard(m_hWnd, BuildReport(r, ExportFormat::Tab)));
    return 0;
}

LRESULT CMainFrame::OnSave(WORD, WORD, HWND, BOOL&)
{
    bool types = typesFocused();
    ExportRequest sel = types ? TypesRequest(true) : ActionsRequest(true);
    ExportRequest req = sel.rowCount ? sel : (types ? TypesRequest(false) : ActionsRequest(false));

    CFileDialog dlg(FALSE, L"txt", types ? L"File Types.txt" : L"Actions.txt", OFN_OVERWRITEPROMPT | OFN_HIDEREADONLY,
                    L"Text File (*.txt)\0*.txt\0Tab delimited text file (*.txt)\0*.txt\0"
                    L"Tabular Text File (*.txt)\0*.txt\0HTML File - Horizontal (*.htm;*.html)\0*.htm;*.html\0"
                    L"HTML File - Vertical (*.htm;*.html)\0*.htm;*.html\0XML File (*.xml)\0*.xml\0"
                    L"Comma delimited text file (*.csv)\0*.csv\0",
                    m_hWnd);
    dlg.m_ofn.lpstrTitle = L"Select a filename to save";
    dlg.m_ofn.nFilterIndex = m_opt.saveFilterIndex;
    if (dlg.DoModal() != IDOK)
    {
        return 0;
    }
    m_opt.saveFilterIndex = dlg.m_ofn.nFilterIndex ? dlg.m_ofn.nFilterIndex : 1;
    static_cast<void>(WriteReport(dlg.m_szFileName, req, FormatFromFilterIndex(m_opt.saveFilterIndex)));
    return 0;
}

LRESULT CMainFrame::OnHtmlAll(WORD, WORD, HWND, BOOL&)
{
    ShowHtml(typesFocused() ? TypesRequest(false) : ActionsRequest(false));
    return 0;
}
LRESULT CMainFrame::OnHtmlSel(WORD, WORD, HWND, BOOL&)
{
    ExportRequest r = typesFocused() ? TypesRequest(true) : ActionsRequest(true);
    if (r.rowCount == 0)
    {
        r = typesFocused() ? TypesRequest(false) : ActionsRequest(false);
    }
    ShowHtml(r);
    return 0;
}

void CMainFrame::ShowHtml(const ExportRequest& r)
{
    // ftmXXXX.tmp.html in %TEMP% as before, created link-safe (S-M7).
    std::optional<rews::TempReport> report = rews::CreateTempReport(L"ftm", L".html");
    if (!report)
    {
        return;
    }
    const bool ok = WriteReportTo(report->file.get(), r, ExportFormat::HtmlHorizontal);
    report->file.reset();
    if (ok)
    {
        ::ShellExecuteW(m_hWnd, L"open", report->path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
}

LRESULT CMainFrame::OnChooseColumns(WORD, WORD, HWND, BOOL&)
{
    bool types = typesFocused();
    CColumnsDlg dlg(types ? kTypeColumns : kActionColumns, types ? kTypeColumnCount : kActionColumnCount,
                    types ? m_typeVis : m_actVis);
    if (dlg.DoModal(m_hWnd) == IDOK)
    {
        if (types)
        {
            m_typeVis = dlg.m_visible;
            RebuildColumns(m_types, kTypeColumns, m_typeVis, m_typeW);
            m_types.Invalidate();
        }
        else
        {
            m_actVis = dlg.m_visible;
            RebuildColumns(m_actions, kActionColumns, m_actVis, m_actW);
            m_actions.Invalidate();
        }
    }
    return 0;
}

LRESULT CMainFrame::OnProperties(WORD, WORD, HWND, BOOL&)
{
    std::vector<std::pair<std::wstring, std::wstring>> fields;
    if (typesFocused())
    {
        int i = FocusedIndex(m_types);
        if (i < 0 || i >= (int)m_items.size())
        {
            return 0;
        }
        for (int c : m_typeVis)
        {
            fields.emplace_back(kTypeColumns[c].title, TypeCell(i, c));
        }
    }
    else
    {
        int i = FocusedIndex(m_actions);
        if (i < 0 || i >= (int)m_acts.size())
        {
            return 0;
        }
        for (int c : m_actVis)
        {
            fields.emplace_back(kActionColumns[c].title, ActionCell(i, c));
        }
    }
    CPropertiesDlg(std::move(fields)).DoModal(m_hWnd);
    return 0;
}

LRESULT CMainFrame::OnTypeRegEdit(WORD, WORD, HWND, BOOL&)
{
    int i = FocusedIndex(m_types);
    if (i >= 0 && i < (int)m_items.size())
    {
        OpenRegEdit(m_items[i].registryKey());
    }
    return 0;
}

LRESULT CMainFrame::OnActionRegEdit(WORD, WORD, HWND, BOOL&)
{
    int i = FocusedIndex(m_actions);
    if (i >= 0 && i < (int)m_acts.size() && !m_acts[i].registryKey.empty())
    {
        OpenRegEdit(m_acts[i].registryKey);
    }
    return 0;
}

void CMainFrame::OpenRegEdit(const std::wstring& key)
{
    HKEY k;
    if (::RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Applets\\Regedit", 0,
                          nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) == ERROR_SUCCESS)
    {
        std::wstring last = L"Computer\\" + key;
        ::RegSetValueExW(k, L"LastKey", 0, REG_SZ, (const BYTE*)last.c_str(),
                         (DWORD)((last.size() + 1) * sizeof(wchar_t)));
        ::RegCloseKey(k);
    }
    // regedit.exe from the Windows folder by full path, never a planted copy found
    // by the search order (S-M4).
    wchar_t win[MAX_PATH] = {};
    const UINT n = ::GetWindowsDirectoryW(win, MAX_PATH);
    if (n == 0 || n >= MAX_PATH)
    {
        return;
    }
    const std::wstring regedit = std::wstring(win, n) + L"\\regedit.exe";
    ::ShellExecuteW(nullptr, L"open", regedit.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

// ---- writes (manage associations) -----------------------------------
LRESULT CMainFrame::OnDeleteExt(WORD, WORD, HWND, BOOL&)
{
    auto sel = SelectedIndices(m_types);
    if (sel.empty())
    {
        return 0;
    }
    if (::MessageBoxW(m_hWnd, L"Are you sure you want to delete the selected extensions ?", L"FileTypesMan",
                      MB_YESNO | MB_ICONQUESTION) != IDYES)
    {
        return 0;
    }
    std::vector<std::wstring> keys;
    for (int i : sel)
    {
        const FileType& t = m_items[i];
        if (!t.key.empty() && t.key.front() == L'.')
        {
            keys.push_back(t.key);
        }
    }
    LSTATUS firstError = ERROR_SUCCESS;
    std::wstring firstName;
    for (const std::wstring& k : keys)
    {
        const LSTATUS st = DeleteExtensionKey(HKEY_CLASSES_ROOT, k);
        if (st != ERROR_SUCCESS && firstError == ERROR_SUCCESS)
        {
            firstError = st;
            firstName = k;
        }
    }
    UpdateTypes(keys);
    if (firstError != ERROR_SUCCESS)
    {
        ShowWriteError(L"delete", firstName, firstError);
    }
    return 0;
}

// Re-read only the records an edit touched (N-M3): a key that is gone leaves the
// list, one that is still there (another class store still holds it) is re-read.
void CMainFrame::UpdateTypes(const std::vector<std::wstring>& keys)
{
    if (m_scan.joinable())
    {
        m_rescan = true; // a full scan is running, it is repeated once it is in
        return;
    }
    for (const std::wstring& k : keys)
    {
        auto it = std::find_if(m_items.begin(), m_items.end(),
                               [&](const FileType& t) { return _wcsicmp(t.key.c_str(), k.c_str()) == 0; });
        FileType fresh;
        const bool exists = ReadFileType(k, enumOpts(), fresh);
        if (it != m_items.end())
        {
            if (exists)
            {
                *it = std::move(fresh);
            }
            else
            {
                m_items.erase(it);
            }
        }
        else if (exists)
        {
            m_items.push_back(std::move(fresh));
        }
    }
    m_types.SetItemState(-1, 0, LVIS_SELECTED | LVIS_FOCUSED);
    ShowTypes();
}

// S-L24: the original reports nothing when a write fails. The rebuild says which
// key and why, since a silent failure looks like a done delete.
void CMainFrame::ShowWriteError(const wchar_t* verb, const std::wstring& name, LSTATUS error)
{
    wchar_t* msg = nullptr;
    ::FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                     nullptr, static_cast<DWORD>(error), 0, reinterpret_cast<LPWSTR>(&msg), 0, nullptr);
    const std::wstring text = rews::FormatW(L"Cannot %s %s.\r\n%s", verb, name.c_str(), msg ? msg : L"");
    if (msg)
    {
        ::LocalFree(msg);
    }
    ::MessageBoxW(m_hWnd, text.c_str(), L"FileTypesMan", MB_OK | MB_ICONERROR);
}

LRESULT CMainFrame::OnNewExt(WORD, WORD, HWND, BOOL&)
{
    wchar_t ext[64] = L".";
    // A tiny inline prompt reusing the Properties template is overkill here, so the
    // new extension is created from the typed text of a simple input box.
    if (!PromptText(L"Type the new file extension (for example .abc):", ext, 64))
    {
        return 0;
    }
    std::wstring e = ext;
    if (e.empty())
    {
        return 0;
    }
    if (e.front() != L'.')
    {
        e = L"." + e;
    }
    const LSTATUS st = CreateExtensionKey(HKEY_CLASSES_ROOT, e);
    if (st != ERROR_SUCCESS)
    {
        ShowWriteError(L"create", e, st);
        return 0;
    }
    UpdateTypes({e});
    SelectExt(e);
    return 0;
}

LRESULT CMainFrame::OnDeleteActions(WORD, WORD, HWND, BOOL&)
{
    auto sel = SelectedIndices(m_actions);
    if (sel.empty())
    {
        return 0;
    }
    if (::MessageBoxW(m_hWnd, L"Do you want to delete the selected actions ?", L"FileTypesMan",
                      MB_YESNO | MB_ICONQUESTION) != IDYES)
    {
        return 0;
    }
    LSTATUS firstError = ERROR_SUCCESS;
    std::wstring firstName;
    for (int i : sel)
    {
        if (m_acts[i].regSubKey.empty())
        {
            continue;
        }
        const LSTATUS st = DeleteActionKey(HKEY_CLASSES_ROOT, m_acts[i].regSubKey);
        if (st != ERROR_SUCCESS && firstError == ERROR_SUCCESS)
        {
            firstError = st;
            firstName = m_acts[i].name;
        }
    }
    if (m_selectedType >= 0)
    {
        RefreshActions(m_selectedType);
    }
    if (firstError != ERROR_SUCCESS)
    {
        ShowWriteError(L"delete the action", firstName, firstError);
    }
    return 0;
}

// Minimal modal text prompt, used by New File Extension.
bool CMainFrame::PromptText(const wchar_t* prompt, wchar_t* buf, int cch)
{
    CInputDlg dlg(prompt, buf);
    if (dlg.DoModal(m_hWnd) != IDOK)
    {
        return false;
    }
    lstrcpynW(buf, dlg.m_text.c_str(), cch);
    return true;
}

LRESULT CMainFrame::OnWebPage(WORD, WORD, HWND, BOOL&)
{
    ::ShellExecuteW(m_hWnd, L"open", L"https://github.com/0xntpower/WinSysTools", nullptr, nullptr, SW_SHOWNORMAL);
    return 0;
}

LRESULT CMainFrame::OnAbout(WORD, WORD, HWND, BOOL&)
{
    CAboutDlg().DoModal(m_hWnd);
    return 0;
}

// ---- options toggles ------------------------------------------------
LRESULT CMainFrame::OnToggleTooltips(WORD, WORD, HWND, BOOL&)
{
    m_opt.showInfoTip = !m_opt.showInfoTip;
    UpdateMenuChecks();
    return 0;
}
LRESULT CMainFrame::OnToggleDontLoadIcons(WORD, WORD, HWND, BOOL&)
{
    m_opt.dontLoadIcons = !m_opt.dontLoadIcons;
    UpdateMenuChecks();
    return 0;
}
LRESULT CMainFrame::OnToggleDontLoadHang(WORD, WORD, HWND, BOOL&)
{
    m_opt.dontLoadHang = !m_opt.dontLoadHang;
    UpdateMenuChecks();
    return 0;
}
LRESULT CMainFrame::OnToggleMarkDisabled(WORD, WORD, HWND, BOOL&)
{
    m_opt.markDisabled = !m_opt.markDisabled;
    UpdateMenuChecks();
    m_actions.Invalidate();
    return 0;
}
LRESULT CMainFrame::OnToggleAutoDesk(WORD, WORD, HWND, BOOL&)
{
    m_opt.autoDeskRefresh = !m_opt.autoDeskRefresh;
    UpdateMenuChecks();
    return 0;
}
LRESULT CMainFrame::OnToggleShowUrl(WORD, WORD, HWND, BOOL&)
{
    m_opt.showUrl = !m_opt.showUrl;
    UpdateMenuChecks();
    Refresh();
    return 0;
}
LRESULT CMainFrame::OnToggleExtractCaption(WORD, WORD, HWND, BOOL&)
{
    m_opt.extractCaption = !m_opt.extractCaption;
    UpdateMenuChecks();
    if (m_selectedType >= 0)
    {
        RefreshActions(m_selectedType);
    }
    return 0;
}
LRESULT CMainFrame::OnToggleShowApps(WORD, WORD, HWND, BOOL&)
{
    m_opt.showApps = !m_opt.showApps;
    UpdateMenuChecks();
    Refresh();
    return 0;
}
LRESULT CMainFrame::OnToggleHideDot(WORD, WORD, HWND, BOOL&)
{
    m_opt.removeDot = !m_opt.removeDot;
    UpdateMenuChecks();
    m_types.Invalidate();
    return 0;
}
LRESULT CMainFrame::OnToggleAddHeader(WORD, WORD, HWND, BOOL&)
{
    m_opt.addHeaderLine = !m_opt.addHeaderLine;
    UpdateMenuChecks();
    return 0;
}
LRESULT CMainFrame::OnToggleMarkOddEven(WORD, WORD, HWND, BOOL&)
{
    m_opt.markOddEven = !m_opt.markOddEven;
    UpdateMenuChecks();
    Invalidate();
    return 0;
}
LRESULT CMainFrame::OnToggleBlackBg(WORD, WORD, HWND, BOOL&)
{
    m_opt.blackBackground = !m_opt.blackBackground;
    UpdateMenuChecks();
    ApplyColors();
    return 0;
}

void CMainFrame::ApplyColors()
{
    COLORREF bg = m_opt.blackBackground ? RGB(0, 0, 0) : ::GetSysColor(COLOR_WINDOW);
    COLORREF fg = m_opt.blackBackground ? RGB(255, 255, 255) : ::GetSysColor(COLOR_WINDOWTEXT);
    for (CListViewCtrl* lv : {&m_types, &m_actions})
    {
        lv->SetBkColor(bg);
        lv->SetTextBkColor(bg);
        lv->SetTextColor(fg);
        lv->Invalidate();
    }
}

// ---- find -----------------------------------------------------------
LRESULT CMainFrame::OnFind(WORD, WORD, HWND, BOOL&)
{
    if (m_pFind)
    {
        m_pFind->SetFocus();
        return 0;
    }
    // WTL's CFindReplaceDialog deletes itself when its window closes, so only a
    // dialog that failed to open is deleted here (B-L12).
    m_pFind = new CFindReplaceDialog();
    if (!m_pFind->Create(TRUE, L"", nullptr, FR_DOWN, m_hWnd))
    {
        delete m_pFind;
        m_pFind = nullptr;
    }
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
    if (needle.empty())
    {
        return;
    }
    bool types = typesFocused();
    CListViewCtrl& lv = types ? m_types : m_actions;
    int n = types ? (int)m_items.size() : (int)m_acts.size();
    const auto& vis = types ? m_typeVis : m_actVis;
    if (n == 0)
    {
        return;
    }
    std::wstring low = needle;
    std::transform(low.begin(), low.end(), low.begin(), towlower);
    int start = FocusedIndex(lv);
    for (int step = 1; step <= n; ++step)
    {
        int i = down ? (start + step) % n : (start - step + n) % n;
        std::wstring row;
        for (int c : vis)
        {
            row += (types ? TypeCell(i, c) : ActionCell(i, c)) + L" ";
        }
        std::transform(row.begin(), row.end(), row.begin(), towlower);
        if (row.find(low) != std::wstring::npos)
        {
            lv.SetItemState(-1, 0, LVIS_SELECTED | LVIS_FOCUSED);
            lv.SetItemState(i, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
            lv.EnsureVisible(i, FALSE);
            if (types)
            {
                RefreshActions(i);
            }
            return;
        }
    }
}


// ---- config (.cfg INI [General]) ------------------------------------
int CMainFrame::iniInt(const wchar_t* key, int def)
{
    return cfgini::GetInt(m_cfgPath, key, def);
}
void CMainFrame::iniSetInt(const wchar_t* key, int v)
{
    cfgini::PutInt(m_cfgPath, key, v);
}
std::wstring CMainFrame::iniStr(const wchar_t* key)
{
    return cfgini::GetStr(m_cfgPath, key);
}

void CMainFrame::LoadConfig()
{
    if (m_noSaveLoad)
    {
        return;
    }
    m_opt.showGridLines = iniInt(L"ShowGridLines", 0) != 0;
    m_opt.saveFilterIndex = std::clamp(iniInt(L"SaveFilterIndex", 1), 1, 7);
    m_opt.showInfoTip = iniInt(L"ShowInfoTip", 1) != 0;
    m_opt.dontLoadIcons = iniInt(L"DontLoadIcons", 0) != 0;
    m_opt.blackBackground = iniInt(L"BlackBackground", 0) != 0;
    m_opt.dontLoadHang = iniInt(L"DontLoadHangIcons", 1) != 0;
    m_splitLoc = iniInt(L"VerSplitLoc", kSplitLocDefault);
    m_opt.markDisabled = iniInt(L"MarkDisabledActions", 1) != 0;
    m_opt.autoDeskRefresh = iniInt(L"AutoDesktopRefresh", 1) != 0;
    m_opt.showUrl = iniInt(L"ShowURLProtocols", 0) != 0;
    m_opt.extractCaption = iniInt(L"ExtractResourceCaption", 1) != 0;
    m_opt.showApps = iniInt(L"ShowApplicationsTypes", 1) != 0;
    m_opt.removeDot = iniInt(L"RemoveExtensionDot", 0) != 0;
    m_opt.addHeaderLine = iniInt(L"AddExportHeaderLine", 0) != 0;
    m_opt.markOddEven = iniInt(L"MarkOddEvenRows", 0) != 0;
    m_typeSort = std::clamp(iniInt(L"Sort", 0), 0, kTypeColumnCount - 1);
    m_actSort = std::clamp(iniInt(L"ActionsSort", 0), 0, kActionColumnCount - 1);
    if (m_startSelectExt.empty())
    {
        m_startSelectExt = iniStr(L"SelectedExt");
    }

    auto wp = parseHex(iniStr(L"WinPos"));
    if (wp.size() >= sizeof(WINDOWPLACEMENT))
    {
        WINDOWPLACEMENT p{};
        memcpy(&p, wp.data(), sizeof(p));
        p.length = sizeof(p);
        SetWindowPlacement(&p);
    }
    LoadColumns(iniStr(L"Columns"), m_typeVis, m_typeW, kTypeColumnCount);
    LoadColumns(iniStr(L"ActionsColumns"), m_actVis, m_actW, kActionColumnCount);
}

void CMainFrame::SaveConfig()
{
    if (m_noSaveLoad)
    {
        return;
    }
    iniSetInt(L"ShowGridLines", m_opt.showGridLines);
    iniSetInt(L"SaveFilterIndex", m_opt.saveFilterIndex);
    iniSetInt(L"ShowInfoTip", m_opt.showInfoTip);
    iniSetInt(L"DontLoadIcons", m_opt.dontLoadIcons);
    iniSetInt(L"BlackBackground", m_opt.blackBackground);
    iniSetInt(L"DontLoadHangIcons", m_opt.dontLoadHang);
    iniSetInt(L"VerSplitLoc", m_splitLoc);
    iniSetInt(L"MarkDisabledActions", m_opt.markDisabled);
    iniSetInt(L"AutoDesktopRefresh", m_opt.autoDeskRefresh);
    iniSetInt(L"ShowURLProtocols", m_opt.showUrl);
    iniSetInt(L"ExtractResourceCaption", m_opt.extractCaption);
    iniSetInt(L"ShowApplicationsTypes", m_opt.showApps);
    iniSetInt(L"RemoveExtensionDot", m_opt.removeDot);
    iniSetInt(L"AddExportHeaderLine", m_opt.addHeaderLine);
    iniSetInt(L"MarkOddEvenRows", m_opt.markOddEven);
    iniSetInt(L"Sort", m_typeSort);
    iniSetInt(L"ActionsSort", m_actSort);
    int sel = FocusedIndex(m_types);
    if (sel >= 0 && sel < (int)m_items.size())
    {
        ::WritePrivateProfileStringW(L"General", L"SelectedExt", m_items[sel].key.c_str(), m_cfgPath.c_str());
    }

    WINDOWPLACEMENT p{sizeof(p)};
    GetWindowPlacement(&p);
    ::WritePrivateProfileStringW(L"General", L"WinPos", hexBytes(&p, sizeof(p)).c_str(), m_cfgPath.c_str());
    SaveColumns(L"Columns", m_types, m_typeVis, m_typeW);
    SaveColumns(L"ActionsColumns", m_actions, m_actVis, m_actW);
}

void CMainFrame::LoadColumns(const std::wstring& blob, std::vector<int>& vis, int* w, int count)
{
    auto cols = parseHex(blob);
    if (cols.size() < 4)
    {
        return;
    }
    std::vector<int> v;
    for (size_t i = 0; i + 4 <= cols.size(); i += 4)
    {
        int width = cols[i] | (cols[i + 1] << 8);
        int idx = cols[i + 2] | (cols[i + 3] << 8);
        if (idx >= 0 && idx < count)
        {
            v.push_back(idx);
            if (width)
            {
                w[idx] = width;
            }
        }
    }
    if (!v.empty())
    {
        vis = v;
    }
}

void CMainFrame::SaveColumns(const wchar_t* key, CListViewCtrl& lv, std::vector<int>& vis, int* w)
{
    std::vector<BYTE> blob;
    int headerN = lv.IsWindow() ? lv.GetHeader().GetItemCount() : 0;
    for (size_t i = 0; i < vis.size(); ++i)
    {
        int c = vis[i];
        int width = (int)i < headerN ? lv.GetColumnWidth((int)i) : w[c];
        blob.push_back(width & 0xFF);
        blob.push_back((width >> 8) & 0xFF);
        blob.push_back(c & 0xFF);
        blob.push_back((c >> 8) & 0xFF);
    }
    ::WritePrivateProfileStringW(L"General", key, hexBytes(blob.data(), blob.size()).c_str(), m_cfgPath.c_str());
}

std::vector<BYTE> CMainFrame::parseHex(const std::wstring& s)
{
    std::vector<BYTE> out;
    for (size_t i = 0; i < s.size();)
    {
        while (i < s.size() && s[i] == L' ')
        {
            ++i;
        }
        if (i >= s.size())
        {
            break;
        }
        out.push_back((BYTE)wcstoul(s.substr(i, 2).c_str(), nullptr, 16));
        while (i < s.size() && s[i] != L' ')
        {
            ++i;
        }
    }
    return out;
}

std::wstring CMainFrame::hexBytes(const void* data, size_t n)
{
    const BYTE* p = (const BYTE*)data;
    std::wstring s;
    for (size_t i = 0; i < n; ++i)
    {
        s += i ? rews::FormatW(L" %02X", p[i]) : rews::FormatW(L"%02X", p[i]);
    }
    return s;
}

void CMainFrame::OnDestroy()
{
    if (m_scan.joinable())
    {
        m_scan.join(); // the scan cannot be stopped halfway, it ends in a few seconds
    }
    rews::DrainPosted<std::vector<FileType>>(m_hWnd, WM_APP_TYPES);
    SaveConfig();
    if (CMessageLoop* pLoop = _Module.GetMessageLoop())
    {
        pLoop->RemoveMessageFilter(this);
    }
    PostQuitMessage(0);
}
