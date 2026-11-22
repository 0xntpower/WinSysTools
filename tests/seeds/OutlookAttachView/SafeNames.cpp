// Seed for OutlookAttachViewTests (G3, T-H3 for S-H2). The throwaway harness that
// validated 70788b5, kept so it is not lost. Not built by run-tests.
//
// Exercises OutlookAttachView's attachment-name handling with hostile names.
// Pulls in MapiScanner.cpp so the anonymous-namespace helpers are reachable.
// Once safeLeaf and createUnique move to SafeName.h, include that instead and
// test the property over the 3A hostile list (final path inside the folder, no
// stream, a disk file), as in .full-review 3A section T-H3.
#include "OutlookAttachView/MapiScanner.cpp"
#include <cstdio>

static int g_fail = 0;

static void Expect(const wchar_t* in, const wchar_t* want)
{
    const std::wstring got = safeLeaf(in);
    const bool ok = got == want;
    if (!ok) ++g_fail;
    wprintf(L"%s  [%s] -> [%s]%s\n", ok ? L"ok  " : L"FAIL", in, got.c_str(), ok ? L"" : (std::wstring(L"  want ") + want).c_str());
}

int wmain(int argc, wchar_t** argv)
{
    Expect(L"report.pdf", L"report.pdf");
    Expect(L"..\\..\\AppData\\Roaming\\Microsoft\\Windows\\Start Menu\\Programs\\Startup\\x.bat", L"x.bat");
    Expect(L"../../etc/x.bat", L"x.bat");
    Expect(L"C:\\Windows\\evil.dll", L"evil.dll");
    Expect(L"x.txt:payload", L"x.txt_payload");
    Expect(L"..", L"attachment");
    Expect(L"", L"attachment");
    Expect(L"name. . .", L"name");
    Expect(L"CON", L"_CON");
    Expect(L"con.txt", L"_con.txt");
    Expect(L"COM1 .log", L"_COM1 .log");
    Expect(L"console.txt", L"console.txt");
    Expect(L"a<b>c|d?e*f\"g", L"a_b_c_d_e_f_g");
    Expect(L"tab\tname", L"tab_name");

    // Duplicate names in one folder must not overwrite each other.
    const std::wstring dir = argc > 1 ? argv[1] : L".";
    std::wstring p1, p2, p3;
    HANDLE h1 = createUnique(dir, L"dup.txt", p1);
    HANDLE h2 = createUnique(dir, L"..\\dup.txt", p2);
    HANDLE h3 = createUnique(dir, L"dup.txt", p3);
    const bool dupOk = h1 != INVALID_HANDLE_VALUE && h2 != INVALID_HANDLE_VALUE && h3 != INVALID_HANDLE_VALUE &&
                       p1 != p2 && p2 != p3 && p1 != p3;
    if (!dupOk) ++g_fail;
    wprintf(L"%s  duplicates -> %s | %s | %s\n", dupOk ? L"ok  " : L"FAIL", p1.c_str(), p2.c_str(), p3.c_str());
    for (HANDLE h : {h1, h2, h3}) if (h != INVALID_HANDLE_VALUE) ::CloseHandle(h);
    for (const std::wstring* p : {&p1, &p2, &p3}) ::DeleteFileW(p->c_str());

    wprintf(L"%d failures\n", g_fail);
    return g_fail;
}
