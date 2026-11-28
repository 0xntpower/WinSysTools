// LightToolbarFrame.h -- the light-toolbar fix as a CRTP mixin (A-H1, 1A M19).
//
// A comctl32 v6 frame on a dark-mode system paints a dark toolbar band that
// PinToLightMode does not reach. The guide's fix is three edits per frame:
// PinToolbarLight(tb) after the toolbar is made, a WM_ERASEBKGND entry in the
// message map, and a handler that returns FillFrameBtnFace. This mixin carries
// the last two, so a frame needs only:
//
//   class CMainFrame : public CFrameWindowImpl<CMainFrame>,
//                      public rews::LightToolbarFrame<CMainFrame>, ...
//
//   BEGIN_MSG_MAP(CMainFrame)
//       CHAIN_MSG_MAP(rews::LightToolbarFrame<CMainFrame>)    (first, before
//       ...                                                    the frame chain)
//
// and the existing PinToolbarLight(tb) call from UiUtil.h after the toolbar is
// created. A frame that already handles WM_ERASEBKGND itself keeps its handler
// and does not chain this one. MIMEView chains it too: without a v6 manifest the
// flat toolbar is still transparent, and WTL's frame erase paints nothing while
// a view exists. Verify with the toolbar pixel check: the empty toolbar area
// reads 240,240,240 on a dark-mode system.
#pragma once

#include <atlbase.h>
#include <atlwin.h>

#include "UiUtil.h"

namespace rews
{
    template <class T>
    class LightToolbarFrame
    {
      public:
        BEGIN_MSG_MAP(LightToolbarFrame)
        MESSAGE_HANDLER(WM_ERASEBKGND, OnLightEraseBkgnd)
        END_MSG_MAP()

      protected:
        LRESULT OnLightEraseBkgnd(UINT, WPARAM wParam, LPARAM, BOOL&)
        {
            return FillFrameBtnFace(static_cast<T*>(this)->m_hWnd, reinterpret_cast<HDC>(wParam));
        }
    };
}
