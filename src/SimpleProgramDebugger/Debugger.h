// Debugger.h -- the lightweight debug engine. It launches or attaches to a
// target, runs a WaitForDebugEvent loop on a worker thread, formats every debug
// event into a DbgRow, and queues it in the window's PostBatch, which wakes the
// window with WM_SPD_EVENT once per batch. Status changes (start, end, error)
// are posted with WM_SPD_STATUS. The original posts once per event, the batch
// keeps a flood of events from filling the message queue (N-M7).
#pragma once
#include <windows.h>
#include <string>
#include <thread>
#include <atomic>
#include <stop_token>
#include "DebugEvent.h"
#include "../common/WorkerPost.h"

enum class SpdStatus { SPD_ERROR = 1, SPD_STARTED = 2, SPD_ENDED = 3 };

struct LaunchSpec
{
    bool         attach = false;   // true -> attach to pid, false -> launch path
    DWORD        pid = 0;
    std::wstring path;
    std::wstring params;
    std::wstring startFolder;
};

// The command line and application name CreateProcessW gets for a launch. The
// image path is always quoted, so a path with spaces is never split. A path
// that names a folder is also passed as lpApplicationName, so no other image
// is searched for. A bare name (notepad.exe) is left to the normal search, as
// in the original. Exposed for the tests.
struct LaunchCommand
{
    std::wstring application;      // empty for a bare name
    std::wstring commandLine;
};
[[nodiscard]] LaunchCommand BuildLaunchCommand(const std::wstring& path, const std::wstring& params);

class Debugger
{
public:
    ~Debugger() { stop(); }

    // Begin a session. Rows go to rows, which wakes notify with WM_SPD_EVENT.
    // notify also receives WM_SPD_STATUS.
    void start(const LaunchSpec& spec, HWND notify, rews::PostBatch<DbgRow>* rows);
    // Request detach and wait for the worker to finish.
    void stop();
    bool active() const { return m_active.load(); }
    DWORD pid() const { return m_pid.load(); }

private:
    void run(std::stop_token stop, LaunchSpec spec);

    std::atomic<bool> m_active{ false };
    std::atomic<DWORD> m_pid{ 0 };
    HWND              m_notify = nullptr;
    rews::PostBatch<DbgRow>* m_rows = nullptr;
    std::jthread      m_thread;    // last, so it is stopped and joined first
};
