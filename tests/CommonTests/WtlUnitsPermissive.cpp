// WtlUnitsPermissive.cpp -- every shared unit compiled with /permissive
// (ConformanceMode false), the mode the RewsPermissive WTL projects still build
// in. The templates are instantiated here with their own argument types, so
// their bodies are compiled in this mode too.
#include <atlbase.h>
#include <atlapp.h>
#include <atlwin.h>
#include <atlctrls.h>

#include "common/AnsiArgs.h"
#include "common/ByteReader.h"
#include "common/CfgIni.h"
#include "common/Clipboard.h"
#include "common/ColumnsDlg.h"
#include "common/ComInit.h"
#include "common/Escape.h"
#include "common/Eula.h"
#include "common/FileOut.h"
#include "common/Format.h"
#include "common/LightToolbarFrame.h"
#include "common/NtDefs.h"
#include "common/PsTools.h"
#include "common/RegKey.h"
#include "common/ScanResult.h"
#include "common/UiUtil.h"
#include "common/UniqueHandle.h"
#include "common/Wipe.h"
#include "common/WorkerPost.h"

#include "CommonTestsRes.h"

#include <string>

namespace
{
    struct PermissiveDef
    {
        const wchar_t* title;
        int width;
    };

    struct PermissiveIds
    {
        static constexpr int kDialog = IDD_TEST_COLUMNS;
        static constexpr int kList = IDC_TEST_COL_LIST;
        static constexpr int kMoveUp = IDC_TEST_COL_MOVEUP;
        static constexpr int kMoveDown = IDC_TEST_COL_MOVEDOWN;
        static constexpr int kShow = IDC_TEST_COL_SHOW;
        static constexpr int kHide = IDC_TEST_COL_HIDE;
        static constexpr int kDefault = IDC_TEST_COL_DEFAULT;
        static constexpr int kHeaderWidth = 140;
    };

    struct PermissiveIdsAll : PermissiveIds
    {
        static constexpr int kSelectAll = IDC_TEST_COL_SELALL;
        static constexpr int kDeselectAll = IDC_TEST_COL_DESELALL;
    };

    class PermissiveFrame : public ATL::CWindowImpl<PermissiveFrame>,
                            public rews::LightToolbarFrame<PermissiveFrame>
    {
      public:
        BEGIN_MSG_MAP(PermissiveFrame)
        CHAIN_MSG_MAP(rews::LightToolbarFrame<PermissiveFrame>)
        END_MSG_MAP()
    };

    int PermissiveMain(int, char**)
    {
        return 0;
    }
}

template class rews::CColumnsDlgT<PermissiveIds, PermissiveDef>;
template class rews::CColumnsDlgT<PermissiveIdsAll, PermissiveDef>;
template class rews::LightToolbarFrame<PermissiveFrame>;
template class rews::UniqueResource<rews::FileHandleTraits>;
template class rews::PostBatch<std::wstring>;
template struct rews::ScanResult<std::wstring>;

int WtlPermissiveCompiled()
{
    int ok = 1;
    ok &= rews::EscapeXml(L"<\x01>", rews::Quotes::Escape, rews::Controls::DropC0) == L"&lt;&gt;" ? 1 : 0;
    ok &= rews::EscapeHtmlAnsi(L"\"", 1252, rews::Quotes::Escape) == "&quot;" ? 1 : 0;
    ok &= rews::FormatW(L"%d", 7) == L"7" ? 1 : 0;
    ok &= rews::FormatA("%s", "a") == "a" ? 1 : 0;
    const unsigned char bytes[] = {1, 0};
    ok &= rews::ByteReader(bytes, sizeof(bytes)).At<unsigned short>(0) == 1 ? 1 : 0;
    std::wstring secret = L"x";
    rews::SecureWipe(secret);
    ok &= secret.empty() ? 1 : 0;
    std::vector<BYTE> buf;
    ok &= rews::nt::NtSuccess(rews::nt::QuerySystem(rews::nt::kSystemProcessInformation, buf)) ? 1 : 0;
    rews::RegKey key;
    ok &= key.open(HKEY_CURRENT_USER, L"Software") ? 1 : 0;
    ok &= key.subKeys().empty() ? 0 : 1;
    ok &= !cfgini::DefaultPath().empty() ? 1 : 0;
    ok &= !pstools::LocalComputerName().empty() ? 1 : 0;
    wchar_t arg0[] = L"p";
    wchar_t* argv[] = {arg0, nullptr};
    ok &= rews::RunAnsiMain(1, argv, PermissiveMain) == 0 ? 1 : 0;
    const rews::ComInit com(COINIT_APARTMENTTHREADED);
    static_cast<void>(com.Result());
    [[maybe_unused]] const auto clip = &rews::CopyTextToClipboard;
    [[maybe_unused]] const auto eula = &rews::eula::EnsureAccepted;
    [[maybe_unused]] const auto report = &rews::CreateTempReport;
    [[maybe_unused]] const auto linkSafe = &rews::CreateLinkSafe;
    return ok;
}
