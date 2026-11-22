// MainFrame.h -- the AdInsight main window.
//
// A toolbar and status bar frame a report list of captured LDAP calls over a
// detail pane. Each row is one wldap32 client call reported by the injected
// hook DLL across the \\.\pipe\ADInsightPipe named pipe. The frame is pinned to
// light mode with the shared toolbar fix so the band reads light on a dark
// system, matching the original. Capture start drops and loads the hook DLL and
// opens the pipe server, exactly as the original drops its BINRES hook DLL.
//
// The method bodies live in MainFrame.cpp. This header keeps the class shape:
// the members, the WTL macros, the message map and the method declarations.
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
#include <string>
#include <vector>
#include <unordered_map>
#include <algorithm>
#include "resource.h"
#include "../common/UiUtil.h"
#include "../common/LightToolbarFrame.h"
#include "TraceProtocol.h"
#include "PipeServer.h"
#include "Injector.h"
#include "Dialogs.h"

extern CAppModule _Module;

class CMainFrame : public CFrameWindowImpl<CMainFrame>,
                   public rews::LightToolbarFrame<CMainFrame>,
                   public CMessageFilter
{
  public:
    DECLARE_FRAME_WND_CLASS(L"ADInsightWClass", IDR_MAINFRAME)

    CListViewCtrl m_list;
    CEdit m_detail;

    // One row per request, the response merged in. The list is owner-data over
    // these rows (I-L1). m_seqIndex maps a request still waiting for its
    // response to its row, and the entry goes when the response arrives.
    struct Row
    {
        adin::TraceRecord rec;
        bool responded = false;
    };
    std::vector<Row> m_rows;
    std::unordered_map<uint32_t, size_t> m_seqIndex;

    bool m_capturing = false;
    bool m_startCapture = true; // original captures by default unless -o
    bool m_autoscroll = true;
    bool m_alwaysOnTop = false;
    int m_splitY = 0;
    bool m_dragging = false;
    static constexpr int kSplitBar = 5;
    static constexpr int kColCount = 9;

    adin::PipeServer m_pipe;
    adin::HookDll m_hook;
    adin::HookFile m_hookFile; // keeps the extracted DLL locked while the GUI runs

    HACCEL m_hAccel = nullptr;
    WINDOWPLACEMENT m_placement = {};
    bool m_havePlacement = false;

    static constexpr const wchar_t* kCfgKey = L"Software\\Sysinternals\\ADInsight";

    BOOL PreTranslateMessage(MSG* pMsg) override;

    BEGIN_MSG_MAP(CMainFrame)
    CHAIN_MSG_MAP(rews::LightToolbarFrame<CMainFrame>)
    MSG_WM_CREATE(OnCreate)
    MSG_WM_DESTROY(OnDestroy)
    MSG_WM_SIZE(OnSize)
    MSG_WM_SETCURSOR(OnSetCursor)
    MSG_WM_LBUTTONDOWN(OnLButtonDown)
    MSG_WM_MOUSEMOVE(OnMouseMove)
    MSG_WM_LBUTTONUP(OnLButtonUp)
    MESSAGE_HANDLER(adin::kMsgRecord, OnRecord)
    MESSAGE_HANDLER(adin::kMsgConnect, OnPipeConnect)
    MESSAGE_HANDLER(adin::kMsgError, OnPipeError)
    NOTIFY_CODE_HANDLER(LVN_ITEMCHANGED, OnListItemChanged)
    NOTIFY_CODE_HANDLER(LVN_GETDISPINFOW, OnGetDispInfo)
    COMMAND_ID_HANDLER(ID_CAPTURE_EVENTS, OnCapture)
    COMMAND_ID_HANDLER(ID_CAPTURE_AUTOSCROLL, OnAutoscroll)
    COMMAND_ID_HANDLER(ID_EDIT_CLEAR, OnClear)
    COMMAND_ID_HANDLER(ID_EDIT_FIND, OnFind)
    COMMAND_ID_HANDLER(ID_EDIT_COPY, OnCopy)
    COMMAND_ID_HANDLER(ID_FILE_SAVE, OnSave)
    COMMAND_ID_HANDLER(ID_FILE_SAVE_AS, OnSave)
    COMMAND_ID_HANDLER(ID_OPT_SELECTCOLS, OnSelectColumns)
    COMMAND_ID_HANDLER(ID_OPT_FONT, OnFont)
    COMMAND_ID_HANDLER(ID_OPT_ALWAYSONTOP, OnAlwaysOnTop)
    COMMAND_ID_HANDLER(ID_OPT_FILTER, OnFilter)
    COMMAND_ID_HANDLER(ID_INJECT_PID, OnInject)
    COMMAND_ID_HANDLER(ID_APP_EXIT, OnExit)
    COMMAND_ID_HANDLER(ID_APP_ABOUT, OnAbout)
    COMMAND_ID_HANDLER(ID_HELP, OnHelp)
    CHAIN_MSG_MAP(CFrameWindowImpl<CMainFrame>)
    END_MSG_MAP()

    // ---- creation -------------------------------------------------------
    int OnCreate(LPCREATESTRUCT);
    void CreateToolbar();
    void BuildColumns();

    // ---- record handling ------------------------------------------------
    LRESULT OnRecord(UINT, WPARAM, LPARAM lp, BOOL&);
    static bool IsBindOp(const wchar_t* op);
    static bool IsConnectOp(const wchar_t* op);
    void AddRequest(const adin::TraceRecord& rec);
    void MergeResponse(const adin::TraceRecord& rec);
    LRESULT OnGetDispInfo(int, LPNMHDR p, BOOL& handled);
    std::wstring CellText(const Row& row, int col) const;
    static std::wstring FormatTime(uint64_t ft100ns);
    LRESULT OnPipeConnect(UINT, WPARAM, LPARAM, BOOL&);
    LRESULT OnPipeError(UINT, WPARAM, LPARAM lp, BOOL&);

    // ---- detail pane ----------------------------------------------------
    LRESULT OnListItemChanged(int, LPNMHDR p, BOOL& handled);
    void ShowDetail(int i);

    // ---- capture --------------------------------------------------------
    LRESULT OnCapture(WORD, WORD, HWND, BOOL&);
    void StartCapture();
    void StopCapture();
    LRESULT OnAutoscroll(WORD, WORD, HWND, BOOL&);
    LRESULT OnClear(WORD, WORD, HWND, BOOL&);
    LRESULT OnInject(WORD, WORD, HWND, BOOL&);
    LRESULT OnFind(WORD, WORD, HWND, BOOL&);
    static bool RowMatches(const adin::TraceRecord& r, const std::wstring& needle);
    LRESULT OnCopy(WORD, WORD, HWND, BOOL&);
    void CopyToClipboard(const std::wstring& s);
    LRESULT OnSave(WORD, WORD, HWND, BOOL&);
    void SaveToFile(const wchar_t* path);
    LRESULT OnSelectColumns(WORD, WORD, HWND, BOOL&);
    LRESULT OnFilter(WORD, WORD, HWND, BOOL&);
    LRESULT OnFont(WORD, WORD, HWND, BOOL&);
    LRESULT OnAlwaysOnTop(WORD, WORD, HWND, BOOL&);
    LRESULT OnExit(WORD, WORD, HWND, BOOL&);
    LRESULT OnAbout(WORD, WORD, HWND, BOOL&);
    LRESULT OnHelp(WORD, WORD, HWND, BOOL&);
    void SyncMenu();
    void UpdateStatus();

    // ---- layout ---------------------------------------------------------
    void OnSize(UINT, CSize);
    int BandHeight(HWND h);
    CRect SplitterRect();
    BOOL OnSetCursor(CWindow wnd, UINT hit, UINT);
    void OnLButtonDown(UINT, CPoint pt);
    void OnMouseMove(UINT, CPoint pt);
    void OnLButtonUp(UINT, CPoint);

    // ---- config ---------------------------------------------------------
    void LoadConfig();
    void SaveConfig();
    void OnDestroy();

    CFont m_listFont;
};
