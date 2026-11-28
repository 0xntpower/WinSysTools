// PsLoggedOnTests -- the resource-share session walk against a scripted
// NetSessionEnum (S-L13, C-M6).
//
// PsLoggedOn.cpp is compiled into this file with its wmain renamed. The Windows
// headers are included first, so the two macros below rename only the calls in
// the tool's code: NetSessionEnum and LookupAccountNameW go to the fakes here,
// and no real session or account is queried. The fake sessions use invented
// names.
#include <windows.h>
#include <lm.h>
#include <sddl.h>

#include <cwchar>

namespace fake
{
    enum class Mode
    {
        MoreDataNoBuffer, // a hostile server: ERROR_MORE_DATA and no buffer, every time
        SameClientMany,   // 50 sessions from one client and one user
    };

    inline Mode g_mode = Mode::MoreDataNoBuffer;
    inline int g_enumCalls = 0;
    inline int g_lookups = 0;
    inline wchar_t g_client[] = L"\\\\REWS-CLIENT";
    inline wchar_t g_user[] = L"rews-user";
    constexpr int kSessions = 50;
    constexpr int kCallCap = 1000;
}

NET_API_STATUS NET_API_FUNCTION FakeNetSessionEnum(LMSTR, LMSTR, LMSTR, DWORD, LPBYTE* buffer, DWORD, LPDWORD read,
                                                   LPDWORD total, LPDWORD)
{
    ++fake::g_enumCalls;
    *buffer = nullptr;
    *read = 0;
    *total = 0;
    if (fake::g_enumCalls > fake::kCallCap)
    {
        return ERROR_ACCESS_DENIED; // stops the old endless loop so the test can report it
    }
    if (fake::g_mode == fake::Mode::MoreDataNoBuffer)
    {
        return ERROR_MORE_DATA;
    }
    void* block = nullptr;
    if (::NetApiBufferAllocate(sizeof(SESSION_INFO_10) * fake::kSessions, &block) != NERR_Success)
    {
        return ERROR_NOT_ENOUGH_MEMORY;
    }
    auto* sessions = static_cast<SESSION_INFO_10*>(block);
    for (int i = 0; i < fake::kSessions; ++i)
    {
        sessions[i] = SESSION_INFO_10{fake::g_client, fake::g_user, 60, 0};
    }
    *buffer = static_cast<LPBYTE>(block);
    *read = fake::kSessions;
    *total = fake::kSessions;
    return NERR_Success;
}

BOOL WINAPI FakeLookupAccountNameW(LPCWSTR, LPCWSTR, PSID, LPDWORD, LPWSTR, LPDWORD, PSID_NAME_USE)
{
    ++fake::g_lookups;
    ::SetLastError(ERROR_NONE_MAPPED);
    return FALSE;
}

#define NetSessionEnum FakeNetSessionEnum
#define LookupAccountNameW FakeLookupAccountNameW
#define wmain PsLoggedOnToolWmain
#include "PsLoggedOn/PsLoggedOn.cpp"
#undef wmain
#undef LookupAccountNameW
#undef NetSessionEnum

#include "check.h"

int main()
{
    // S-L13: a server that keeps answering ERROR_MORE_DATA with no buffer.
    fake::g_mode = fake::Mode::MoreDataNoBuffer;
    fake::g_enumCalls = 0;
    static_cast<void>(EnumResourceLogons(false, "\\\\REWS-SERVER", nullptr));
    NOTE("NetSessionEnum calls with ERROR_MORE_DATA and no buffer: %d", fake::g_enumCalls);
    CHECK(fake::g_enumCalls == 1);

    // C-M6: a search for someone else resolves nothing.
    fake::g_mode = fake::Mode::SameClientMany;
    fake::g_enumCalls = 0;
    fake::g_lookups = 0;
    CHECK(!EnumResourceLogons(false, "\\\\REWS-SERVER", "rews-someone-else"));
    CHECK(fake::g_lookups == 0);

    // Fifty sessions of one user from one client resolve once.
    fake::g_lookups = 0;
    CHECK(EnumResourceLogons(false, "\\\\REWS-SERVER", nullptr));
    NOTE("account lookups for %d sessions of one client and user: %d", fake::kSessions, fake::g_lookups);
    CHECK(fake::g_lookups == 1);

    return rews::test::Report("PsLoggedOnTests");
}
