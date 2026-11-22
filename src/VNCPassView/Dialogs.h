// Dialogs.h -- About, Properties and Column Settings dialogs. All three reuse the
// original extracted templates (112, 105, 1096) for visual parity.
#pragma once
#include <atlbase.h>
#include <atlapp.h>
#include <atlwin.h>
#include <atlcrack.h>
#include <atlctrls.h>
#include <atldlgs.h>
#include <vector>
#include <string>
#include <algorithm>
#include "resource.h"
#include "VncPassword.h"
#include "Columns.h"
#include "../common/ColumnsDlg.h"

// ---------------------------------------------------------------- About (112)
class CAboutDlg : public CDialogImpl<CAboutDlg>
{
public:
    enum { IDD = IDD_ABOUT };

    BEGIN_MSG_MAP(CAboutDlg)
        MSG_WM_INITDIALOG(OnInitDialog)
        COMMAND_ID_HANDLER(IDOK, OnClose)
        COMMAND_ID_HANDLER(IDCANCEL, OnClose)
        COMMAND_ID_HANDLER(IDC_ABOUT_LINK, OnLink)
    END_MSG_MAP()

    BOOL OnInitDialog(HWND, LPARAM)
    {
        SetWindowTextW(L"About VNCPassView");
        SetDlgItemTextW(IDC_ABOUT_TEXT, L"VNCPassView v1.05");
        SetDlgItemTextW(IDC_ABOUT_LINK, L"Independent source-accurate recreation of VNCPassView by NirSoft, through reverse engineering and rewritten in modern C++20 && WTL 10.\r\nAuthor: 0xntpower");
        return TRUE;
    }
    LRESULT OnClose(WORD, WORD id, HWND, BOOL&) { EndDialog(id); return 0; }
    LRESULT OnLink(WORD, WORD, HWND, BOOL&)
    {
        return 0;
    }
};

// ------------------------------------------------------- Column Settings (1096)
// The shared Column Settings dialog over this tool's template and table.
struct ColumnsIds
{
    static constexpr int kDialog = IDD_COLUMNS;
    static constexpr int kList = IDC_COL_LIST;
    static constexpr int kMoveUp = IDC_COL_MOVEUP;
    static constexpr int kMoveDown = IDC_COL_MOVEDOWN;
    static constexpr int kShow = IDC_COL_SHOW;
    static constexpr int kHide = IDC_COL_HIDE;
    static constexpr int kDefault = IDC_COL_DEFAULT;
    static constexpr int kHeaderWidth = 140;
};
using CColumnsDlg = rews::CColumnsDlgT<ColumnsIds, ColumnDef>;

// ---------------------------------------------------------- Properties (105)
// Template 105 holds a label+edit "row" that the original clones per field.
class CPropertiesDlg : public CDialogImpl<CPropertiesDlg>
{
public:
    enum { IDD = IDD_PROPERTIES };

    const VncPassword& m_item;
    std::vector<int> m_cols;

    CPropertiesDlg(const VncPassword& item, const std::vector<int>& cols) : m_item(item), m_cols(cols) {}

    BEGIN_MSG_MAP(CPropertiesDlg)
        MSG_WM_INITDIALOG(OnInitDialog)
        COMMAND_ID_HANDLER(IDOK, OnClose)
        COMMAND_ID_HANDLER(IDCANCEL, OnClose)
    END_MSG_MAP()

    BOOL OnInitDialog(HWND, LPARAM)
    {
        SetWindowTextW(L"Properties");
        HWND hLabel = GetDlgItem(IDC_PROP_LABEL);
        HWND hEdit = GetDlgItem(IDC_PROP_EDIT);
        HWND hOk = GetDlgItem(IDOK);
        HFONT font = (HFONT)::SendMessageW(m_hWnd, WM_GETFONT, 0, 0);

        RECT rl, re, ro, rc;
        ::GetWindowRect(hLabel, &rl); ::MapWindowPoints(nullptr, m_hWnd, (LPPOINT)&rl, 2);
        ::GetWindowRect(hEdit, &re);  ::MapWindowPoints(nullptr, m_hWnd, (LPPOINT)&re, 2);
        ::GetWindowRect(hOk, &ro);    ::MapWindowPoints(nullptr, m_hWnd, (LPPOINT)&ro, 2);
        GetClientRect(&rc);

        int rowH = (re.bottom - re.top) + 6;
        ::ShowWindow(hLabel, SW_HIDE);
        ::ShowWindow(hEdit, SW_HIDE);

        int y = rl.top;
        for (int c : m_cols)
        {
            HWND lab = ::CreateWindowExW(0, L"STATIC", (std::wstring(kColumns[c].title) + L":").c_str(),
                WS_CHILD | WS_VISIBLE, rl.left, y + 2, re.left - rl.left - 4, rl.bottom - rl.top,
                m_hWnd, nullptr, ModuleHelper::GetModuleInstance(), nullptr);
            HWND ed = ::CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", m_item.column(c).c_str(),
                WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | ES_READONLY, re.left, y, re.right - re.left, re.bottom - re.top,
                m_hWnd, nullptr, ModuleHelper::GetModuleInstance(), nullptr);
            ::SendMessageW(lab, WM_SETFONT, (WPARAM)font, TRUE);
            ::SendMessageW(ed, WM_SETFONT, (WPARAM)font, TRUE);
            y += rowH;
        }

        int okW = ro.right - ro.left, okH = ro.bottom - ro.top;
        ::SetWindowPos(hOk, nullptr, (rc.right - okW) / 2, y + 8, 0, 0, SWP_NOSIZE | SWP_NOZORDER);

        RECT wr; GetWindowRect(&wr);
        int extra = (y + 8 + okH + 36) - (rc.bottom - rc.top);
        ::SetWindowPos(m_hWnd, nullptr, 0, 0, wr.right - wr.left, (wr.bottom - wr.top) + extra,
                       SWP_NOMOVE | SWP_NOZORDER);
        CenterWindow();
        return TRUE;
    }
    LRESULT OnClose(WORD, WORD id, HWND, BOOL&) { EndDialog(id); return 0; }
};
