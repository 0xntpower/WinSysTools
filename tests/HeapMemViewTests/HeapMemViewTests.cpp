// HeapMemViewTests -- the heap walker, the report builders, the read handle and
// the config of HeapMemView (N-H1, N-M6, T-H6, T-H5, T-M9, Q-M13, A-M5, S-L10).
//
// The walker is checked against an oracle: the original's own algorithm
// (sub_140004C68, one ReadProcessMemory per entry, a 4 KiB step after a read
// that returns nothing), kept here as LegacyScan. Both scan the same frozen
// helper process this test starts, and must list the same blocks. The helpers
// are copies of this exe in a helper mode:
//
//   --alloc <count> <size> <event>   a private heap (HEAP_NO_SERIALIZE, so no
//                                    low-fragmentation front end) with count
//                                    blocks, every fifth one freed, then waits
//   --corrupt <event>                a private heap whose LastValidEntry was
//                                    overwritten with a far address, then waits
//   --perf                           the T-H6 numbers for the perf probe
//   --drive <exe>                    integration.ps1: the tool's GUI scan of a helper
//
// Every helper is killed by the test that started it.
#include <windows.h>
#include <tlhelp32.h>
#include <commctrl.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>
#include "check.h"
#include "TempDir.h"
#include "ExportChecks.h"
#include "HeapMemView/HeapEnumerator.h"
#include "HeapMemView/Export.h"
#include "HeapMemView/Config.h"

namespace
{
    namespace fs = std::filesystem;
    using rews::test::SelfPath;
    using rews::test::UniqueHandle;

    constexpr DWORD kReadyTimeoutMs = 60000;
    constexpr uint64_t kFarAddress = 0x00007FF000000000ull;
    constexpr double kCorruptBudgetSeconds = 5.0;
    constexpr SIZE_T kHelperHeapBytes = SIZE_T{512} << 20;

    // ---- helper modes ---------------------------------------------------------------
    // A fixed-size heap is one segment. The original follows the segment list
    // only when the link's low 12 bits are 0x10, and on Windows 10 and 11 they are
    // 0x18, so it walks the first segment of each heap only. The rebuild does the
    // same, so the helper keeps every block in that segment.
    int HelperAlloc(int count, int size, const wchar_t* event)
    {
        HANDLE heap = ::HeapCreate(HEAP_NO_SERIALIZE, 0, kHelperHeapBytes);
        if (!heap)
        {
            return 2;
        }
        std::vector<void*> blocks(static_cast<size_t>(count));
        for (int i = 0; i < count; ++i)
        {
            blocks[static_cast<size_t>(i)] = ::HeapAlloc(heap, 0, static_cast<SIZE_T>(size + 16 * (i % 4)));
        }
        for (int i = 0; i < count; i += 5)
        {
            ::HeapFree(heap, 0, blocks[static_cast<size_t>(i)]);
        }
        HANDLE ready = ::OpenEventW(EVENT_MODIFY_STATE, FALSE, event);
        if (!ready || !::SetEvent(ready))
        {
            return 3;
        }
        ::Sleep(INFINITE);
        return 0;
    }

    int HelperCorrupt(const wchar_t* event)
    {
        HANDLE heap = ::HeapCreate(HEAP_NO_SERIALIZE, 0, 0);
        if (!heap)
        {
            return 2;
        }
        for (int i = 0; i < 100; ++i)
        {
            static_cast<void>(::HeapAlloc(heap, 0, 128));
        }
        // _HEAP_SEGMENT.LastValidEntry at +0x48 (the offset the walker reads).
        const uint64_t farAddr = kFarAddress;
        std::memcpy(static_cast<BYTE*>(heap) + 0x48, &farAddr, sizeof(farAddr));
        HANDLE ready = ::OpenEventW(EVENT_MODIFY_STATE, FALSE, event);
        if (!ready || !::SetEvent(ready))
        {
            return 3;
        }
        ::Sleep(INFINITE);
        return 0;
    }

    // A helper this test starts and kills.
    class Helper
    {
    public:
        explicit Helper(const std::wstring& args)
        {
            const std::wstring event = L"Local\\rews-hmv-" + std::to_wstring(::GetCurrentProcessId()) + L"-" +
                                       std::to_wstring(::GetTickCount64());
            m_ready.reset(::CreateEventW(nullptr, TRUE, FALSE, event.c_str()));
            std::wstring cmd = rews::test::QuoteArg(SelfPath()) + L" " + args + L" " + event;
            STARTUPINFOW si{};
            si.cb = sizeof(si);
            PROCESS_INFORMATION pi{};
            if (!m_ready || !::CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                                              nullptr, &si, &pi))
            {
                return;
            }
            m_process.reset(pi.hProcess);
            ::CloseHandle(pi.hThread);
            m_pid = pi.dwProcessId;
            const HANDLE wait[2] = {m_ready.get(), m_process.get()};
            m_ok = ::WaitForMultipleObjects(2, wait, FALSE, kReadyTimeoutMs) == WAIT_OBJECT_0;
        }
        ~Helper()
        {
            if (m_process)
            {
                ::TerminateProcess(m_process.get(), 0);
                ::WaitForSingleObject(m_process.get(), 5000);
            }
        }
        Helper(const Helper&) = delete;
        Helper& operator=(const Helper&) = delete;
        [[nodiscard]] bool ok() const { return m_ok; }
        [[nodiscard]] DWORD pid() const { return m_pid; }

    private:
        UniqueHandle m_ready;
        UniqueHandle m_process;
        DWORD m_pid = 0;
        bool m_ok = false;
    };

    // ---- the original's algorithm, as the oracle ---------------------------------------
    template <class T> T At(const BYTE* p, size_t off)
    {
        T v{};
        std::memcpy(&v, p + off, sizeof(T));
        return v;
    }

    uint64_t g_legacyReadTicks = 0;

    std::vector<HeapBlock> LegacyScan(DWORD pid, const HeapScanOptions& opt)
    {
        std::vector<HeapBlock> out;
        const UniqueHandle proc(::OpenProcess(PROCESS_VM_READ | PROCESS_QUERY_INFORMATION, FALSE, pid));
        const UniqueHandle snap(::CreateToolhelp32Snapshot(TH32CS_SNAPHEAPLIST, pid));
        if (!proc || !snap || snap.get() == INVALID_HANDLE_VALUE)
        {
            return out;
        }
        HEAPLIST32 hl{sizeof(hl)};
        for (BOOL more = ::Heap32ListFirst(snap.get(), &hl); more; more = ::Heap32ListNext(snap.get(), &hl))
        {
            uint64_t segPtr = hl.th32HeapID;
            for (int seg = 0; seg < 64 && segPtr != 0; ++seg)
            {
                BYTE buf[0x1B0] = {};
                SIZE_T got = 0;
                ::ReadProcessMemory(proc.get(), reinterpret_cast<LPCVOID>(segPtr), buf, sizeof(buf), &got);
                if (got == 0)
                {
                    break;
                }
                if (At<DWORD>(buf, 0x10) == 0xFFEEFFEE)
                {
                    uint64_t entry = At<uint64_t>(buf, 0x40);
                    const uint64_t lastValid = At<uint64_t>(buf, 0x48);
                    const uint16_t encSize = At<uint16_t>(buf, 0x88);
                    const BYTE encFlags = buf[0x8A];
                    while (entry < lastValid)
                    {
                        BYTE ent[16] = {};
                        SIZE_T n = 0;
                        LARGE_INTEGER q0{};
                        LARGE_INTEGER q1{};
                        ::QueryPerformanceCounter(&q0);
                        ::ReadProcessMemory(proc.get(), reinterpret_cast<LPCVOID>(entry), ent, sizeof(ent), &n);
                        ::QueryPerformanceCounter(&q1);
                        g_legacyReadTicks += static_cast<uint64_t>(q1.QuadPart - q0.QuadPart);
                        if (n == 0)
                        {
                            entry += 0x1000;
                            continue;
                        }
                        const uint32_t size = 16u * static_cast<uint16_t>(At<uint16_t>(ent, 8) ^ encSize);
                        if (size == 0)
                        {
                            break;
                        }
                        HeapBlock b;
                        b.heap = hl.th32HeapID;
                        b.header = entry;
                        b.rawSize = size;
                        b.flags = static_cast<BYTE>(ent[10] ^ encFlags);
                        b.segIndex = seg;
                        const uint32_t data = b.blockSize();
                        if (size >= 16 && (b.flags & 1) && !(opt.useFromSize && data < opt.fromSize) &&
                            !(opt.useToSize && data > opt.toSize))
                        {
                            out.push_back(b);
                        }
                        entry += size;
                    }
                }
                const uint64_t flink = At<uint64_t>(buf, 0x18);
                if ((flink & 0xFFF) != 0x10)
                {
                    break;
                }
                segPtr = flink - 0x10;
            }
        }
        return out;
    }

    using Key = std::tuple<uint64_t, uint64_t, uint32_t, uint32_t, int32_t>;

    std::vector<Key> Keys(const std::vector<HeapBlock>& v)
    {
        std::vector<Key> k;
        k.reserve(v.size());
        for (const HeapBlock& b : v)
        {
            k.emplace_back(b.heap, b.header, b.rawSize, b.flags, b.segIndex);
        }
        return k;
    }

    long long Frequency()
    {
        LARGE_INTEGER f{};
        ::QueryPerformanceFrequency(&f);
        return f.QuadPart;
    }

    double Seconds(std::chrono::steady_clock::time_point t0)
    {
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    }

    // ---- walker ----------------------------------------------------------------------
    void TestWalker()
    {
        HeapScanOptions all;
        all.useFromSize = false;

        Helper h(L"--alloc 20000 96");
        CHECK(h.ok());
        if (h.ok())
        {
            for (const HeapScanOptions& opt : {HeapScanOptions{}, all})
            {
                HeapScanStats stats;
                const rews::ScanResult<HeapBlock> r = EnumerateHeapBlocks(h.pid(), opt, {}, &stats);
                CHECK(r.ok());
                const std::vector<HeapBlock> legacy = LegacyScan(h.pid(), opt);
                CHECK(!legacy.empty());
                CHECK(Keys(r.items) == Keys(legacy));
#if !defined(__SANITIZE_ADDRESS__)
                // The helper heap holds 16,000 busy blocks of 96 to 144 bytes. Under
                // ASan the helper's HeapAlloc is ASan's, so only the oracle holds there.
                CHECK(r.items.size() >= 16000);
                CHECK(stats.reads * 20 < stats.entries);
                CHECK(stats.queries < 100);
#endif
                NOTE("helper: %zu blocks, %llu entries walked, %llu reads", r.items.size(),
                     static_cast<unsigned long long>(stats.entries), static_cast<unsigned long long>(stats.reads));
            }
        }

        // A LastValidEntry far past the segment: the walk stops at the end of the
        // segment's reservation and finishes at once (T-H6, Q-M11).
        Helper c(L"--corrupt");
        CHECK(c.ok());
        if (c.ok())
        {
            const auto t0 = std::chrono::steady_clock::now();
            const rews::ScanResult<HeapBlock> r = EnumerateHeapBlocks(c.pid(), all);
            const double s = Seconds(t0);
            CHECK(r.ok());
            CHECK(s < kCorruptBudgetSeconds);
            NOTE("corrupt LastValidEntry: %zu blocks in %.3f s", r.items.size(), s);
        }

        // A stop request ends the walk.
        if (h.ok())
        {
            std::stop_source src;
            src.request_stop();
            const rews::ScanResult<HeapBlock> r = EnumerateHeapBlocks(h.pid(), all, src.get_token());
            CHECK(r.ok());
        }

        // A process that cannot be opened is an error, not an empty list (A-M5).
        const rews::ScanResult<HeapBlock> bad = EnumerateHeapBlocks(0xFFFFFFFCu, all);
        CHECK(!bad.ok() && bad.items.empty() && bad.where == L"OpenProcess");
        CHECK(!bad.Describe().empty());
    }

    void TestProcessMemory()
    {
        ProcessMemory m;
        CHECK(m.Read(0, nullptr, 0) == 0);
        CHECK(m.Open(::GetCurrentProcessId()));
        const char local[] = "rews-hmv-read";
        char got[sizeof(local)] = {};
        CHECK(m.Read(reinterpret_cast<uint64_t>(local), got, sizeof(got)) == sizeof(got));
        CHECK(std::memcmp(local, got, sizeof(local)) == 0);
        m.Close();
        CHECK(m.Read(reinterpret_cast<uint64_t>(local), got, sizeof(got)) == 0);
    }

    // ---- exports (T-H5, Q-M13, S-L10) ------------------------------------------------
    HeapBlock Block(const std::wstring& preview)
    {
        HeapBlock b;
        b.heap = 0x1090000;
        b.header = 0x1090740;
        b.rawSize = 96;
        b.flags = 1;
        b.segIndex = 0;
        b.preview = preview;
        b.previewDone = true;
        return b;
    }

    void TestExports(const fs::path& dir)
    {
        const std::vector<int> cols{0, 1, 2, 3, 4, 5, 6};
        const std::vector<HeapBlock> one{Block(L"a&b<c>\"d")};
        CHECK(BuildReport(one, cols, ExportFormat::Tab) ==
              L"Data Address\tHeader Address\tBlock Size\tHeap Handle\tSegment Index\tNew\tData Preview\r\n"
              L"0x0000000001090750\t0x0000000001090740\t80\t0x0000000001090000\t0\t\ta&b<c>\"d\r\n");
        const std::wstring html = BuildReport(one, cols, ExportFormat::HtmlHorizontal);
        CHECK(html.find(L"<td nowrap>a&amp;b&lt;c&gt;\"d</td>") != std::wstring::npos);
        CHECK(html.find(L"<td nowrap>&nbsp;</td>") != std::wstring::npos);
        const std::wstring xml = BuildReport(one, cols, ExportFormat::Xml);
        CHECK(xml.find(L"<DataPreview>a&amp;b&lt;c&gt;&quot;d</DataPreview>") != std::wstring::npos);

        std::vector<HeapBlock> hostile;
        for (const std::wstring& s : rews::exports::kHostile)
        {
            hostile.push_back(Block(s));
        }
        for (ExportFormat f : {ExportFormat::HtmlHorizontal, ExportFormat::HtmlVertical, ExportFormat::Xml})
        {
            CHECK(!rews::exports::HasRawMarkup(BuildReport(hostile, cols, f)));
        }
        const fs::path xmlFile = dir / L"hostile.xml";
        CHECK(WriteReport(xmlFile.wstring(), hostile, cols, ExportFormat::Xml));
        const std::vector<unsigned char> bytes = rews::test::ReadAll(xmlFile);
        std::wstring why;
        CHECK(rews::exports::XmlParsesStrictly(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()), &why));
        CHECK(std::find(bytes.begin(), bytes.end(), 0x01) == bytes.end());

        CHECK(!WriteReport((dir / L"missing" / L"x.txt").wstring(), one, cols, ExportFormat::Text));
        const fs::path ro = dir / L"ro.txt";
        CHECK(rews::test::WriteAll(ro, std::string_view("x")));
        HANDLE h = ::CreateFileW(ro.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        CHECK(h != INVALID_HANDLE_VALUE);
        if (h != INVALID_HANDLE_VALUE)
        {
            CHECK(!WriteReportTo(h, one, cols, ExportFormat::Text));
            ::CloseHandle(h);
        }
    }

    // ---- config (T-M9) ----------------------------------------------------------------
    void TestConfig(const fs::path& dir)
    {
        const fs::path fixture = rews::test::FixturePath(L"cfg\\HeapMemView_original.cfg");
        const std::vector<unsigned char> original = rews::test::ReadAll(fixture);
        CHECK(!original.empty());
        Settings s;
        LoadSettings(s, fixture.wstring());
        CHECK(s.showGridLines && s.saveFilterIndex == 3 && s.verSplitLoc == 20000 && s.bytesPerLine == 8);
        CHECK(s.displayMemHeader && s.newMarkColor == 12345678 && !s.markNew);
        CHECK(s.filterFromSize == 64 && s.filterToSize == 5000 && !s.filterUseFrom && s.filterUseTo);
        CHECK(s.defaultExportExt == L"dat" && s.displayAbove127 && s.dataPreviewBytes == 48);
        CHECK(s.dataPreviewMode == 2 && s.dataPreviewStartByte == 4 && s.selectProcessSort == 1);
        CHECK(s.lastProcess == L"rews-fixture.exe" && !s.displayMemoryAddress && s.autoSortOnRefresh && s.sortColumn == 2);
        CHECK((s.visible == std::vector<int>{6, 0, 1, 2, 3, 4, 5}));
        CHECK(s.havePlacement);
        std::vector<int> widths;
        for (int c : s.visible)
        {
            widths.push_back(s.width[c]);
        }
        const fs::path saved = dir / L"HeapMemView.cfg";
        SaveSettings(s, saved.wstring(), widths);
        CHECK(rews::test::ReadAll(saved) == original);
    }

    // ---- GUI driver for integration.ps1 -----------------------------------------------
    // Starts a helper heap, starts the tool, picks the helper in Select Process
    // (ID_FILE_SELECTPROC, 40023) and prints the "N Memory Blocks" status text
    // once the scan is in.
    struct FindTop
    {
        DWORD pid;
        const wchar_t* cls;
        HWND hwnd;
    };

    BOOL CALLBACK FindTopProc(HWND h, LPARAM lp)
    {
        auto* f = reinterpret_cast<FindTop*>(lp);
        DWORD pid = 0;
        ::GetWindowThreadProcessId(h, &pid);
        wchar_t cls[64] = {};
        ::GetClassNameW(h, cls, 64);
        if (pid == f->pid && ::IsWindowVisible(h) && wcscmp(cls, f->cls) == 0)
        {
            f->hwnd = h;
        }
        return TRUE;
    }

    HWND WaitTop(DWORD pid, const wchar_t* cls)
    {
        FindTop f{pid, cls, nullptr};
        for (int t = 0; t < 300 && !f.hwnd; ++t)
        {
            ::Sleep(100);
            ::EnumWindows(FindTopProc, reinterpret_cast<LPARAM>(&f));
        }
        return f.hwnd;
    }

    int Drive(const std::wstring& exe)
    {
        Helper helper(L"--alloc 20000 96");
        if (!helper.ok())
        {
            std::printf("helper failed\n");
            return 2;
        }
        std::wstring cmd = rews::test::QuoteArg(exe);
        const std::wstring dir = fs::path(exe).parent_path().wstring();
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        if (!::CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, dir.c_str(), &si, &pi))
        {
            std::printf("start failed\n");
            return 2;
        }
        const UniqueHandle process(pi.hProcess);
        const UniqueHandle thread(pi.hThread);
        int result = 1;
        const HWND frame = WaitTop(pi.dwProcessId, L"HeapMemView");
        BYTE* remote = static_cast<BYTE*>(::VirtualAllocEx(process.get(), nullptr, 8192, MEM_COMMIT, PAGE_READWRITE));
        if (frame && remote)
        {
            ::PostMessageW(frame, WM_COMMAND, MAKEWPARAM(40023, 0), 0);
            const HWND dlg = WaitTop(pi.dwProcessId, L"#32770");
            const HWND lv = dlg ? ::FindWindowExW(dlg, nullptr, L"SysListView32", nullptr) : nullptr;
            int row = -1;
            for (int t = 0; t < 100 && lv && row < 0; ++t)
            {
                ::Sleep(100);
                const int n = static_cast<int>(::SendMessageW(lv, LVM_GETITEMCOUNT, 0, 0));
                for (int i = 0; i < n && row < 0; ++i)
                {
                    LVITEMW it{};
                    it.pszText = reinterpret_cast<LPWSTR>(remote + sizeof(LVITEMW));
                    it.cchTextMax = 64;
                    ::WriteProcessMemory(process.get(), remote, &it, sizeof(it), nullptr);
                    ::SendMessageW(lv, LVM_GETITEMTEXTW, static_cast<WPARAM>(i), reinterpret_cast<LPARAM>(remote));
                    wchar_t text[64] = {};
                    ::ReadProcessMemory(process.get(), remote + sizeof(LVITEMW), text, sizeof(text) - 2, nullptr);
                    if (static_cast<DWORD>(_wtoi(text)) == helper.pid())
                    {
                        row = i;
                    }
                }
            }
            if (row >= 0)
            {
                LVITEMW st{};
                st.stateMask = LVIS_SELECTED | LVIS_FOCUSED;
                st.state = LVIS_SELECTED | LVIS_FOCUSED;
                ::WriteProcessMemory(process.get(), remote, &st, sizeof(st), nullptr);
                ::SendMessageW(lv, LVM_SETITEMSTATE, static_cast<WPARAM>(row), reinterpret_cast<LPARAM>(remote));
                ::PostMessageW(dlg, WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED), reinterpret_cast<LPARAM>(::GetDlgItem(dlg, IDOK)));
                const HWND status = ::FindWindowExW(frame, nullptr, L"msctls_statusbar32", nullptr);
                std::wstring last;
                int stable = 0;
                for (int t = 0; t < 600 && stable < 10; ++t)
                {
                    ::Sleep(100);
                    wchar_t text[128] = {};
                    ::SendMessageTimeoutW(status, WM_GETTEXT, 128, reinterpret_cast<LPARAM>(text), SMTO_ABORTIFHUNG, 2000, nullptr);
                    stable = (last == text && _wtoi(text) > 0) ? stable + 1 : 0;
                    last = text;
                }
                std::printf("status=%ls\n", last.c_str());
                result = _wtoi(last.c_str()) > 0 ? 0 : 1;
            }
            else
            {
                std::printf("helper row not found\n");
            }
        }
        if (remote)
        {
            ::VirtualFreeEx(process.get(), remote, 0, MEM_RELEASE);
        }
        if (frame)
        {
            ::PostMessageW(frame, WM_CLOSE, 0, 0);
        }
        if (::WaitForSingleObject(process.get(), 10000) != WAIT_OBJECT_0)
        {
            ::TerminateProcess(process.get(), 1);
        }
        std::fflush(stdout);
        return result;
    }

    // ---- perf (T-H6) ------------------------------------------------------------------
    int Perf()
    {
        HeapScanOptions all;
        all.useFromSize = false;
        Helper h(L"--alloc 1000000 96");
        if (!h.ok())
        {
            std::printf("helper failed\n");
            return 2;
        }
        // The Toolhelp heap list alone, which both walks pay for.
        auto t0 = std::chrono::steady_clock::now();
        {
            const UniqueHandle snap(::CreateToolhelp32Snapshot(TH32CS_SNAPHEAPLIST, h.pid()));
            HEAPLIST32 hl{sizeof(hl)};
            for (BOOL more = ::Heap32ListFirst(snap.get(), &hl); more; more = ::Heap32ListNext(snap.get(), &hl))
            {
            }
        }
        const double snapshot = Seconds(t0);
        // The original walk first, so the helper's pages are resident for both.
        t0 = std::chrono::steady_clock::now();
        const std::vector<HeapBlock> legacy = LegacyScan(h.pid(), all);
        const double legacySeconds = Seconds(t0);
        HeapScanStats stats;
        t0 = std::chrono::steady_clock::now();
        const rews::ScanResult<HeapBlock> r = EnumerateHeapBlocks(h.pid(), all, {}, &stats);
        const double scan = Seconds(t0);
        const bool same = Keys(r.items) == Keys(legacy);
        Helper c(L"--corrupt");
        if (!c.ok())
        {
            std::printf("helper failed\n");
            return 2;
        }
        t0 = std::chrono::steady_clock::now();
        const rews::ScanResult<HeapBlock> cr = EnumerateHeapBlocks(c.pid(), all);
        const double corrupt = Seconds(t0);
        std::printf("blocks=%zu\nentries=%llu\nqueries=%llu\nreads=%llu\nreadsPerEntry=%.5f\nscanSeconds=%.3f\nlegacySeconds=%.3f\n"
                    "same=%d\ncorruptSeconds=%.3f\nsnapshotSeconds=%.3f\nreadSeconds=%.3f\nlegacyReadSeconds=%.3f\n",
                    r.items.size(), static_cast<unsigned long long>(stats.entries), static_cast<unsigned long long>(stats.queries),
                    static_cast<unsigned long long>(stats.reads),
                    stats.entries ? static_cast<double>(stats.reads) / static_cast<double>(stats.entries) : 1.0, scan,
                    legacySeconds, same ? 1 : 0, corrupt, snapshot, static_cast<double>(stats.readTicks) / static_cast<double>(Frequency()),
                    static_cast<double>(g_legacyReadTicks) / static_cast<double>(Frequency()));
        return same && r.ok() && cr.ok() ? 0 : 1;
    }
}

int wmain(int argc, wchar_t** argv)
{
    if (argc >= 5 && wcscmp(argv[1], L"--alloc") == 0)
    {
        return HelperAlloc(_wtoi(argv[2]), _wtoi(argv[3]), argv[4]);
    }
    if (argc >= 3 && wcscmp(argv[1], L"--corrupt") == 0)
    {
        return HelperCorrupt(argv[2]);
    }
    if (argc >= 2 && wcscmp(argv[1], L"--perf") == 0)
    {
        return Perf();
    }
    if (argc >= 3 && wcscmp(argv[1], L"--drive") == 0)
    {
        return Drive(argv[2]);
    }

    TestProcessMemory();
    rews::test::TempDir tmp;
    CHECK(tmp.ok());
    if (tmp.ok())
    {
        TestExports(tmp.path());
        TestConfig(tmp.path());
    }
    TestWalker();
    return rews::test::Report("HeapMemViewTests");
}
