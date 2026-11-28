// MainFrame.h -- WTL main window for the RemoteDesktopPassView recreation.
// Visual layout (menu 102, toolbar bitmap 104, status bar, report ListView) matches
// the original resources and WM_CREATE (sub_405FD4). Logic is clean C++20 over the
// EnumerateRdpPasswords() / ParseRdpFile() model rather than the framework code.
#pragma once
#include <atlbase.h>
#include <atlapp.h>
#include <atlwin.h>
#include <atlcrack.h>
#include <atlframe.h>
#include <atlctrls.h>
#include <atldlgs.h>
#include <atlmisc.h>
#include <shellapi.h>
#include <vector>
#include <string>
#include <algorithm>
#include <memory>
#include "resource.h"
#include "../common/UiUtil.h"
#include "../common/Clipboard.h"
#include "../common/FileOut.h"
#include "../common/Format.h"
#include "RdpPassword.h"
#include "Columns.h"
#include "Export.h"
#include "Dialogs.h"

// Legacy registry root, present-but-dead in the original binary. The live settings
// store is rdpv.cfg next to the exe (see ConfigPath). Kept only for /deleteregkey.
constexpr wchar_t kConfigKey[] = L"Software\\0xntpower\\rdpv";

extern CAppModule _Module;

class CMainFrame : public CFrameWindowImpl<CMainFrame>, public CMessageFilter
{
public:
    DECLARE_FRAME_WND_CLASS(L"RemoteDesktopPassView", IDR_MAIN_MENU)

    CListViewCtrl m_list;
    CImageList    m_images;
    std::vector<RdpPassword> m_items;
    std::vector<int>      m_visible;     // visible column indices, in display order
    int  m_sortCol = 0;
    bool m_sortAsc = true;
    bool m_gridLines = true;
    bool m_showInfoTip = true;   // "Show Tooltips" (ShowInfoTip config value)
    bool m_noSaveLoad = false;   // /nosaveload: skip loading and saving settings
    int  m_saveFilterIndex = 1;
    int  m_startShowCmd = SW_SHOWNORMAL;
    std::wstring m_cfgPath;
    HACCEL m_hAccel = nullptr;
    CFindReplaceDialog* m_pFind = nullptr;  // owned by its window, it deletes itself
    rews::TempReportList m_reports;         // HTML reports, deleted at exit (S-M20)
    UINT m_findMsg = ::RegisterWindowMessageW(FINDMSGSTRINGW);  // the Find dialog's registered message

    CMainFrame()
    {
        for (int i = 0; i < kColumnCount; ++i) m_visible.push_back(i);
        m_cfgPath = ConfigPath();
    }

    // The original derives the name from the module file (strip extension, add .cfg).
    [[nodiscard]] static std::wstring ConfigPath()
    {
        wchar_t exe[MAX_PATH] = {};
        ::GetModuleFileNameW(nullptr, exe, MAX_PATH);
        std::wstring p = exe;
        if (auto dot = p.find_last_of(L'.'); dot != std::wstring::npos) p.erase(dot);
        return p + L".cfg";
    }

    BOOL PreTranslateMessage(MSG* pMsg) override
    {
        if (m_hAccel && ::TranslateAcceleratorW(m_hWnd, m_hAccel, pMsg)) return TRUE;
        if (m_pFind && ::IsDialogMessageW(m_pFind->m_hWnd, pMsg)) return TRUE;
        return CFrameWindowImpl<CMainFrame>::PreTranslateMessage(pMsg);
    }

    BEGIN_MSG_MAP(CMainFrame)
        MSG_WM_ERASEBKGND(OnEraseBkgnd)
        MSG_WM_CREATE(OnCreate)
        MSG_WM_DESTROY(OnDestroy)
        MSG_WM_DROPFILES(OnDropFiles)
        MESSAGE_HANDLER(m_findMsg, OnFindReplace)
        NOTIFY_HANDLER(IDC_LISTVIEW, LVN_GETDISPINFO, OnGetDispInfo)
        NOTIFY_HANDLER(IDC_LISTVIEW, LVN_COLUMNCLICK, OnColumnClick)
        NOTIFY_HANDLER(IDC_LISTVIEW, NM_DBLCLK, OnDblClk)
        NOTIFY_HANDLER(IDC_LISTVIEW, NM_RCLICK, OnRClick)
        NOTIFY_HANDLER(IDC_LISTVIEW, LVN_ITEMCHANGED, OnItemChanged)
        COMMAND_ID_HANDLER(ID_VIEW_REFRESH, OnRefresh)
        COMMAND_ID_HANDLER(ID_FILE_OPEN_RDP, OnOpenRdp)
        COMMAND_ID_HANDLER(ID_FILE_SAVE, OnSave)
        COMMAND_ID_HANDLER(ID_EDIT_COPY, OnCopy)
        COMMAND_ID_HANDLER(ID_EDIT_SELECTALL, OnSelectAll)
        COMMAND_ID_HANDLER(ID_EDIT_DESELECTALL, OnDeselectAll)
        COMMAND_ID_HANDLER(ID_EDIT_FIND, OnFind)
        COMMAND_ID_HANDLER(ID_VIEW_GRIDLINES, OnGridLines)
        COMMAND_ID_HANDLER(ID_VIEW_TOOLTIPS, OnTooltips)
        COMMAND_ID_HANDLER(ID_VIEW_AUTOSIZE, OnAutoSize)
        COMMAND_ID_HANDLER(ID_VIEW_COLUMNS, OnChooseColumns)
        COMMAND_ID_HANDLER(ID_VIEW_HTML_ALL, OnHtmlAll)
        COMMAND_ID_HANDLER(ID_VIEW_HTML_SEL, OnHtmlSel)
        COMMAND_ID_HANDLER(ID_FILE_PROPERTIES, OnProperties)
        COMMAND_ID_HANDLER(ID_HELP_ABOUT, OnAbout)
        COMMAND_ID_HANDLER(ID_FILE_EXIT, OnExit)
        CHAIN_MSG_MAP(CFrameWindowImpl<CMainFrame>)
    END_MSG_MAP()
    LRESULT OnEraseBkgnd(CDCHandle dc) { return FillFrameBtnFace(m_hWnd, dc); }

    // ---- creation -------------------------------------------------------
    int OnCreate(LPCREATESTRUCT)
    {
        m_hAccel = ::LoadAcceleratorsW(ModuleHelper::GetResourceInstance(), MAKEINTRESOURCEW(IDR_ACCEL));

        CreateToolbar();
        m_hWndStatusBar = ::CreateStatusWindowW(WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP,
                                                L"", m_hWnd, IDC_STATUSBAR);

        m_hWndClient = m_list.Create(m_hWnd, rcDefault, nullptr,
            WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SHOWSELALWAYS | LVS_OWNERDATA,
            WS_EX_CLIENTEDGE, IDC_LISTVIEW);
        m_list.SetExtendedListViewStyle(LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES);

        m_images.Create(16, 16, ILC_COLOR32 | ILC_MASK, 1, 1);
        if (HICON hi = ::LoadIconW(ModuleHelper::GetResourceInstance(), MAKEINTRESOURCEW(IDI_TYPE)))
            m_images.AddIcon(hi);
        m_list.SetImageList(m_images, LVSIL_SMALL);

        SetWindowTextW(L"Remote Desktop PassView");
        if (HICON hi = ::LoadIconW(ModuleHelper::GetResourceInstance(), MAKEINTRESOURCEW(IDI_APP)))
        {
            SetIcon(hi, TRUE);
            SetIcon(hi, FALSE);
        }

        ::DragAcceptFiles(m_hWnd, TRUE);

        LoadConfig();
        RebuildColumns();
        ApplyGridLines();
        UpdateMenuChecks();

        if (CMessageLoop* pLoop = _Module.GetMessageLoop())
            pLoop->AddMessageFilter(this);

        Refresh();
        return 0;
    }

    void CreateToolbar()
    {
        CToolBarCtrl tb;
        tb.Create(m_hWnd, rcDefault, nullptr,
                  WS_CHILD | WS_VISIBLE | TBSTYLE_FLAT | TBSTYLE_TOOLTIPS | CCS_NODIVIDER,
                  0, IDC_TOOLBAR);
        tb.SetButtonStructSize(sizeof(TBBUTTON));
        PinToolbarLight(tb);
        tb.SetImageList(LoadToolbarImageList(ModuleHelper::GetResourceInstance(), IDB_TOOLBAR));
        // Original order (sub_405FD4): a leading separator, then Save, Refresh,
        // Copy, Properties, Find, Exit, with bitmap indices 1, 5, 2, 3, 0, 4.
        TBBUTTON b[7] = {};
        b[0].fsStyle = TBSTYLE_SEP;
        auto set = [&](int i, int bmp, int cmd) {
            b[i].iBitmap = bmp; b[i].idCommand = cmd; b[i].fsState = TBSTATE_ENABLED; b[i].fsStyle = TBSTYLE_BUTTON;
        };
        set(1, 1, ID_FILE_SAVE);
        set(2, 5, ID_VIEW_REFRESH);
        set(3, 2, ID_EDIT_COPY);
        set(4, 3, ID_FILE_PROPERTIES);
        set(5, 0, ID_EDIT_FIND);
        set(6, 4, ID_FILE_EXIT);
        tb.AddButtons(static_cast<int>(std::size(b)), b);
        m_hWndToolBar = tb;
    }

    void UpdateMenuChecks()
    {
        if (HMENU menu = GetMenu())
        {
            ::CheckMenuItem(menu, ID_VIEW_GRIDLINES, MF_BYCOMMAND | (m_gridLines ? MF_CHECKED : MF_UNCHECKED));
            ::CheckMenuItem(menu, ID_VIEW_TOOLTIPS, MF_BYCOMMAND | (m_showInfoTip ? MF_CHECKED : MF_UNCHECKED));
        }
    }

    // ---- columns --------------------------------------------------------
    void RebuildColumns()
    {
        while (m_list.DeleteColumn(0)) {}
        int i = 0;
        for (int c : m_visible)
            m_list.InsertColumn(i++, kColumns[c].title, kColumns[c].format, kColumns[c].width);
    }

    void ApplyGridLines()
    {
        DWORD ex = m_list.GetExtendedListViewStyle();
        ex = m_gridLines ? (ex | LVS_EX_GRIDLINES) : (ex & ~LVS_EX_GRIDLINES);
        m_list.SetExtendedListViewStyle(ex);
    }

    // ---- data -----------------------------------------------------------
    void Refresh()
    {
        HCURSOR prev = ::SetCursor(::LoadCursorW(nullptr, IDC_WAIT));
        m_items = EnumerateRdpPasswords();
        SortItems();
        m_list.SetItemCount(static_cast<int>(m_items.size()));
        m_list.Invalidate();
        UpdateStatus();
        ::SetCursor(prev);
    }

    // Append a manually opened / dropped .rdp file (original keeps it until Refresh).
    void AddFile(const std::wstring& path)
    {
        RdpPassword rec;
        if (!ParseRdpFile(path, rec)) return;
        m_items.push_back(std::move(rec));
        SortItems();
        m_list.SetItemCount(static_cast<int>(m_items.size()));
        m_list.Invalidate();
        UpdateStatus();
    }

    // ---- sorting --------------------------------------------------------
    void SortItems()
    {
        const int col = m_sortCol;
        const bool asc = m_sortAsc;
        std::stable_sort(m_items.begin(), m_items.end(), [col, asc](const RdpPassword& a, const RdpPassword& b) {
            int c = _wcsicmp(a.column(col).c_str(), b.column(col).c_str());
            return asc ? (c < 0) : (c > 0);
        });
    }

    LRESULT OnColumnClick(int, LPNMHDR p, BOOL&)
    {
        int clicked = m_visible[reinterpret_cast<LPNMLISTVIEW>(p)->iSubItem];
        if (clicked == m_sortCol) m_sortAsc = !m_sortAsc;
        else { m_sortCol = clicked; m_sortAsc = true; }
        SortItems();
        m_list.Invalidate();
        return 0;
    }

    // ---- owner-data feed ------------------------------------------------
    LRESULT OnGetDispInfo(int, LPNMHDR p, BOOL&)
    {
        auto* di = reinterpret_cast<NMLVDISPINFOW*>(p);
        int item = di->item.iItem;
        if (item < 0 || item >= static_cast<int>(m_items.size())) return 0;
        int col = m_visible[di->item.iSubItem];
        if (di->item.mask & LVIF_TEXT)
        {
            static std::wstring text;
            text = m_items[item].column(col);
            di->item.pszText = const_cast<LPWSTR>(text.c_str());
        }
        if ((di->item.mask & LVIF_IMAGE) && di->item.iSubItem == 0)
            di->item.iImage = 0;
        return 0;
    }

    LRESULT OnItemChanged(int, LPNMHDR, BOOL&) { UpdateStatus(); return 0; }

    // ---- status ---------------------------------------------------------
    void UpdateStatus()
    {
        const int count = static_cast<int>(m_items.size());
        const int sel = m_list.GetSelectedCount();
        const std::wstring text = sel > 0 ? rews::FormatW(L"%d item(s), %d Selected", count, sel)
                                          : rews::FormatW(L"%d item(s)", count);
        ::SetWindowTextW(m_hWndStatusBar, text.c_str());
    }

    // ---- selection helpers ---------------------------------------------
    std::vector<int> SelectedIndices()
    {
        std::vector<int> v;
        for (int i = m_list.GetNextItem(-1, LVNI_SELECTED); i >= 0; i = m_list.GetNextItem(i, LVNI_SELECTED))
            v.push_back(i);
        return v;
    }
    std::vector<RdpPassword> SelectedItems()
    {
        std::vector<RdpPassword> v;
        for (int i : SelectedIndices()) v.push_back(m_items[i]);
        return v;
    }

    // ---- commands -------------------------------------------------------
    LRESULT OnRefresh(WORD, WORD, HWND, BOOL&) { Refresh(); return 0; }
    LRESULT OnExit(WORD, WORD, HWND, BOOL&) { PostMessage(WM_CLOSE); return 0; }

    LRESULT OnOpenRdp(WORD, WORD, HWND, BOOL&)
    {
        CFileDialog dlg(TRUE, L"rdp", nullptr, OFN_FILEMUSTEXIST | OFN_HIDEREADONLY,
            L"Remote Desktop Files (*.rdp)\0*.rdp\0All Files (*.*)\0*.*\0", m_hWnd);
        dlg.m_ofn.lpstrTitle = L"Select Remote Desktop Filename";
        if (dlg.DoModal() != IDOK) return 0;
        AddFile(dlg.m_szFileName);
        return 0;
    }

    void OnDropFiles(HDROP hDrop)
    {
        UINT n = ::DragQueryFileW(hDrop, 0xFFFFFFFF, nullptr, 0);
        for (UINT i = 0; i < n; ++i)
        {
            wchar_t path[MAX_PATH] = {};
            if (::DragQueryFileW(hDrop, i, path, MAX_PATH))
                AddFile(path);
        }
        ::DragFinish(hDrop);
    }

    LRESULT OnSelectAll(WORD, WORD, HWND, BOOL&)
    {
        m_list.SetItemState(-1, LVIS_SELECTED, LVIS_SELECTED);
        UpdateStatus();
        return 0;
    }
    LRESULT OnDeselectAll(WORD, WORD, HWND, BOOL&)
    {
        m_list.SetItemState(-1, 0, LVIS_SELECTED);
        UpdateStatus();
        return 0;
    }

    LRESULT OnGridLines(WORD, WORD, HWND, BOOL&) { m_gridLines = !m_gridLines; ApplyGridLines(); UpdateMenuChecks(); return 0; }
    LRESULT OnTooltips(WORD, WORD, HWND, BOOL&) { m_showInfoTip = !m_showInfoTip; UpdateMenuChecks(); return 0; }

    LRESULT OnAutoSize(WORD, WORD, HWND, BOOL&)
    {
        for (int i = 0; i < (int)m_visible.size(); ++i)
            m_list.SetColumnWidth(i, LVSCW_AUTOSIZE);
        return 0;
    }

    LRESULT OnCopy(WORD, WORD, HWND, BOOL&)
    {
        auto sel = SelectedItems();
        if (sel.empty()) return 0;
        static_cast<void>(rews::CopyTextToClipboard(m_hWnd, BuildReport(sel, m_visible, ExportFormat::Tab),
                                                    rews::Privacy::Secret));
        return 0;
    }

    LRESULT OnSave(WORD, WORD, HWND, BOOL&)
    {
        auto sel = SelectedItems();
        if (sel.empty()) sel = m_items;

        CFileDialog dlg(FALSE, L"txt", L"RemoteDesktopPassword.txt",
            OFN_OVERWRITEPROMPT | OFN_HIDEREADONLY,
            L"Text File (*.txt)\0*.txt\0Tab delimited text file (*.txt)\0*.txt\0"
            L"Tabular Text File (*.txt)\0*.txt\0HTML File - Horizontal (*.htm;*.html)\0*.htm;*.html\0"
            L"HTML File - Vertical (*.htm;*.html)\0*.htm;*.html\0XML File (*.xml)\0*.xml\0", m_hWnd);
        dlg.m_ofn.lpstrTitle = L"Select a filename to save";
        dlg.m_ofn.nFilterIndex = m_saveFilterIndex;
        if (dlg.DoModal() != IDOK) return 0;

        m_saveFilterIndex = dlg.m_ofn.nFilterIndex ? dlg.m_ofn.nFilterIndex : 1;
        static const ExportFormat byIndex[] = { ExportFormat::Text, ExportFormat::Tab, ExportFormat::Tabular,
            ExportFormat::HtmlHorizontal, ExportFormat::HtmlVertical, ExportFormat::Xml };
        ExportFormat fmt = byIndex[std::min<DWORD>(m_saveFilterIndex - 1, 5)];
        static_cast<void>(WriteReport(dlg.m_szFileName, sel, m_visible, fmt));
        return 0;
    }

    LRESULT OnHtmlAll(WORD, WORD, HWND, BOOL&) { ShowHtmlReport(m_items); return 0; }
    LRESULT OnHtmlSel(WORD, WORD, HWND, BOOL&)
    {
        auto sel = SelectedItems();
        if (sel.empty()) sel = m_items;
        ShowHtmlReport(sel);
        return 0;
    }

    void ShowHtmlReport(const std::vector<RdpPassword>& items)
    {
        // Created link-safe (S-M7) and deleted when the tool exits (S-M20).
        auto report = rews::CreateTempReport(L"rdp");
        if (!report) return;
        const bool written = rews::WriteAll(report->file.get(), EncodeReport(items, m_visible, ExportFormat::HtmlHorizontal));
        report->file.reset();
        m_reports.Add(report->path);
        if (written)
            ::ShellExecuteW(m_hWnd, L"open", report->path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }

    LRESULT OnChooseColumns(WORD, WORD, HWND, BOOL&)
    {
        CColumnsDlg dlg(m_visible);
        if (dlg.DoModal(m_hWnd) == IDOK)
        {
            m_visible = dlg.m_visible;
            if (std::find(m_visible.begin(), m_visible.end(), m_sortCol) == m_visible.end() && !m_visible.empty())
                m_sortCol = m_visible.front();
            RebuildColumns();
            m_list.Invalidate();
        }
        return 0;
    }

    LRESULT OnProperties(WORD, WORD, HWND, BOOL&)
    {
        int i = m_list.GetNextItem(-1, LVNI_FOCUSED);
        if (i < 0 || i >= (int)m_items.size()) return 0;
        CPropertiesDlg dlg(m_items[i], m_visible);
        dlg.DoModal(m_hWnd);
        return 0;
    }

    LRESULT OnAbout(WORD, WORD, HWND, BOOL&) { CAboutDlg().DoModal(m_hWnd); return 0; }

    LRESULT OnFind(WORD, WORD, HWND, BOOL&)
    {
        if (m_pFind) { m_pFind->SetFocus(); return 0; }
        // WTL's find dialog deletes itself when its window goes, so ownership
        // passes to the window only once Create has made it.
        auto dlg = std::make_unique<CFindReplaceDialog>();
        if (dlg->Create(TRUE, L"", nullptr, FR_DOWN, m_hWnd) == nullptr) return 0;
        m_pFind = dlg.release();
        return 0;
    }

    LRESULT OnFindReplace(UINT, WPARAM, LPARAM lParam, BOOL&)
    {
        auto* fr = reinterpret_cast<LPFINDREPLACEW>(lParam);
        if (fr->Flags & FR_DIALOGTERM) { m_pFind = nullptr; return 0; }
        if (fr->Flags & FR_FINDNEXT)   FindNext(fr->lpstrFindWhat, (fr->Flags & FR_DOWN) != 0);
        return 0;
    }

    void FindNext(const std::wstring& needle, bool down)
    {
        if (needle.empty() || m_items.empty()) return;
        int start = m_list.GetNextItem(-1, LVNI_FOCUSED);
        int n = (int)m_items.size();
        std::wstring low = needle; std::transform(low.begin(), low.end(), low.begin(), towlower);
        for (int step = 1; step <= n; ++step)
        {
            int i = down ? (start + step) % n : (start - step + n) % n;
            std::wstring row;
            for (int c : m_visible) row += m_items[i].column(c) + L" ";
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

    // ---- notifications --------------------------------------------------
    LRESULT OnDblClk(int, LPNMHDR, BOOL&) { BOOL b; OnProperties(0, 0, nullptr, b); return 0; }

    LRESULT OnRClick(int, LPNMHDR, BOOL&)
    {
        HMENU menu = ::LoadMenuW(ModuleHelper::GetResourceInstance(), MAKEINTRESOURCEW(IDR_CONTEXT_MENU));
        if (!menu) return 0;
        HMENU sub = ::GetSubMenu(menu, 0);
        POINT pt; ::GetCursorPos(&pt);
        ::TrackPopupMenu(sub, TPM_LEFTALIGN, pt.x, pt.y, 0, m_hWnd, nullptr);
        ::DestroyMenu(menu);
        return 0;
    }

    // ---- config (rdpv.cfg INI, [General], matching the original store) ----
    [[nodiscard]] static std::vector<BYTE> parseHexBytes(const std::wstring& s)
    {
        std::vector<BYTE> out;
        for (size_t i = 0; i < s.size(); )
        {
            while (i < s.size() && s[i] == L' ') ++i;
            if (i >= s.size()) break;
            out.push_back(static_cast<BYTE>(wcstoul(s.substr(i, 2).c_str(), nullptr, 16)));
            while (i < s.size() && s[i] != L' ') ++i;
        }
        return out;
    }
    [[nodiscard]] static std::wstring hexBytes(const void* data, size_t n)
    {
        const BYTE* p = static_cast<const BYTE*>(data);
        std::wstring s;
        for (size_t i = 0; i < n; ++i) s += rews::FormatW(i ? L" %02X" : L"%02X", p[i]);
        return s;
    }
    [[nodiscard]] std::wstring iniGet(const wchar_t* key)
    {
        wchar_t buf[1024] = {};
        ::GetPrivateProfileStringW(L"General", key, L"", buf, static_cast<DWORD>(std::size(buf)), m_cfgPath.c_str());
        return buf;
    }

    void LoadConfig()
    {
        if (m_noSaveLoad) return;
        m_sortCol = std::clamp(static_cast<int>(::GetPrivateProfileIntW(L"General", L"Sort", m_sortCol, m_cfgPath.c_str())), 0, kColumnCount - 1);
        m_gridLines = ::GetPrivateProfileIntW(L"General", L"ShowGridLines", m_gridLines ? 1 : 0, m_cfgPath.c_str()) != 0;
        m_showInfoTip = ::GetPrivateProfileIntW(L"General", L"ShowInfoTip", m_showInfoTip ? 1 : 0, m_cfgPath.c_str()) != 0;
        m_saveFilterIndex = std::clamp(static_cast<int>(::GetPrivateProfileIntW(L"General", L"SaveFilterIndex", m_saveFilterIndex, m_cfgPath.c_str())), 1, 6);
        auto wp = parseHexBytes(iniGet(L"WinPos"));
        if (wp.size() >= sizeof(WINDOWPLACEMENT))
        {
            WINDOWPLACEMENT p{};
            memcpy(&p, wp.data(), sizeof(p));
            p.length = sizeof(p);
            SetWindowPlacement(&p);
            m_startShowCmd = p.showCmd;
        }
    }

    void SaveConfig()
    {
        if (m_noSaveLoad) return;
        ::WritePrivateProfileStringW(L"General", L"Sort", rews::FormatW(L"%d", m_sortCol).c_str(), m_cfgPath.c_str());
        ::WritePrivateProfileStringW(L"General", L"ShowGridLines", m_gridLines ? L"1" : L"0", m_cfgPath.c_str());
        ::WritePrivateProfileStringW(L"General", L"ShowInfoTip", m_showInfoTip ? L"1" : L"0", m_cfgPath.c_str());
        ::WritePrivateProfileStringW(L"General", L"SaveFilterIndex", rews::FormatW(L"%d", m_saveFilterIndex).c_str(), m_cfgPath.c_str());
        WINDOWPLACEMENT p{ sizeof(p) };
        GetWindowPlacement(&p);
        ::WritePrivateProfileStringW(L"General", L"WinPos", hexBytes(&p, sizeof(p)).c_str(), m_cfgPath.c_str());
    }

    void OnDestroy()
    {
        SaveConfig();
        static_cast<void>(m_reports.DeleteAll());
        PostQuitMessage(0);
    }
};
