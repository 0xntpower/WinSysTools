// MainFrame.cpp -- the AdInsight main window method bodies.
//
// Split out of MainFrame.h so the header carries only the class shape. The
// bodies are unchanged: the capture lifecycle that drops and arms the hook DLL,
// the pipe record handling that pairs requests with responses, the report list
// and detail pane, the draggable splitter, the find, clear, copy, save, font
// and always-on-top commands, the config load and save, and the toolbar-light
// fix (PinToolbarLight after the toolbar is made, the LightToolbarFrame mixin
// filling the frame with button-face).
#include "MainFrame.h"

#include "TraceProtocol.h"
#include "Injector.h"
#include "Dialogs.h"
#include "../common/UiUtil.h"
#include "../common/RegKey.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

BOOL CMainFrame::PreTranslateMessage(MSG* pMsg)
{
    if (m_hAccel != nullptr && ::TranslateAcceleratorW(m_hWnd, m_hAccel, pMsg))
    {
        return TRUE;
    }
    return CFrameWindowImpl<CMainFrame>::PreTranslateMessage(pMsg);
}

// ---- creation -----------------------------------------------------------
int CMainFrame::OnCreate(LPCREATESTRUCT)
{
    m_hAccel = ::LoadAcceleratorsW(ModuleHelper::GetResourceInstance(), MAKEINTRESOURCEW(IDR_MAINFRAME));
    LoadConfig();

    CreateToolbar();
    CreateSimpleStatusBar();

    m_list.Create(m_hWnd, rcDefault, nullptr,
                  WS_CHILD | WS_VISIBLE | WS_BORDER | LVS_REPORT | LVS_SHOWSELALWAYS | LVS_SINGLESEL | LVS_OWNERDATA, 0,
                  IDC_LIST);
    m_list.SetExtendedListViewStyle(LVS_EX_FULLROWSELECT | LVS_EX_LABELTIP | LVS_EX_DOUBLEBUFFER);
    BuildColumns();

    m_detail.Create(m_hWnd, rcDefault, nullptr,
                    WS_CHILD | WS_VISIBLE | WS_BORDER | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL, 0,
                    IDC_DETAIL);
    m_detail.SetFont(AtlGetDefaultGuiFont());

    if (HICON hi = static_cast<HICON>(::LoadImageW(ModuleHelper::GetResourceInstance(), MAKEINTRESOURCEW(IDI_APPICON),
                                                   IMAGE_ICON, 0, 0, LR_DEFAULTSIZE)))
    {
        SetIcon(hi, TRUE);
        SetIcon(hi, FALSE);
    }

    SetWindowTextW(L"AdInsight - Sysinternals: www.sysinternals.com");

    if (CMessageLoop* pLoop = _Module.GetMessageLoop())
    {
        pLoop->AddMessageFilter(this);
    }
    if (m_havePlacement)
    {
        SetWindowPlacement(&m_placement);
    }
    if (m_alwaysOnTop)
    {
        SetWindowPos(HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    }
    if (m_startCapture)
    {
        StartCapture();
    }
    SyncMenu();
    UpdateStatus();
    return 0;
}

void CMainFrame::CreateToolbar()
{
    CToolBarCtrl tb;
    tb.Create(m_hWnd, rcDefault, nullptr, WS_CHILD | WS_VISIBLE | TBSTYLE_FLAT | TBSTYLE_TOOLTIPS | CCS_NODIVIDER, 0,
              IDC_TOOLBAR);
    tb.SetButtonStructSize(sizeof(TBBUTTON));
    PinToolbarLight(tb);

    CImageList il;
    il.Create(16, 16, ILC_COLOR32 | ILC_MASK, 5, 2);
    const SHSTOCKICONID stock[] = {SIID_DOCASSOC, SIID_STACK, SIID_DELETE, SIID_FIND, SIID_HELP};
    for (SHSTOCKICONID id : stock)
    {
        SHSTOCKICONINFO sii = {};
        sii.cbSize = sizeof(sii);
        if (SUCCEEDED(::SHGetStockIconInfo(id, SHGSI_ICON | SHGSI_SMALLICON, &sii)) && sii.hIcon != nullptr)
        {
            il.AddIcon(sii.hIcon);
            ::DestroyIcon(sii.hIcon);
        }
    }
    tb.SetImageList(il.Detach());

    struct ButtonDef
    {
        int bmp;
        int cmd;
    };
    const ButtonDef defs[] = {
        {0, ID_CAPTURE_EVENTS}, {1, ID_CAPTURE_AUTOSCROLL}, {-1, 0}, {2, ID_EDIT_CLEAR}, {3, ID_EDIT_FIND}, {-1, 0},
        {4, ID_HELP},
    };
    std::vector<TBBUTTON> b;
    for (const ButtonDef& d : defs)
    {
        TBBUTTON t = {};
        if (d.bmp < 0)
        {
            t.fsStyle = TBSTYLE_SEP;
        }
        else
        {
            t.iBitmap = d.bmp;
            t.idCommand = d.cmd;
            t.fsState = TBSTATE_ENABLED;
            t.fsStyle = TBSTYLE_BUTTON;
        }
        b.push_back(t);
    }
    tb.AddButtons(static_cast<int>(b.size()), b.data());
    tb.AutoSize();
    m_hWndToolBar = tb;
}

void CMainFrame::BuildColumns()
{
    struct ColDef
    {
        const wchar_t* title;
        int width;
        int fmt;
    };
    // The original's main list columns, in order.
    const ColDef cols[kColCount] = {
        {L"ID", 50, LVCFMT_RIGHT},       {L"Process", 140, LVCFMT_LEFT},
        {L"Request", 140, LVCFMT_LEFT},  {L"Domain Controller", 120, LVCFMT_LEFT},
        {L"User", 150, LVCFMT_LEFT},     {L"Input", 240, LVCFMT_LEFT},
        {L"Output", 110, LVCFMT_LEFT},   {L"Result", 60, LVCFMT_RIGHT},
        {L"Duration", 80, LVCFMT_RIGHT},
    };
    for (int i = 0; i < kColCount; ++i)
    {
        m_list.InsertColumn(i, cols[i].title, cols[i].fmt, cols[i].width);
    }
}

// ---- record handling ----------------------------------------------------
// One wake-up per batch (I-L1): every record received so far is applied, then
// the owner-data list is resized and scrolled once.
LRESULT CMainFrame::OnRecord(UINT, WPARAM, LPARAM, BOOL&)
{
    const std::vector<adin::TraceRecord> batch = m_pipe.Take();
    if (batch.empty())
    {
        return 0;
    }
    const size_t before = m_rows.size();
    for (const adin::TraceRecord& rec : batch)
    {
        if (static_cast<adin::Phase>(rec.phase) == adin::Phase::Request)
        {
            AddRequest(rec);
        }
        else
        {
            MergeResponse(rec);
        }
    }
    const int count = static_cast<int>(m_rows.size());
    if (m_rows.size() != before)
    {
        m_list.SetItemCountEx(count, LVSICF_NOSCROLL | LVSICF_NOINVALIDATEALL);
        if (m_autoscroll && count > 0)
        {
            m_list.EnsureVisible(count - 1, FALSE);
        }
    }
    m_list.Invalidate(FALSE); // responses change cells of rows already shown
    UpdateStatus();
    return 0;
}

bool CMainFrame::IsBindOp(const wchar_t* op)
{
    return wcsstr(op, L"bind") != nullptr;
}
bool CMainFrame::IsConnectOp(const wchar_t* op)
{
    return wcsncmp(op, L"ldap_init", 9) == 0 || wcscmp(op, L"ldap_connect") == 0;
}

void CMainFrame::AddRequest(const adin::TraceRecord& rec)
{
    m_seqIndex[rec.seq] = m_rows.size();
    m_rows.push_back(Row{rec, false});
}

void CMainFrame::MergeResponse(const adin::TraceRecord& rec)
{
    auto it = m_seqIndex.find(rec.seq);
    if (it == m_seqIndex.end())
    {
        return;
    }
    const size_t i = it->second;
    m_seqIndex.erase(it); // one response per request, so the entry is done
    if (i >= m_rows.size())
    {
        return;
    }
    m_rows[i].rec.resultCode = rec.resultCode;
    m_rows[i].rec.durationUs = rec.durationUs;
    m_rows[i].responded = true;

    if (m_list.GetSelectedIndex() == static_cast<int>(i))
    {
        ShowDetail(static_cast<int>(i));
    }
}

// The cells as the list showed them when it held its own text: Domain
// Controller only for connect calls, User only for binds, Result and Duration
// once the response has arrived.
std::wstring CMainFrame::CellText(const Row& row, int col) const
{
    const adin::TraceRecord& r = row.rec;
    wchar_t buf[32] = {};
    switch (col)
    {
    case 0:
        swprintf_s(buf, L"%u", r.seq);
        return buf;
    case 1:
        return r.process;
    case 2:
        return r.operation;
    case 3:
        return IsConnectOp(r.operation) ? std::wstring(r.dn) : std::wstring();
    case 4:
        return IsBindOp(r.operation) ? std::wstring(r.dn) : std::wstring();
    case 5:
        return r.detail;
    case 7:
        if (row.responded)
        {
            swprintf_s(buf, L"%d", r.resultCode);
            return buf;
        }
        return {};
    case 8:
        if (row.responded)
        {
            swprintf_s(buf, L"%llu", static_cast<unsigned long long>(r.durationUs));
            return buf;
        }
        return {};
    default:
        return {};
    }
}

LRESULT CMainFrame::OnGetDispInfo(int, LPNMHDR p, BOOL& handled)
{
    if (p->hwndFrom != m_list.m_hWnd)
    {
        handled = FALSE;
        return 0;
    }
    auto* di = reinterpret_cast<NMLVDISPINFOW*>(p);
    const int item = di->item.iItem;
    if (item < 0 || static_cast<size_t>(item) >= m_rows.size() || (di->item.mask & LVIF_TEXT) == 0)
    {
        return 0;
    }
    static std::wstring text;
    text = CellText(m_rows[static_cast<size_t>(item)], di->item.iSubItem);
    di->item.pszText = const_cast<LPWSTR>(text.c_str());
    return 0;
}
std::wstring CMainFrame::FormatTime(uint64_t ft100ns)
{
    if (ft100ns == 0)
    {
        return std::wstring();
    }
    FILETIME ft = {static_cast<DWORD>(ft100ns & 0xFFFFFFFF), static_cast<DWORD>(ft100ns >> 32)};
    SYSTEMTIME utc = {};
    SYSTEMTIME local = {};
    if (!::FileTimeToSystemTime(&ft, &utc) || !::SystemTimeToTzSpecificLocalTime(nullptr, &utc, &local))
    {
        return std::wstring();
    }
    wchar_t buf[64] = {};
    swprintf_s(buf, L"%02d:%02d:%02d.%03d", local.wHour, local.wMinute, local.wSecond, local.wMilliseconds);
    return buf;
}

LRESULT CMainFrame::OnPipeConnect(UINT, WPARAM, LPARAM, BOOL&)
{
    UpdateStatus();
    return 0;
}

LRESULT CMainFrame::OnPipeError(UINT, WPARAM, LPARAM lp, BOOL&)
{
    if (const wchar_t* text = reinterpret_cast<const wchar_t*>(lp))
    {
        ::MessageBoxW(m_hWnd, text, L"AdInsight", MB_ICONWARNING);
    }
    return 0;
}

// ---- detail pane --------------------------------------------------------
LRESULT CMainFrame::OnListItemChanged(int, LPNMHDR p, BOOL& handled)
{
    auto* nm = reinterpret_cast<LPNMLISTVIEW>(p);
    if (p->hwndFrom == m_list.m_hWnd && (nm->uNewState & LVIS_SELECTED) != 0)
    {
        ShowDetail(nm->iItem);
    }
    handled = FALSE;
    return 0;
}

void CMainFrame::ShowDetail(int i)
{
    if (i < 0 || i >= static_cast<int>(m_rows.size()))
    {
        return;
    }
    const adin::TraceRecord& r = m_rows[static_cast<size_t>(i)].rec;
    std::wstring t;
    t += L"Operation:\t";
    t += r.operation;
    t += L"\r\nProcess:\t";
    t += r.process;
    wchar_t num[48] = {};
    swprintf_s(num, L" (PID %u)", r.pid);
    t += num;
    t += L"\r\nDN:\t";
    t += r.dn;
    t += L"\r\nRequest:\t";
    t += r.detail;
    t += L"\r\nResult:\t";
    swprintf_s(num, L"%d", r.resultCode);
    t += num;
    t += L"\r\nDuration:\t";
    swprintf_s(num, L"%llu us", static_cast<unsigned long long>(r.durationUs));
    t += num;
    m_detail.SetWindowTextW(t.c_str());
}

// ---- capture ------------------------------------------------------------
LRESULT CMainFrame::OnCapture(WORD, WORD, HWND, BOOL&)
{
    if (m_capturing)
    {
        StopCapture();
    }
    else
    {
        StartCapture();
    }
    SyncMenu();
    UpdateStatus();
    return 0;
}

void CMainFrame::StartCapture()
{
    if (!m_hookFile.valid())
    {
        m_hookFile = adin::ExtractHookDll();
        if (!m_hookFile.valid())
        {
            ::MessageBoxW(m_hWnd, L"Cannot write out extracted DLL", L"AdInsight error", MB_ICONERROR);
            return;
        }
    }
    if (!m_pipe.Start(m_hWnd)) // a create failure later arrives as kMsgError
    {
        ::MessageBoxW(m_hWnd, L"Could not open the capture pipe.", L"AdInsight error", MB_ICONERROR);
        return;
    }
    // Load the DLL into our own process and arm it, matching the original's
    // LoadLibrary plus AdmonTraceInit plus AdmonMonitorStart sequence.
    if (m_hook.module == nullptr)
    {
        static_cast<void>(adin::LoadSelf(m_hookFile.path, m_hook)); // a failed load leaves the exports null
    }
    if (m_hook.traceInit != nullptr)
    {
        m_hook.traceInit(nullptr, nullptr, nullptr, 0);
    }
    if (m_hook.monitorStart != nullptr)
    {
        m_hook.monitorStart();
    }
    m_capturing = true;
}

void CMainFrame::StopCapture()
{
    if (m_hook.monitorStop != nullptr)
    {
        m_hook.monitorStop();
    }
    m_pipe.Stop();
    m_capturing = false;
}

LRESULT CMainFrame::OnAutoscroll(WORD, WORD, HWND, BOOL&)
{
    m_autoscroll = !m_autoscroll;
    SyncMenu();
    return 0;
}

LRESULT CMainFrame::OnClear(WORD, WORD, HWND, BOOL&)
{
    m_rows.clear();
    m_seqIndex.clear();
    m_list.SetItemCount(0);
    m_detail.SetWindowTextW(L"");
    UpdateStatus();
    return 0;
}

// Inject the hook DLL into a process by PID. Used only against a benign
// test process spawned for validation.
LRESULT CMainFrame::OnInject(WORD, WORD, HWND, BOOL&)
{
    CFindDlg dlg(L"Process id (PID) to inject into:");
    if (dlg.DoModal(m_hWnd) != IDOK || dlg.m_text.empty())
    {
        return 0;
    }
    if (!m_capturing)
    {
        StartCapture();
        SyncMenu();
    }
    const DWORD pid = static_cast<DWORD>(_wtoi(dlg.m_text.c_str()));
    if (pid == 0)
    {
        return 0;
    }
    if (!m_hookFile.valid() || !adin::InjectIntoPid(pid, m_hookFile.path, ::GetCurrentProcessId()))
    {
        ::MessageBoxW(m_hWnd, L"Injection into the target process failed.", L"AdInsight", MB_ICONWARNING);
    }
    return 0;
}

LRESULT CMainFrame::OnFind(WORD, WORD, HWND, BOOL&)
{
    CFindDlg dlg(L"Find what:");
    if (dlg.DoModal(m_hWnd) != IDOK || dlg.m_text.empty())
    {
        return 0;
    }
    std::wstring needle = dlg.m_text;
    std::transform(needle.begin(), needle.end(), needle.begin(), towlower);
    const int start = m_list.GetSelectedIndex();
    const int count = static_cast<int>(m_rows.size());
    for (int step = 1; step <= count; ++step)
    {
        const int i = (start + step) % count;
        if (RowMatches(m_rows[static_cast<size_t>(i)].rec, needle))
        {
            m_list.SelectItem(i);
            m_list.EnsureVisible(i, FALSE);
            return 0;
        }
    }
    ::MessageBeep(MB_ICONASTERISK);
    return 0;
}

bool CMainFrame::RowMatches(const adin::TraceRecord& r, const std::wstring& needle)
{
    std::wstring hay = std::wstring(r.process) + L" " + r.operation + L" " + r.dn + L" " + r.detail;
    std::transform(hay.begin(), hay.end(), hay.begin(), towlower);
    return hay.find(needle) != std::wstring::npos;
}

LRESULT CMainFrame::OnCopy(WORD, WORD, HWND, BOOL&)
{
    const int i = m_list.GetSelectedIndex();
    if (i < 0 || i >= static_cast<int>(m_rows.size()))
    {
        return 0;
    }
    const adin::TraceRecord& r = m_rows[static_cast<size_t>(i)].rec;
    std::wstring line = std::wstring(r.operation) + L"\t" + r.process + L"\t" + r.dn + L"\t" + r.detail;
    CopyToClipboard(line);
    return 0;
}

void CMainFrame::CopyToClipboard(const std::wstring& s)
{
    if (!::OpenClipboard(m_hWnd))
    {
        return;
    }
    ::EmptyClipboard();
    const size_t bytes = (s.size() + 1) * sizeof(wchar_t);
    if (HGLOBAL h = ::GlobalAlloc(GMEM_MOVEABLE, bytes))
    {
        if (void* p = ::GlobalLock(h))
        {
            memcpy(p, s.c_str(), bytes);
            ::GlobalUnlock(h);
            ::SetClipboardData(CF_UNICODETEXT, h);
        }
    }
    ::CloseClipboard();
}

LRESULT CMainFrame::OnSave(WORD, WORD, HWND, BOOL&)
{
    wchar_t path[MAX_PATH] = L"adinsight.txt";
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = m_hWnd;
    ofn.lpstrFilter = L"Text files\0*.txt\0All files\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = L"txt";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    if (::GetSaveFileNameW(&ofn))
    {
        SaveToFile(path);
    }
    return 0;
}

void CMainFrame::SaveToFile(const wchar_t* path)
{
    HANDLE f = ::CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE)
    {
        return;
    }
    const unsigned char bom[2] = {0xFF, 0xFE};
    DWORD written = 0;
    ::WriteFile(f, bom, 2, &written, nullptr);
    auto emit = [&](const std::wstring& s)
    {
        ::WriteFile(f, s.data(), static_cast<DWORD>(s.size() * sizeof(wchar_t)), &written, nullptr);
    };
    emit(L"#\tProcess\tPID\tOperation\tDN\tTime\tResult\tDuration(us)\r\n");
    for (const Row& row : m_rows)
    {
        const adin::TraceRecord& r = row.rec;
        wchar_t head[64] = {};
        swprintf_s(head, L"%u\t", r.seq);
        std::wstring line = head;
        line += std::wstring(r.process) + L"\t";
        swprintf_s(head, L"%u\t", r.pid);
        line += head;
        line += std::wstring(r.operation) + L"\t" + r.dn + L"\t" + FormatTime(r.fileTime) + L"\t";
        swprintf_s(head, L"%d\t%llu\r\n", r.resultCode, static_cast<unsigned long long>(r.durationUs));
        line += head;
        emit(line);
    }
    ::CloseHandle(f);
}

// Out of scope, kept for menu fidelity. Documented in analysis/AdInsight.md.
LRESULT CMainFrame::OnSelectColumns(WORD, WORD, HWND, BOOL&)
{
    ::MessageBoxW(m_hWnd, L"Column selection is out of scope in this recreation.", L"AdInsight", MB_ICONINFORMATION);
    return 0;
}
LRESULT CMainFrame::OnFilter(WORD, WORD, HWND, BOOL&)
{
    ::MessageBoxW(m_hWnd, L"Process and class filtering is out of scope in this recreation.", L"AdInsight",
                  MB_ICONINFORMATION);
    return 0;
}

LRESULT CMainFrame::OnFont(WORD, WORD, HWND, BOOL&)
{
    LOGFONTW lf = {};
    ::GetObjectW(AtlGetDefaultGuiFont(), sizeof(lf), &lf);
    CHOOSEFONTW cf = {};
    cf.lStructSize = sizeof(cf);
    cf.hwndOwner = m_hWnd;
    cf.lpLogFont = &lf;
    cf.Flags = CF_SCREENFONTS | CF_INITTOLOGFONTSTRUCT;
    if (::ChooseFontW(&cf))
    {
        m_listFont = ::CreateFontIndirectW(&lf);
        m_list.SetFont(m_listFont);
        m_detail.SetFont(m_listFont);
    }
    return 0;
}

LRESULT CMainFrame::OnAlwaysOnTop(WORD, WORD, HWND, BOOL&)
{
    m_alwaysOnTop = !m_alwaysOnTop;
    SetWindowPos(m_alwaysOnTop ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    SyncMenu();
    return 0;
}

LRESULT CMainFrame::OnExit(WORD, WORD, HWND, BOOL&)
{
    PostMessage(WM_CLOSE);
    return 0;
}
LRESULT CMainFrame::OnAbout(WORD, WORD, HWND, BOOL&)
{
    CAboutDlg().DoModal(m_hWnd);
    return 0;
}
LRESULT CMainFrame::OnHelp(WORD, WORD, HWND, BOOL&)
{
    ::ShellExecuteW(m_hWnd, L"open", L"https://learn.microsoft.com/sysinternals/downloads/adinsight", nullptr, nullptr,
                    SW_SHOWNORMAL);
    return 0;
}

void CMainFrame::SyncMenu()
{
    CMenuHandle menu = GetMenu();
    if (menu.IsNull())
    {
        return;
    }
    menu.CheckMenuItem(ID_CAPTURE_EVENTS, MF_BYCOMMAND | (m_capturing ? MF_CHECKED : MF_UNCHECKED));
    menu.CheckMenuItem(ID_CAPTURE_AUTOSCROLL, MF_BYCOMMAND | (m_autoscroll ? MF_CHECKED : MF_UNCHECKED));
    menu.CheckMenuItem(ID_OPT_ALWAYSONTOP, MF_BYCOMMAND | (m_alwaysOnTop ? MF_CHECKED : MF_UNCHECKED));
}

void CMainFrame::UpdateStatus()
{
    if (m_hWndStatusBar == nullptr)
    {
        return;
    }
    wchar_t buf[128] = {};
    swprintf_s(buf, L"%s   Events: %d", m_capturing ? L"Capturing" : L"Not capturing", static_cast<int>(m_rows.size()));
    ::SendMessageW(m_hWndStatusBar, SB_SETTEXTW, 0, reinterpret_cast<LPARAM>(buf));
}

// ---- layout -------------------------------------------------------------
void CMainFrame::OnSize(UINT, CSize)
{
    if (m_hWndToolBar != nullptr)
    {
        ::SendMessageW(m_hWndToolBar, TB_AUTOSIZE, 0, 0);
    }
    if (m_hWndStatusBar != nullptr)
    {
        ::SendMessageW(m_hWndStatusBar, WM_SIZE, 0, 0);
    }
    CRect rc;
    GetClientRect(&rc);
    const int top = BandHeight(m_hWndToolBar);
    const int bottom = rc.bottom - BandHeight(m_hWndStatusBar);
    const int usable = bottom - top;
    if (usable < 80)
    {
        return;
    }
    if (m_splitY < 60 || m_splitY > usable - 40)
    {
        m_splitY = usable * 7 / 10;
    }
    m_list.SetWindowPos(nullptr, 0, top, rc.right, m_splitY, SWP_NOZORDER);
    const int detailTop = top + m_splitY + kSplitBar;
    m_detail.SetWindowPos(nullptr, 0, detailTop, rc.right, bottom - detailTop, SWP_NOZORDER);
}

int CMainFrame::BandHeight(HWND h)
{
    if (h == nullptr || !::IsWindowVisible(h))
    {
        return 0;
    }
    CRect rc;
    ::GetWindowRect(h, &rc);
    return rc.Height();
}

CRect CMainFrame::SplitterRect()
{
    CRect rc;
    GetClientRect(&rc);
    const int top = BandHeight(m_hWndToolBar);
    return CRect(0, top + m_splitY, rc.right, top + m_splitY + kSplitBar);
}

BOOL CMainFrame::OnSetCursor(CWindow wnd, UINT hit, UINT)
{
    if (wnd.m_hWnd == m_hWnd && hit == HTCLIENT)
    {
        POINT pt = {};
        ::GetCursorPos(&pt);
        ScreenToClient(&pt);
        if (SplitterRect().PtInRect(pt))
        {
            ::SetCursor(::LoadCursorW(nullptr, IDC_SIZENS));
            return TRUE;
        }
    }
    SetMsgHandled(FALSE);
    return FALSE;
}
void CMainFrame::OnLButtonDown(UINT, CPoint pt)
{
    if (SplitterRect().PtInRect(pt))
    {
        m_dragging = true;
        SetCapture();
    }
    else
    {
        SetMsgHandled(FALSE);
    }
}
void CMainFrame::OnMouseMove(UINT, CPoint pt)
{
    if (!m_dragging)
    {
        SetMsgHandled(FALSE);
        return;
    }
    m_splitY = pt.y - BandHeight(m_hWndToolBar);
    OnSize(0, CSize());
}
void CMainFrame::OnLButtonUp(UINT, CPoint)
{
    if (m_dragging)
    {
        m_dragging = false;
        ReleaseCapture();
    }
    else
    {
        SetMsgHandled(FALSE);
    }
}

// ---- config -------------------------------------------------------------
// HKCU\Software\Sysinternals\ADInsight, through the shared RegKey. The DWORD
// values are read with no type check, as before.
void CMainFrame::LoadConfig()
{
    rews::RegKey k;
    if (!k.open(HKEY_CURRENT_USER, kCfgKey, KEY_QUERY_VALUE))
    {
        return;
    }
    if (const std::optional<DWORD> v = k.queryFlags(L"Autoscroll"))
    {
        m_autoscroll = *v != 0;
    }
    if (const std::optional<DWORD> v = k.queryFlags(L"AlwaysOnTop"))
    {
        m_alwaysOnTop = *v != 0;
    }
    if (const std::optional<std::vector<BYTE>> wp = k.queryBinary(L"WindowPlacement"); wp && wp->size() == sizeof(m_placement))
    {
        WINDOWPLACEMENT placement = {};
        std::memcpy(&placement, wp->data(), sizeof(placement));
        if (placement.length == sizeof(placement))
        {
            m_placement = placement;
            m_havePlacement = true;
        }
    }
}

void CMainFrame::SaveConfig()
{
    rews::RegKey k;
    if (!k.create(HKEY_CURRENT_USER, kCfgKey, KEY_SET_VALUE))
    {
        return;
    }
    // The window is closing, so a failed write has nowhere to be shown.
    static_cast<void>(k.setDword(L"Autoscroll", m_autoscroll ? 1 : 0));
    static_cast<void>(k.setDword(L"AlwaysOnTop", m_alwaysOnTop ? 1 : 0));
    WINDOWPLACEMENT wp = {};
    wp.length = sizeof(wp);
    if (GetWindowPlacement(&wp))
    {
        static_cast<void>(k.setBinary(L"WindowPlacement", &wp, sizeof(wp)));
    }
}

void CMainFrame::OnDestroy()
{
    StopCapture();
    SaveConfig();
    if (CMessageLoop* pLoop = _Module.GetMessageLoop())
    {
        pLoop->RemoveMessageFilter(this);
    }
    PostQuitMessage(0);
}
