// WtlUnits.cpp -- the WTL units, compiled conforming (/permissive-) and run on
// the hidden desktop: the Column Settings dialog driven through its buttons,
// the light-toolbar mixin's erase handler, and UiUtil's toolbar image list.
#include <atlbase.h>
#include <atlapp.h>
#include <atlwin.h>
#include <atlctrls.h>

#include "common/ColumnsDlg.h"
#include "common/LightToolbarFrame.h"
#include "common/UiUtil.h"

#include "CommonTestsRes.h"
#include "check.h"

#include <commctrl.h>

#include <vector>

#pragma comment(lib, "comctl32.lib")

namespace
{
    struct TestDef
    {
        const wchar_t* title;
        int width;
        int format; // the tools' tables carry more members, which the template ignores
    };

    const TestDef kDefs[] = {
        {L"Name", 100, LVCFMT_LEFT},
        {L"Size", 60, LVCFMT_RIGHT},
        {L"Date", 80, LVCFMT_LEFT},
        {L"Path", 200, LVCFMT_LEFT},
    };
    const int kDefaultOrder[] = {0, 1, 2};

    struct TestIds
    {
        static constexpr int kDialog = IDD_TEST_COLUMNS;
        static constexpr int kList = IDC_TEST_COL_LIST;
        static constexpr int kMoveUp = IDC_TEST_COL_MOVEUP;
        static constexpr int kMoveDown = IDC_TEST_COL_MOVEDOWN;
        static constexpr int kShow = IDC_TEST_COL_SHOW;
        static constexpr int kHide = IDC_TEST_COL_HIDE;
        static constexpr int kDefault = IDC_TEST_COL_DEFAULT;
        static constexpr int kHeaderWidth = 138;
    };

    using TestColumnsDlg = rews::CColumnsDlgT<TestIds, TestDef>;

    // The same dialog with Select All and Deselect All wired.
    struct TestIdsAll : TestIds
    {
        static constexpr int kSelectAll = IDC_TEST_COL_SELALL;
        static constexpr int kDeselectAll = IDC_TEST_COL_DESELALL;
    };
    using TestColumnsAllDlg = rews::CColumnsDlgT<TestIdsAll, TestDef>;

    // What the timer does inside the modal loop.
    enum class Script
    {
        MoveUpAndShow,
        Default,
        Cancel,
        UncheckAllAndOk,
        SelectAllAndOk,
        DeselectAllAndOk,
        DeselectSelectHideOk
    };

    Script g_script = Script::Cancel;
    std::vector<std::wstring> g_initialRows;
    int g_ticks = 0;

    void Click(HWND dlg, int id)
    {
        ::SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(id, BN_CLICKED), 0);
    }

    void Select(HWND list, int row)
    {
        ListView_SetItemState(list, row, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    }

    void CALLBACK DriveDialog(HWND, UINT, UINT_PTR id, DWORD)
    {
        const HWND dlg = ::FindWindowW(L"#32770", L"ColumnsTest");
        if (dlg == nullptr)
        {
            if (++g_ticks > 500)
            {
                ::KillTimer(nullptr, id); // the dialog never appeared, the test fails below
            }
            return;
        }
        ::KillTimer(nullptr, id);
        const HWND list = ::GetDlgItem(dlg, IDC_TEST_COL_LIST);
        g_initialRows.clear();
        for (int r = 0; r < ListView_GetItemCount(list); ++r)
        {
            wchar_t text[64] = {};
            ListView_GetItemText(list, r, 0, text, 64);
            g_initialRows.push_back(std::wstring(text) + (ListView_GetCheckState(list, r) ? L"+" : L"-"));
        }
        switch (g_script)
        {
        case Script::MoveUpAndShow:
            Select(list, 1);
            Click(dlg, IDC_TEST_COL_MOVEUP);
            Select(list, 3);
            Click(dlg, IDC_TEST_COL_SHOW);
            Select(list, 0);
            Click(dlg, IDC_TEST_COL_MOVEUP); // already first, nothing moves
            Click(dlg, IDOK);
            break;
        case Script::Default:
            Click(dlg, IDC_TEST_COL_DEFAULT);
            Click(dlg, IDOK);
            break;
        case Script::Cancel:
            Select(list, 2);
            Click(dlg, IDC_TEST_COL_HIDE);
            Click(dlg, IDCANCEL);
            break;
        case Script::UncheckAllAndOk:
            for (int r = 0; r < ListView_GetItemCount(list); ++r)
            {
                Select(list, r);
                Click(dlg, IDC_TEST_COL_HIDE);
            }
            Click(dlg, IDOK);
            break;
        case Script::SelectAllAndOk:
            Click(dlg, IDC_TEST_COL_SELALL);
            Click(dlg, IDOK);
            break;
        case Script::DeselectAllAndOk:
            Click(dlg, IDC_TEST_COL_DESELALL);
            Click(dlg, IDOK);
            break;
        case Script::DeselectSelectHideOk:
            Click(dlg, IDC_TEST_COL_DESELALL);
            Click(dlg, IDC_TEST_COL_SELALL);
            Select(list, 1);
            Click(dlg, IDC_TEST_COL_HIDE);
            Click(dlg, IDOK);
            break;
        }
    }

    template <class Dlg>
    INT_PTR RunDialog(Dlg& dlg, Script script)
    {
        g_script = script;
        g_ticks = 0;
        const UINT_PTR timer = ::SetTimer(nullptr, 0, 20, DriveDialog);
        CHECK(timer != 0);
        return dlg.DoModal(nullptr);
    }

    void TestColumnsDialog()
    {
        INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_LISTVIEW_CLASSES};
        CHECK(::InitCommonControlsEx(&icc));

        // Visible Date then Name, hidden Size and Path.
        TestColumnsDlg a(kDefs, kDefaultOrder, {2, 0}, {80, 100});
        CHECK(RunDialog(a, Script::MoveUpAndShow) == IDOK);
        CHECK(g_initialRows == (std::vector<std::wstring>{L"Date+", L"Name+", L"Size-", L"Path-"}));
        CHECK(a.m_visible == (std::vector<int>{0, 2, 3}));
        CHECK(a.m_widths == (std::vector<int>{100, 80, 200}));
        CHECK(!a.m_defaultsChosen);

        // Default restores the default order, and an out-of-range index is skipped.
        TestColumnsDlg b(kDefs, kDefaultOrder, {3, 99, -1}, {200, 1, 1});
        CHECK(RunDialog(b, Script::Default) == IDOK);
        CHECK(g_initialRows == (std::vector<std::wstring>{L"Path+", L"Name-", L"Size-", L"Date-"}));
        CHECK(b.m_visible == (std::vector<int>{0, 1, 2}));
        CHECK(b.m_widths == (std::vector<int>{100, 60, 80}));
        CHECK(b.m_defaultsChosen);

        // Default with no default order shows every column in table order.
        TestColumnsDlg c(kDefs, {}, {1}, {60});
        CHECK(RunDialog(c, Script::Default) == IDOK);
        CHECK(c.m_visible == (std::vector<int>{0, 1, 2, 3}));

        // Cancel and an all-hidden OK both keep the state passed in.
        TestColumnsDlg d(kDefs, kDefaultOrder, {1, 2}, {61, 81});
        CHECK(RunDialog(d, Script::Cancel) == IDCANCEL);
        CHECK(d.m_visible == (std::vector<int>{1, 2}) && d.m_widths == (std::vector<int>{61, 81}));
        TestColumnsDlg e(kDefs, kDefaultOrder, {1, 2}, {61, 81});
        CHECK(RunDialog(e, Script::UncheckAllAndOk) == IDOK);
        CHECK(e.m_visible == (std::vector<int>{1, 2}) && e.m_widths == (std::vector<int>{61, 81}));

        // Select All checks every row in list order, each at its table width.
        TestColumnsAllDlg f(kDefs, kDefaultOrder, {2, 0}, {80, 100});
        CHECK(RunDialog(f, Script::SelectAllAndOk) == IDOK);
        CHECK(f.m_visible == (std::vector<int>{2, 0, 1, 3}));
        CHECK(f.m_widths == (std::vector<int>{80, 100, 60, 200}));
        // Deselect All clears every row, so OK keeps the state passed in.
        TestColumnsAllDlg g(kDefs, kDefaultOrder, {2, 0}, {80, 100});
        CHECK(RunDialog(g, Script::DeselectAllAndOk) == IDOK);
        CHECK(g.m_visible == (std::vector<int>{2, 0}) && g.m_widths == (std::vector<int>{80, 100}));
        // Both, then Hide on one row: the other rows stay checked.
        TestColumnsAllDlg h(kDefs, kDefaultOrder, {2, 0}, {80, 100});
        CHECK(RunDialog(h, Script::DeselectSelectHideOk) == IDOK);
        CHECK(h.m_visible == (std::vector<int>{2, 1, 3}));
        // Without the ids in the traits the two buttons do nothing.
        TestColumnsDlg i(kDefs, kDefaultOrder, {2, 0}, {80, 100});
        CHECK(RunDialog(i, Script::SelectAllAndOk) == IDOK);
        CHECK(i.m_visible == (std::vector<int>{2, 0}) && i.m_widths == (std::vector<int>{80, 100}));
    }

    class TestFrame : public ATL::CWindowImpl<TestFrame>, public rews::LightToolbarFrame<TestFrame>
    {
      public:
        DECLARE_WND_CLASS_EX(L"RewsCommonTestsFrame", 0, -1)

        BEGIN_MSG_MAP(TestFrame)
        CHAIN_MSG_MAP(rews::LightToolbarFrame<TestFrame>)
        END_MSG_MAP()
    };

    void TestLightToolbarFrame()
    {
        TestFrame frame;
        RECT rc{0, 0, 240, 120};
        const HWND h = frame.Create(nullptr, rc, L"frame", WS_OVERLAPPEDWINDOW);
        CHECK(h != nullptr);
        if (h == nullptr)
        {
            return;
        }
        const HDC screen = ::GetDC(nullptr);
        const HDC mem = ::CreateCompatibleDC(screen);
        const HBITMAP bmp = ::CreateCompatibleBitmap(screen, 240, 120);
        const HGDIOBJ old = ::SelectObject(mem, bmp);
        RECT all{0, 0, 240, 120};
        ::FillRect(mem, &all, static_cast<HBRUSH>(::GetStockObject(BLACK_BRUSH)));
        CHECK(::SendMessageW(h, WM_ERASEBKGND, reinterpret_cast<WPARAM>(mem), 0) == 1);
        CHECK(::GetPixel(mem, 10, 10) == ::GetSysColor(COLOR_BTNFACE));
        ::SelectObject(mem, old);
        ::DeleteObject(bmp);
        ::DeleteDC(mem);
        ::ReleaseDC(nullptr, screen);
        frame.DestroyWindow();

        // FillFrameBtnFace on a window that is gone fills nothing and still returns 1.
        CHECK(FillFrameBtnFace(h, nullptr) == 1);
    }

    void TestToolbarImageList()
    {
        const HINSTANCE inst = ::GetModuleHandleW(nullptr);
        CHECK(LoadToolbarImageList(inst, 9999) == nullptr); // no such bitmap
        const HIMAGELIST il = LoadToolbarImageList(inst, IDB_TEST_STRIP, 16);
        CHECK(il != nullptr);
        if (il == nullptr)
        {
            return;
        }
        CHECK(ImageList_GetImageCount(il) == 2);
        int cx = 0;
        int cy = 0;
        CHECK(ImageList_GetIconSize(il, &cx, &cy) && cx == 16 && cy == 16);
        const HDC screen = ::GetDC(nullptr);
        const HDC mem = ::CreateCompatibleDC(screen);
        const HBITMAP bmp = ::CreateCompatibleBitmap(screen, 32, 16);
        const HGDIOBJ old = ::SelectObject(mem, bmp);
        RECT all{0, 0, 32, 16};
        ::FillRect(mem, &all, static_cast<HBRUSH>(::GetStockObject(WHITE_BRUSH)));
        CHECK(ImageList_Draw(il, 0, mem, 0, 0, ILD_TRANSPARENT));
        CHECK(ImageList_Draw(il, 1, mem, 16, 0, ILD_TRANSPARENT));
        // The black corner colour is the mask: the background stays white.
        CHECK(::GetPixel(mem, 0, 0) == RGB(255, 255, 255));
        CHECK(::GetPixel(mem, 8, 8) == RGB(255, 0, 0));
        CHECK(::GetPixel(mem, 16 + 8, 8) == RGB(0, 255, 0));
        CHECK(::GetPixel(mem, 16 + 1, 15) == RGB(255, 255, 255));
        ::SelectObject(mem, old);
        ::DeleteObject(bmp);
        ::DeleteDC(mem);
        ::ReleaseDC(nullptr, screen);
        ImageList_Destroy(il);
    }
}

void TestWtlUnits()
{
    TestColumnsDialog();
    TestLightToolbarFrame();
    TestToolbarImageList();
}
