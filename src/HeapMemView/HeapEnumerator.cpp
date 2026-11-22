// HeapEnumerator.cpp -- the heap-block walk, recovered from sub_140002074 (heap
// list), sub_140004C68 (NT6+ walker) and the collector filter sub_140001F64.
//
// The original picks the walker by OS major version. Windows XP and Server 2003
// (major <= 5) use the pre-Vista layout (sub_140004E00), everything from Vista on
// uses the NT6+ layout. The rebuild targets Windows 10 and later, so only the NT6+
// walker is built (B-L5). The pre-Vista layout stays documented in the note.
// The walker reads the live process heap structures directly rather than calling
// Heap32First/Heap32Next, because those return only the busy blocks and the tool
// wants the exact header addresses and the encoded sizes.
//
// Every x64 heap block has a 16-byte _HEAP_ENTRY header. On NT6+ the first eight
// bytes are unused and the Size word and Flags byte sit at entry offsets 8 and 10,
// XOR-encoded with the heap's Encoding key. The size is counted in 16-byte units.
//
// The original reads each 16-byte entry with its own ReadProcessMemory and, when a
// read returns nothing, steps 4 KiB and tries again. Entries are 16-byte aligned,
// so an entry never crosses a page and is readable exactly when its page is. The
// rebuild reads each readable range in 64 KiB windows and parses the entries from
// the window, and takes all the 4 KiB steps over an unreadable range in one move.
// Both list the same blocks (N-H1). The walk also stops when it leaves the
// segment's own reservation, when an address would wrap, and at kMaxHeapBlocks.
#include "HeapEnumerator.h"
#include <tlhelp32.h>
#include <algorithm>
#include <cstring>

namespace
{
    constexpr DWORD kNtHeapSignature = 0xFFEEFFEE; // _HEAP / _HEAP_SEGMENT signature
    constexpr int kMaxSegments = 64;
    constexpr uint64_t kPage = 0x1000;             // the original's step after a failed read
    constexpr SIZE_T kWindow = 64 * 1024;
    constexpr uint64_t kStopCheckEvery = 4096;     // entries between stop-token checks
    constexpr SIZE_T kSegmentHeader = 0x1B0;

    // Read a typed field out of a local buffer at a byte offset.
    template <class T> T at(const BYTE* p, size_t off)
    {
        T v;
        memcpy(&v, p + off, sizeof(T));
        return v;
    }

    bool PassesFilter(const HeapBlock& b, const HeapScanOptions& opt)
    {
        if ((b.flags & 1) == 0) // only busy (allocated) blocks
        {
            return false;
        }
        uint32_t data = b.blockSize(); // size shown to the user, header removed
        if (opt.useFromSize && data < opt.fromSize)
        {
            return false;
        }
        if (opt.useToSize && data > opt.toSize)
        {
            return false;
        }
        return true;
    }

    bool Readable(const MEMORY_BASIC_INFORMATION& m)
    {
        return m.State == MEM_COMMIT && m.Protect != 0 && (m.Protect & (PAGE_NOACCESS | PAGE_GUARD)) == 0;
    }

    // Reads entries the way the original does, through a window.
    class EntryReader
    {
    public:
        EntryReader(HANDLE proc, HeapScanStats* stats) : m_proc(proc), m_stats(stats), m_win(kWindow) {}

        // One ReadProcessMemory. Like the original, a read counts when any byte
        // came back, whatever the call returned.
        SIZE_T ReadRaw(uint64_t a, void* out, SIZE_T n)
        {
            if (m_stats)
            {
                ++m_stats->reads;
            }
            // The call's result is not used: a partial copy fails the call and
            // still reports the bytes it moved, which the original counts.
            SIZE_T got = 0;
            LARGE_INTEGER t0{};
            LARGE_INTEGER t1{};
            if (m_stats)
            {
                ::QueryPerformanceCounter(&t0);
            }
            static_cast<void>(::ReadProcessMemory(m_proc, reinterpret_cast<LPCVOID>(a), out, n, &got));
            if (m_stats)
            {
                ::QueryPerformanceCounter(&t1);
                m_stats->readTicks += static_cast<uint64_t>(t1.QuadPart - t0.QuadPart);
            }
            return got;
        }

        void BeginSegment(uint64_t segPtr)
        {
            m_winLen = 0;
            m_regBase = 0;
            m_regEnd = 0;
            m_segAlloc = 0;
            m_haveMap = false;
            MEMORY_BASIC_INFORMATION m{};
            if (::VirtualQueryEx(m_proc, reinterpret_cast<LPCVOID>(segPtr), &m, sizeof(m)) == sizeof(m))
            {
                m_segAlloc = reinterpret_cast<uint64_t>(m.AllocationBase);
                m_haveMap = true;
            }
        }

        enum class Result
        {
            Read,     // ent holds the 16 bytes
            Skip,     // unreadable, continue at next
            Leave     // outside the segment's reservation, the segment ends here
        };

        Result Entry(uint64_t a, BYTE (&ent)[16], uint64_t& next)
        {
            if (a >= m_winBase && a - m_winBase + 16 <= m_winLen)
            {
                memcpy(ent, m_win.data() + (a - m_winBase), 16);
                return Result::Read;
            }
            if (a < m_regBase || a >= m_regEnd)
            {
                // Classify the region holding a once. VirtualQueryEx walks the page
                // tables up to the region's end, so one call per window would make
                // the walk quadratic in the size of a large committed range.
                MEMORY_BASIC_INFORMATION m{};
                if (m_stats)
                {
                    ++m_stats->queries;
                }
                if (!m_haveMap || ::VirtualQueryEx(m_proc, reinterpret_cast<LPCVOID>(a), &m, sizeof(m)) != sizeof(m))
                {
                    return Direct(a, ent, next); // no memory map: the original's own read
                }
                if (m.State == MEM_FREE || reinterpret_cast<uint64_t>(m.AllocationBase) != m_segAlloc)
                {
                    return Result::Leave;
                }
                m_regBase = reinterpret_cast<uint64_t>(m.BaseAddress);
                m_regEnd = m_regBase + m.RegionSize;
                m_regReadable = Readable(m);
            }
            const uint64_t regionEnd = m_regEnd;
            if (m_regReadable && regionEnd > a)
            {
                const SIZE_T want = static_cast<SIZE_T>(std::min<uint64_t>(kWindow, regionEnd - a));
                const SIZE_T got = ReadRaw(a, m_win.data(), want);
                if (got >= 16)
                {
                    m_winBase = a;
                    m_winLen = got;
                    memcpy(ent, m_win.data(), 16);
                    return Result::Read;
                }
                return Direct(a, ent, next);
            }
            // The original would fail here, step 4 KiB, and repeat until it lands
            // past the range. One read confirms it fails, then all the steps at once.
            memset(ent, 0, sizeof(ent));
            if (ReadRaw(a, ent, sizeof(ent)) != 0)
            {
                return Result::Read;
            }
            const uint64_t steps = regionEnd > a ? (regionEnd - a + kPage - 1) / kPage : 1;
            next = a + steps * kPage;
            return Result::Skip;
        }

    private:
        Result Direct(uint64_t a, BYTE (&ent)[16], uint64_t& next)
        {
            memset(ent, 0, sizeof(ent));
            if (ReadRaw(a, ent, sizeof(ent)) != 0)
            {
                return Result::Read;
            }
            next = a + kPage;
            return Result::Skip;
        }

        HANDLE m_proc;
        HeapScanStats* m_stats;
        std::vector<BYTE> m_win;
        uint64_t m_winBase = 0;
        SIZE_T m_winLen = 0;
        uint64_t m_regBase = 0;   // the region last classified
        uint64_t m_regEnd = 0;
        bool m_regReadable = false;
        uint64_t m_segAlloc = 0;
        bool m_haveMap = false;
    };

    // Vista and later. segPtr starts at the heap base, which is also the first
    // _HEAP_SEGMENT, and the segment list is followed through the link at +0x18.
    // Returns false when the scan has to stop (stop requested or the block cap).
    bool WalkNT6(HANDLE proc, uint64_t heapBase, const HeapScanOptions& opt, std::vector<HeapBlock>& out,
                 const std::stop_token& stop, HeapScanStats* stats)
    {
        EntryReader reader(proc, stats);
        uint64_t segPtr = heapBase;
        for (int seg = 0; seg < kMaxSegments; ++seg)
        {
            BYTE buf[kSegmentHeader] = {};
            if (reader.ReadRaw(segPtr, buf, sizeof(buf)) == 0)
            {
                break;
            }
            reader.BeginSegment(segPtr);

            if (at<DWORD>(buf, 0x10) == kNtHeapSignature)
            {
                uint64_t entry = at<uint64_t>(buf, 0x40);     // FirstEntry
                uint64_t lastValid = at<uint64_t>(buf, 0x48); // LastValidEntry
                uint16_t encSize = at<uint16_t>(buf, 0x88);   // Encoding.Size key
                BYTE encFlags = buf[0x8A];                    // Encoding.Flags key

                uint64_t walked = 0;
                while (entry < lastValid)
                {
                    if (++walked % kStopCheckEvery == 0 && stop.stop_requested())
                    {
                        return false;
                    }
                    if (stats)
                    {
                        ++stats->entries;
                    }
                    BYTE ent[0x10] = {};
                    uint64_t next = entry;
                    const EntryReader::Result r = reader.Entry(entry, ent, next);
                    if (r == EntryReader::Result::Leave)
                    {
                        break;
                    }
                    if (r == EntryReader::Result::Skip)
                    {
                        if (next <= entry)
                        {
                            break; // would wrap
                        }
                        entry = next;
                        continue;
                    }
                    uint16_t sizeWord = at<uint16_t>(ent, 8);
                    uint32_t blockSize = 16u * static_cast<uint16_t>(sizeWord ^ encSize);
                    if (blockSize == 0)
                    {
                        break;
                    }
                    HeapBlock b;
                    b.heap = heapBase;
                    b.header = entry;
                    b.rawSize = blockSize;
                    b.flags = static_cast<BYTE>(ent[0x0A] ^ encFlags);
                    b.segIndex = seg;
                    if (b.rawSize >= kHeapEntrySize && PassesFilter(b, opt))
                    {
                        if (out.size() >= kMaxHeapBlocks)
                        {
                            return false;
                        }
                        out.push_back(std::move(b));
                    }
                    if (entry + blockSize < entry)
                    {
                        break; // would wrap
                    }
                    entry += blockSize;
                }
            }

            uint64_t flink = at<uint64_t>(buf, 0x18); // next segment list link
            if ((flink & 0xFFF) == 0x10)
            {
                segPtr = flink - 0x10;
            }
            else
            {
                break;
            }
            if (stop.stop_requested())
            {
                return false;
            }
        }
        return true;
    }

    // PROCESS_VM_READ with the query right VirtualQueryEx needs, then the limited
    // query right, then the original's PROCESS_ALL_ACCESS as the last resort.
    HANDLE OpenForRead(DWORD pid)
    {
        for (DWORD access : {static_cast<DWORD>(PROCESS_VM_READ | PROCESS_QUERY_INFORMATION),
                             static_cast<DWORD>(PROCESS_VM_READ | PROCESS_QUERY_LIMITED_INFORMATION),
                             static_cast<DWORD>(PROCESS_ALL_ACCESS)})
        {
            if (HANDLE h = ::OpenProcess(access, FALSE, pid))
            {
                return h;
            }
        }
        return nullptr;
    }
} // namespace

rews::ScanResult<HeapBlock> EnumerateHeapBlocks(DWORD pid, const HeapScanOptions& opt, std::stop_token stop,
                                                HeapScanStats* stats)
{
    rews::ScanResult<HeapBlock> result;

    const rews::UniqueHandle proc(OpenForRead(pid));
    if (!proc)
    {
        result.FailWin32(::GetLastError(), L"OpenProcess");
        return result;
    }

    const rews::UniqueHandle snap(CreateToolhelp32Snapshot(TH32CS_SNAPHEAPLIST, pid));
    if (!snap)
    {
        result.FailWin32(::GetLastError(), L"CreateToolhelp32Snapshot");
        return result;
    }
    HEAPLIST32 hl{sizeof(hl)};
    if (Heap32ListFirst(snap.get(), &hl))
    {
        do
        {
            if (!WalkNT6(proc.get(), hl.th32HeapID, opt, result.items, stop, stats))
            {
                break;
            }
        } while (Heap32ListNext(snap.get(), &hl));
    }
    return result;
}

bool ProcessMemory::Open(DWORD pid)
{
    m_proc.reset(OpenForRead(pid));
    return static_cast<bool>(m_proc);
}

SIZE_T ProcessMemory::Read(uint64_t address, void* buffer, SIZE_T nSize) const
{
    if (!m_proc)
    {
        return 0;
    }
    // As above, the bytes moved count even when the call reports a partial copy.
    SIZE_T got = 0;
    static_cast<void>(::ReadProcessMemory(m_proc.get(), reinterpret_cast<LPCVOID>(address), buffer, nSize, &got));
    return got;
}
