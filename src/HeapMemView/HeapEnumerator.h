// HeapEnumerator.h -- walks the heap blocks of a target process.
// The heap structures of the target are untrusted: FirstEntry, LastValidEntry,
// the segment links and every entry size are checked against the memory map of
// the target before they are followed (N-H1).
#pragma once
#include <windows.h>
#include <cstdint>
#include <stop_token>
#include <vector>
#include "HeapBlock.h"
#include "../common/ScanResult.h"
#include "../common/UniqueHandle.h"

struct HeapScanOptions
{
    bool useFromSize = true; // Filter.UseFromSize, default on
    uint32_t fromSize = 80;  // Filter.FromSize, default 80 bytes
    bool useToSize = false;  // Filter.UseToSize, default off
    uint32_t toSize = 10000; // Filter.ToSize, default 10000
};

// Counts for the perf probe (T-H6): ReadProcessMemory calls and entries walked.
struct HeapScanStats
{
    uint64_t reads = 0;
    uint64_t entries = 0;
    uint64_t readTicks = 0; // QueryPerformanceCounter ticks spent in ReadProcessMemory
    uint64_t queries = 0;   // VirtualQueryEx calls
};

// The scan never keeps more blocks than this. ponytail: a fixed cap, a real
// process holds far fewer busy blocks over the size filter, raise it if one does.
inline constexpr size_t kMaxHeapBlocks = size_t{1} << 22;

// Enumerate every busy heap block of the process that passes the size filter.
// Mirrors the original scan: TH32CS_SNAPHEAPLIST + Heap32ListFirst/Next for the
// heap list, then a direct structure walk per heap. The walk reads committed
// memory in 64 KiB windows and steps over unreadable ranges in one move, which
// lists the same blocks as the original's one ReadProcessMemory per entry. The
// error is set when the process or its heap list cannot be opened.
[[nodiscard]] rews::ScanResult<HeapBlock> EnumerateHeapBlocks(DWORD pid, const HeapScanOptions& opt,
                                                              std::stop_token stop = {}, HeapScanStats* stats = nullptr);

// A read handle to one process, kept open while that process is shown, for the
// Data Preview column, the lower pane and Export Memory Data (N-M6).
class ProcessMemory
{
public:
    // Opens pid for reading. False when it cannot be opened.
    bool Open(DWORD pid);
    void Close() { m_proc.reset(); }
    // Bytes actually read at address, 0 when nothing could be read.
    [[nodiscard]] SIZE_T Read(uint64_t address, void* buffer, SIZE_T nSize) const;

private:
    rews::UniqueHandle m_proc;
};
