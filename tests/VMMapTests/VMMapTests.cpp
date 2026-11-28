// VMMapTests.cpp -- tests for the VMMap recreation (G1).
//
// The capture and the process list run against children this test starts
// itself, one of them suspended so its working set holds still. HKCU is
// redirected to a throwaway key for the settings.
//
//   device names   a synthetic device map, the separator rule, the real C: drive (V-M1)
//   working set    the one-call reading bucketed into regions equals the old
//                  per-page QueryWorkingSetEx reading on a suspended child (V-L1)
//   capture        totals add up, images are named once per allocation (V-M1)
//   CSV            exact text for a synthetic snapshot, hostile details quoted,
//                  a failed write reported (Q-M13)
//   process list   this process and its child found with user and sizes (V-L2)
//   settings       round trip, an unterminated face name (A-M1, B-L4)
//   empty WS       the trim works on a child, fails on a missing PID (A-M1)
#include "VMMap/MemSnapshot.h"
#include "VMMap/Export.h"
#include "VMMap/ProcessList.h"
#include "VMMap/Settings.h"
#include "check.h"
#include "ExportChecks.h"
#include "TempDir.h"

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

namespace
{
    using rews::test::QuoteArg;
    using rews::test::SelfPath;

    struct Child
    {
        PROCESS_INFORMATION pi{};
        bool ok = false;

        explicit Child(DWORD flags)
        {
            std::wstring cmd = QuoteArg(SelfPath()) + L" --seed";
            STARTUPINFOW si{};
            si.cb = sizeof(si);
            ok = ::CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, flags, nullptr, nullptr, &si, &pi) != FALSE;
            if (ok && (flags & CREATE_SUSPENDED) == 0)
            {
                ::Sleep(500);
            }
        }

        ~Child()
        {
            if (pi.hProcess)
            {
                ::TerminateProcess(pi.hProcess, 0);
                ::WaitForSingleObject(pi.hProcess, 5000);
                ::CloseHandle(pi.hProcess);
                ::CloseHandle(pi.hThread);
            }
        }

        Child(const Child&) = delete;
        Child& operator=(const Child&) = delete;
    };

    struct HkcuRedirect
    {
        std::wstring path = L"Software\\rews-VMMapTests-" + std::to_wstring(::GetCurrentProcessId());
        HKEY key = nullptr;
        bool ok = false;

        HkcuRedirect()
        {
            ok = ::RegCreateKeyExW(HKEY_CURRENT_USER, path.c_str(), 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &key,
                                   nullptr) == ERROR_SUCCESS &&
                 ::RegOverridePredefKey(HKEY_CURRENT_USER, key) == ERROR_SUCCESS;
        }

        ~HkcuRedirect()
        {
            ::RegOverridePredefKey(HKEY_CURRENT_USER, nullptr);
            if (key)
            {
                ::RegCloseKey(key);
            }
            ::RegDeleteTreeW(HKEY_CURRENT_USER, path.c_str());
            ::RegDeleteKeyW(HKEY_CURRENT_USER, path.c_str());
        }

        HkcuRedirect(const HkcuRedirect&) = delete;
        HkcuRedirect& operator=(const HkcuRedirect&) = delete;
    };

    void TestDevices()
    {
        const vm::detail::DeviceMap map{{L"\\Device\\Foo", L"Z:"}, {L"\\Device\\HarddiskVolume9", L"Y:"}};
        CHECK(vm::detail::DeviceToDrive(L"\\Device\\Foo\\a\\b.dll", map) == L"Z:\\a\\b.dll");
        CHECK(vm::detail::DeviceToDrive(L"\\Device\\Foobar\\a.dll", map) == L"\\Device\\Foobar\\a.dll");
        CHECK(vm::detail::DeviceToDrive(L"\\Device\\Foo", map) == L"\\Device\\Foo");
        CHECK(vm::detail::DeviceToDrive(L"\\device\\harddiskvolume9\\x", map) == L"Y:\\x");
        CHECK(vm::detail::DeviceToDrive(L"", map).empty());
        wchar_t target[MAX_PATH] = {};
        CHECK(::QueryDosDeviceW(L"C:", target, MAX_PATH) != 0);
        CHECK(vm::detail::DeviceToDrive(std::wstring(target) + L"\\Windows") == L"C:\\Windows");
    }

    // The per-page reading the capture used before V-L1, as the reference.
    void ReferenceWs(HANDLE proc, vm::Region& r, DWORD pageSize)
    {
        if (r.state != MEM_COMMIT)
        {
            return;
        }
        const uint64_t pages = r.size / pageSize;
        std::vector<PSAPI_WORKING_SET_EX_INFORMATION> info(static_cast<size_t>(pages));
        for (uint64_t i = 0; i < pages; ++i)
        {
            info[static_cast<size_t>(i)].VirtualAddress = reinterpret_cast<PVOID>(r.base + i * pageSize);
        }
        if (info.empty() || !::QueryWorkingSetEx(proc, info.data(), static_cast<DWORD>(info.size() * sizeof(info[0]))))
        {
            return;
        }
        for (const auto& e : info)
        {
            const auto& b = e.VirtualAttributes;
            if (!b.Valid)
            {
                continue;
            }
            r.totalWs += pageSize;
            if (b.Shared)
            {
                r.shareableWs += pageSize;
                r.sharedWs += b.ShareCount > 1 ? pageSize : 0;
            }
            else
            {
                r.privateWs += pageSize;
            }
            r.lockedWs += b.Locked ? pageSize : 0;
        }
    }

    void TestWorkingSet()
    {
        Child child(CREATE_SUSPENDED);
        CHECK(child.ok);
        if (!child.ok)
        {
            return;
        }
        const vm::Snapshot snap = vm::Capture(child.pi.dwProcessId, L"VMMapTests.exe");
        CHECK(snap.ok && !snap.regions.empty());
        SYSTEM_INFO si{};
        ::GetSystemInfo(&si);
        std::vector<vm::Region> ref = snap.regions;
        for (vm::Region& r : ref)
        {
            r.totalWs = r.privateWs = r.shareableWs = r.sharedWs = r.lockedWs = 0;
            ReferenceWs(child.pi.hProcess, r, si.dwPageSize);
        }
        uint64_t total = 0;
        bool same = true;
        for (size_t i = 0; i < ref.size(); ++i)
        {
            const vm::Region& a = snap.regions[i];
            const vm::Region& b = ref[i];
            same = same && a.totalWs == b.totalWs && a.privateWs == b.privateWs && a.shareableWs == b.shareableWs &&
                   a.sharedWs == b.sharedWs && a.lockedWs == b.lockedWs;
            total += a.totalWs;
        }
        CHECK(same);
        CHECK(total > 0);
        CHECK(total == snap.totals[static_cast<int>(vm::Category::Total)].totalWs);

        // Totals add up over the memory categories, and the image of the child is named.
        uint64_t committed = 0;
        for (int c = static_cast<int>(vm::Category::Image); c <= static_cast<int>(vm::Category::PageTable); ++c)
        {
            committed += snap.totals[c].committed;
        }
        CHECK(committed == snap.totals[static_cast<int>(vm::Category::Total)].committed);
        bool self = false;
        for (const vm::Region& r : snap.regions)
        {
            self = self || (r.category == vm::Category::Image &&
                            _wcsicmp(std::filesystem::path(r.details).filename().c_str(), L"VMMapTests.exe") == 0);
        }
        CHECK(self);
        CHECK(!vm::Capture(0xFFFFFFF0u, L"none").ok);
    }

    vm::Snapshot Synthetic()
    {
        vm::Snapshot s;
        s.pid = 4242;
        s.processName = L"synthetic.exe";
        vm::Region img;
        img.base = 0x7FF600000000ULL;
        img.size = 0x2000;
        img.committed = 0x2000;
        img.totalWs = 0x1000;
        img.shareableWs = 0x1000;
        img.category = vm::Category::Image;
        img.state = MEM_COMMIT;
        img.protect = PAGE_EXECUTE_READ;
        img.type = MEM_IMAGE;
        img.details = L"C:\\x\\synthetic.exe";
        s.regions.push_back(img);
        vm::Region heap;
        heap.base = 0x10000;
        heap.size = 1500 * 1024;
        heap.committed = 1500 * 1024;
        heap.privateBytes = 1500 * 1024;
        heap.category = vm::Category::Heap;
        heap.state = MEM_COMMIT;
        heap.protect = PAGE_READWRITE | PAGE_GUARD;
        heap.type = MEM_PRIVATE;
        heap.details = L"Heap ID 0";
        s.regions.push_back(heap);
        vm::Region free;
        free.base = 0x20000;
        free.size = 0x10000;
        free.category = vm::Category::Free;
        free.state = MEM_FREE;
        s.regions.push_back(free);
        s.totals[static_cast<int>(vm::Category::Image)].size = 0x2000;
        s.totals[static_cast<int>(vm::Category::Image)].blocks = 1;
        s.ok = true;
        return s;
    }

    void TestCsv()
    {
        CHECK(vm::GroupBytes(0).empty());
        CHECK(vm::GroupBytes(1234567) == L"1,234,567");
        CHECK(vm::Kb(1) == L"1");
        CHECK(vm::Kb(1536000) == L"1,500");
        CHECK(vm::HexAddr(0x7FF600000000ULL) == L"00007FF600000000");

        const vm::Snapshot s = Synthetic();
        const std::wstring csv = vm::BuildCsv(s);
        CHECK(csv.starts_with(L"\"Process:\",\"synthetic.exe\"\r\n\r\n\"PID:\",\"4242\"\r\n\r\n\r\n"));
        CHECK(csv.find(L"\"Image\",\"8\",\"\",\"\",\"\",\"\",\"\",\"\",\"\",\"1\",\"\"\r\n") != std::wstring::npos);
        CHECK(csv.find(L"\"00007FF600000000\",\"Image\",\"8\",\"8\",\"\",\"4\",\"\",\"4\",\"\",\"\",\"1\","
                       L"\"Execute/Read\",\"C:\\x\\synthetic.exe\"\r\n") != std::wstring::npos);
        CHECK(csv.find(L"\"0000000000010000\",\"Heap\",\"1,500\",\"1,500\",\"1,500\",\"\",\"\",\"\",\"\",\"\",\"1\","
                       L"\"Read/Write/Guard\",\"Heap ID 0\"\r\n") != std::wstring::npos);
        CHECK(csv.find(L"\"Free\",\"64\"") == std::wstring::npos);
        CHECK(vm::BuildCsv(s, true).find(L"\"0000000000020000\",\"Free\",\"64\"") != std::wstring::npos);

        // Hostile details stay inside one quoted cell.
        vm::Snapshot h = Synthetic();
        for (const std::wstring& bad : rews::exports::kHostile)
        {
            vm::Region r = h.regions[1];
            r.details = bad;
            h.regions.push_back(r);
        }
        rews::test::TempDir dir;
        const std::filesystem::path out = dir.path() / L"vmmap.csv";
        CHECK(vm::WriteCsv(h, out.c_str()));
        const std::vector<unsigned char> bytes = rews::test::ReadAll(out);
        CHECK(bytes.size() > 2 && bytes[0] == 0xFF && bytes[1] == 0xFE);
        const std::wstring text(reinterpret_cast<const wchar_t*>(bytes.data()) + 1, (bytes.size() - 2) / 2);
        CHECK(text == vm::BuildCsv(h));
        // Every record after the region header has 13 cells, read with a
        // quote-aware parser, and each hostile string comes back whole.
        std::vector<std::vector<std::wstring>> records(1, std::vector<std::wstring>(1));
        bool inQuote = false;
        for (size_t i = text.find(L"\"Address\""); i < text.size(); ++i)
        {
            const wchar_t c = text[i];
            if (inQuote)
            {
                if (c == L'"' && i + 1 < text.size() && text[i + 1] == L'"')
                {
                    records.back().back() += L'"';
                    ++i;
                }
                else if (c == L'"')
                {
                    inQuote = false;
                }
                else
                {
                    records.back().back() += c;
                }
            }
            else if (c == L'"')
            {
                inQuote = true;
            }
            else if (c == L',')
            {
                records.back().emplace_back();
            }
            else if (c == L'\r' && i + 1 < text.size() && text[i + 1] == L'\n')
            {
                records.emplace_back(1);
                ++i;
            }
        }
        CHECK(!inQuote);
        size_t wrong = 0;
        std::vector<std::wstring> details;
        for (const std::vector<std::wstring>& rec : records)
        {
            if (rec.size() == 1 && rec[0].empty())
            {
                continue;
            }
            wrong += rec.size() == 13 ? 0 : 1;
            details.push_back(rec.back());
        }
        CHECK(wrong == 0);
        for (const std::wstring& bad : rews::exports::kHostile)
        {
            CHECK(std::find(details.begin(), details.end(), bad) != details.end());
        }
        // Failed writes are reported (Q-M13).
        CHECK(!vm::WriteCsv(s, (dir.path() / L"missing" / L"x.csv").c_str()));
        const rews::UniqueFile lock(::CreateFileW(out.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr));
        CHECK(lock.valid());
        CHECK(!vm::WriteCsv(s, out.c_str()));
    }

    void TestProcesses()
    {
        Child child(0);
        CHECK(child.ok);
        const std::vector<vm::ProcInfo> procs = vm::EnumProcesses();
        CHECK(procs.size() > 10);
        const vm::ProcInfo* me = nullptr;
        const vm::ProcInfo* kid = nullptr;
        bool sorted = true;
        for (size_t i = 0; i < procs.size(); ++i)
        {
            me = procs[i].pid == ::GetCurrentProcessId() ? &procs[i] : me;
            kid = procs[i].pid == child.pi.dwProcessId ? &procs[i] : kid;
            sorted = sorted && procs[i].pid != 0 &&
                     (i == 0 || _wcsicmp(procs[i - 1].name.c_str(), procs[i].name.c_str()) <= 0);
        }
        CHECK(sorted);
        CHECK(me && _wcsicmp(me->name.c_str(), L"VMMapTests.exe") == 0);
        CHECK(me && !me->user.empty() && me->arch == L"64-bit" && me->privateBytes > 0 && me->workingSet > 0);
        CHECK(kid && me && kid->user == me->user);
        // The sizes are the ones a direct query of the idle child reports.
        PROCESS_MEMORY_COUNTERS_EX pmc{};
        pmc.cb = sizeof(pmc);
        CHECK(::GetProcessMemoryInfo(child.pi.hProcess, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc),
                                     sizeof(pmc)) != FALSE);
        CHECK(kid && kid->privateBytes == pmc.PrivateUsage && kid->workingSet == pmc.WorkingSetSize);
    }

    void TestSettings()
    {
        HkcuRedirect hkcu;
        CHECK(hkcu.ok);
        const vm::Settings d = vm::LoadSettings();
        CHECK(!d.showFree && !d.placement && !d.font);
        vm::Settings s;
        s.showFree = true;
        LOGFONTW lf{};
        lf.lfHeight = -11;
        wcscpy_s(lf.lfFaceName, L"Consolas");
        s.font = lf;
        CHECK(vm::SaveSettings(s));
        const vm::Settings back = vm::LoadSettings();
        CHECK(back.showFree && back.font && std::wstring(back.font->lfFaceName) == L"Consolas" && !back.placement);
        rews::RegKey k;
        CHECK(k.open(HKEY_CURRENT_USER, vm::kSettingsKey, KEY_SET_VALUE));
        LOGFONTW bad{};
        for (wchar_t& c : bad.lfFaceName)
        {
            c = L'B';
        }
        CHECK(k.setBinary(L"Font", &bad, sizeof(bad)));
        k.reset();
        const vm::Settings odd = vm::LoadSettings();
        CHECK(odd.font && wcslen(odd.font->lfFaceName) == LF_FACESIZE - 1);
    }

    void TestEmptyWorkingSet()
    {
        Child child(0);
        CHECK(child.ok);
        CHECK(vm::EmptyWorkingSet(child.pi.dwProcessId) == ERROR_SUCCESS);
        CHECK(vm::EmptyWorkingSet(0xFFFFFFF0u) != ERROR_SUCCESS);
    }
}

int wmain(int argc, wchar_t** argv)
{
    if (argc > 1 && wcscmp(argv[1], L"--seed") == 0)
    {
        ::Sleep(60000);
        return 0;
    }
    TestDevices();
    TestWorkingSet();
    TestCsv();
    TestProcesses();
    TestSettings();
    TestEmptyWorkingSet();
    return rews::test::Report("VMMapTests");
}
