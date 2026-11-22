// Runs LiveKd's DiscoverDebugger from the current directory and prints what it picks.
// Built twice: against the old Debugger.h and against the new one.
// Seed for LiveKdTests (G8, T-H3 for S-H1). The probe that validated f158a8f:
// run it from a folder holding a marker kd.exe and check the picked path is under
// the Windows Kits root. Not built by run-tests. The full case (start folder and
// C:\debuggers, elevated) belongs in the WinLab VM.
#include "LiveKd/Debugger.h"
#include <cstdio>

int main()
{
    std::string full;
    const bool found = livekd::DiscoverDebugger("kd.exe", full);
    char cwd[MAX_PATH] = {};
    GetCurrentDirectoryA(MAX_PATH, cwd);
    std::printf("found=%d picked=%s cwd-after=%s\n", found, full.c_str(), cwd);
    return 0;
}
