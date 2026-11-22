// MIMEViewTests -- the MIMEView registry walk and its report formats.
//
// EnumerateMimeTypes runs against a synthetic HKEY_CLASSES_ROOT: a throwaway
// key under HKCU\Software is put in place of HKCR with RegOverridePredefKey for
// this process only, filled with invented MIME types, CLSIDs and ProgIDs, and
// deleted at the end. The hostile values are the 3A list: a 255-character
// subkey, a non-string Extension, an empty value, an unterminated string with an
// odd byte count, an expandable server path and an EditFlags stored as binary.
// The exports get the shared hostile sentinels (T-H5) and one known answer for
// the /stab layout the original writes.
#include <windows.h>
#include <string>
#include <vector>
#include "check.h"
#include "ExportChecks.h"
#include "TempDir.h"
#include "MIMEView/MimeType.h"
#include "MIMEView/Export.h"
#include "MIMEView/Columns.h"

namespace
{
    // A key under HKCU that stands in for HKCR, removed on scope exit.
    class FakeClassesRoot
    {
    public:
        FakeClassesRoot()
        {
            path_ = L"Software\\rews-MIMEViewTests-" + std::to_wstring(::GetCurrentProcessId());
            static_cast<void>(::RegDeleteTreeW(HKEY_CURRENT_USER, path_.c_str()));
            ok_ = ::RegCreateKeyExW(HKEY_CURRENT_USER, path_.c_str(), 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &key_,
                                    nullptr) == ERROR_SUCCESS;
        }
        ~FakeClassesRoot()
        {
            Release();
            if (key_ != nullptr)
            {
                ::RegCloseKey(key_);
            }
            static_cast<void>(::RegDeleteTreeW(HKEY_CURRENT_USER, path_.c_str()));
        }
        FakeClassesRoot(const FakeClassesRoot&) = delete;
        FakeClassesRoot& operator=(const FakeClassesRoot&) = delete;

        [[nodiscard]] bool ok() const { return ok_; }

        // Writes one value, creating the key. bytes overrides the stored size.
        bool Set(const std::wstring& sub, const wchar_t* name, DWORD type, const void* data, DWORD bytes)
        {
            HKEY k = nullptr;
            if (::RegCreateKeyExW(key_, sub.c_str(), 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &k, nullptr) != ERROR_SUCCESS)
            {
                return false;
            }
            const bool done = ::RegSetValueExW(k, name, 0, type, static_cast<const BYTE*>(data), bytes) == ERROR_SUCCESS;
            ::RegCloseKey(k);
            return done;
        }
        bool Sz(const std::wstring& sub, const wchar_t* name, const std::wstring& v, DWORD type = REG_SZ)
        {
            return Set(sub, name, type, v.c_str(), static_cast<DWORD>((v.size() + 1) * sizeof(wchar_t)));
        }
        bool Key(const std::wstring& sub)
        {
            HKEY k = nullptr;
            if (::RegCreateKeyExW(key_, sub.c_str(), 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &k, nullptr) != ERROR_SUCCESS)
            {
                return false;
            }
            ::RegCloseKey(k);
            return true;
        }

        [[nodiscard]] bool Override() { return active_ = ::RegOverridePredefKey(HKEY_CLASSES_ROOT, key_) == ERROR_SUCCESS; }
        void Release()
        {
            if (active_)
            {
                ::RegOverridePredefKey(HKEY_CLASSES_ROOT, nullptr);
                active_ = false;
            }
        }

    private:
        std::wstring path_;
        HKEY key_ = nullptr;
        bool ok_ = false;
        bool active_ = false;
    };

    const MimeType* Find(const std::vector<MimeType>& v, const std::wstring& type)
    {
        for (const MimeType& m : v)
        {
            if (m.contentType == type)
            {
                return &m;
            }
        }
        return nullptr;
    }

    std::string Utf8(const std::wstring& w)
    {
        return rews::exports::NarrowAnsi(w, CP_UTF8);
    }

    void RegistryWalk()
    {
        const std::wstring db = L"MIME\\Database\\Content Type\\";
        const std::wstring clsid = L"{0BADF00D-0000-4000-8000-000000000001}";

        // An empty root: the walk reports where it failed and returns no rows.
        {
            FakeClassesRoot empty;
            CHECK(empty.ok());
            CHECK(empty.Override());
            const auto scan = EnumerateMimeTypes();
            empty.Release();
            CHECK(!scan.ok());
            CHECK(scan.items.empty());
            CHECK(scan.Describe().find(L"MIME\\Database\\Content Type") != std::wstring::npos);
        }

        FakeClassesRoot hkcr;
        CHECK(hkcr.ok());

        // A full row: extension, CLSID with name, Version subkey, ProgID value and an
        // expandable server, ProgID with binary EditFlags, open command and icon.
        CHECK(hkcr.Sz(db + L"text/x-rews-full", L"Extension", L".rewsfull"));
        CHECK(hkcr.Sz(db + L"text/x-rews-full", L"CLSID", clsid));
        CHECK(hkcr.Sz(L"CLSID\\" + clsid, nullptr, L"Rews Test Plugin"));
        CHECK(hkcr.Sz(L"CLSID\\" + clsid, L"ProgID", L"Rews.Plugin.1"));
        CHECK(hkcr.Sz(L"CLSID\\" + clsid + L"\\Version", nullptr, L"1.2.3"));
        CHECK(hkcr.Sz(L"CLSID\\" + clsid + L"\\InProcServer32", nullptr, L"%SystemRoot%\\rews-test.dll", REG_EXPAND_SZ));
        CHECK(hkcr.Sz(L".rewsfull", nullptr, L"rews.testfile"));
        const BYTE editFlags[4] = {0x00, 0x00, 0x01, 0x00}; // FTA_OpenIsSafe as REG_BINARY
        CHECK(hkcr.Set(L"rews.testfile", L"EditFlags", REG_BINARY, editFlags, sizeof(editFlags)));
        CHECK(hkcr.Sz(L"rews.testfile\\shell\\open\\command", nullptr, L"rews-test.exe \"%1\""));
        CHECK(hkcr.Sz(L"rews.testfile\\DefaultIcon", nullptr, L"rews-test.exe,3"));

        // Hostile rows.
        const std::wstring longName = L"text/" + std::wstring(250, L'x'); // 255 characters, the key name limit
        CHECK(longName.size() == 255);
        CHECK(hkcr.Sz(db + longName, L"Extension", L".rewslong"));
        const DWORD dword = 0x41414141;
        CHECK(hkcr.Set(db + L"text/x-rews-dword", L"Extension", REG_DWORD, &dword, sizeof(dword)));
        CHECK(hkcr.Sz(db + L"text/x-rews-empty", L"Extension", L""));
        const wchar_t unterminated[] = {L'.', L'r', L'w', L'u'};
        CHECK(hkcr.Set(db + L"text/x-rews-odd", L"Extension", REG_SZ, unterminated, 7)); // 3.5 characters, no NUL
        CHECK(hkcr.Key(db + L"text/x-rews-bare"));
        CHECK(hkcr.Sz(db + L"text/x-rews-noprog", L"Extension", L".rewsnoprog")); // extension key absent

        CHECK(hkcr.Override());
        const auto scan = EnumerateMimeTypes();
        hkcr.Release();

        CHECK(scan.ok());
        CHECK(scan.Describe().empty());
        CHECK(scan.items.size() == 7);

        const MimeType* full = Find(scan.items, L"text/x-rews-full");
        CHECK(full != nullptr);
        if (full != nullptr)
        {
            CHECK(full->extension == L".rewsfull");
            CHECK(full->clsid == clsid);
            CHECK(full->pluginName == L"Rews Test Plugin");
            CHECK(full->pluginVersion == L"1.2.3");
            CHECK(full->pluginProgId == L"Rews.Plugin.1");
            wchar_t sysRoot[MAX_PATH] = {};
            CHECK(::GetEnvironmentVariableW(L"SystemRoot", sysRoot, MAX_PATH) > 0);
            CHECK(full->pluginFile == std::wstring(sysRoot) + L"\\rews-test.dll");
            CHECK(!full->fileDialog);
            CHECK(full->column(7) == L"No");
            CHECK(full->openCommand == L"rews-test.exe \"%1\"");
            CHECK(full->defaultIcon == L"rews-test.exe,3");
        }

        // The whole 255-character name, where the original cuts at 63 (recorded deviation).
        const MimeType* lng = Find(scan.items, longName);
        CHECK(lng != nullptr && lng->extension == L".rewslong");

        const MimeType* dw = Find(scan.items, L"text/x-rews-dword");
        CHECK(dw != nullptr && dw->extension.empty() && dw->fileDialog);

        const MimeType* emp = Find(scan.items, L"text/x-rews-empty");
        CHECK(emp != nullptr && emp->extension.empty() && emp->column(7) == L"Yes");

        // RegGetValueW terminates the string, the dangling odd byte is dropped.
        const MimeType* odd = Find(scan.items, L"text/x-rews-odd");
        CHECK(odd != nullptr && odd->extension == L".rw");

        const MimeType* bare = Find(scan.items, L"text/x-rews-bare");
        CHECK(bare != nullptr && bare->extension.empty() && bare->clsid.empty() && bare->pluginName.empty());

        const MimeType* noprog = Find(scan.items, L"text/x-rews-noprog");
        CHECK(noprog != nullptr && noprog->openCommand.empty() && noprog->fileDialog);
    }

    void Reports()
    {
        std::vector<int> all;
        for (int c = 0; c < kColumnCount; ++c)
        {
            all.push_back(c);
        }

        // Known answer: the original's /stab line, every field followed by a tab, then CRLF.
        MimeType plain;
        plain.contentType = L"text/x-rews";
        plain.extension = L".rews";
        plain.clsid = L"{0BADF00D-0000-4000-8000-000000000002}";
        CHECK(BuildReport({plain}, all, ExportFormat::Tab) ==
              L"text/x-rews\t.rews\t\t\t\t\t{0BADF00D-0000-4000-8000-000000000002}\tYes\t\t\r\n");
        CHECK(BuildReport({}, all, ExportFormat::Tab).empty());

        // Hostile sentinels in every text column, in both HTML layouts.
        std::vector<MimeType> rows;
        for (const std::wstring& h : rews::exports::kHostile)
        {
            MimeType m;
            m.contentType = h;
            m.extension = h;
            m.pluginName = h;
            m.pluginVersion = h;
            m.pluginProgId = h;
            m.pluginFile = h;
            m.clsid = h;
            m.openCommand = h;
            rows.push_back(m);
        }
        for (const ExportFormat f : {ExportFormat::HtmlHorizontal, ExportFormat::HtmlVertical})
        {
            const std::wstring html = BuildReport(rows, all, f);
            CHECK(!html.empty());
            CHECK(!rews::exports::HasRawMarkup(html));
            CHECK(html.find(L"&lt;x-inj a=&quot;1&quot;&gt;") != std::wstring::npos);
            CHECK(html.find(L"a&amp;b") != std::wstring::npos);
            CHECK(html.find(L"]]&gt;") != std::wstring::npos);
        }

        // Every format reaches the file as the UTF-8 of BuildReport, byte for byte.
        const rews::test::TempDir dir;
        CHECK(dir.ok());
        for (const ExportFormat f : {ExportFormat::Text, ExportFormat::Tab, ExportFormat::Tabular,
                                     ExportFormat::HtmlHorizontal, ExportFormat::HtmlVertical})
        {
            const std::filesystem::path p = dir.path() / L"report.txt";
            CHECK(WriteReport(p.wstring(), rows, all, f));
            const std::vector<unsigned char> got = rews::test::ReadAll(p);
            const std::string want = Utf8(BuildReport(rows, all, f));
            CHECK(std::string(got.begin(), got.end()) == want);
        }

        // A failed save is reported, never taken as success (Q-M13).
        CHECK(!WriteReport((dir.path() / L"no-such-folder" / L"r.txt").wstring(), rows, all, ExportFormat::Tab));
        const std::filesystem::path ro = dir.Write(L"ro.txt", std::string_view("x"));
        CHECK(!ro.empty());
        HANDLE h = ::CreateFileW(ro.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        CHECK(h != INVALID_HANDLE_VALUE);
        if (h != INVALID_HANDLE_VALUE)
        {
            CHECK(!WriteReport(h, rows, all, ExportFormat::Tab));
            ::CloseHandle(h);
        }
    }
}

int main()
{
    RegistryWalk();
    Reports();
    return rews::test::Report("MIMEViewTests");
}
