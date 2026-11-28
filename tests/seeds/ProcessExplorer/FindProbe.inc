#include <windows.h>
#include <tlhelp32.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <string>
#include <vector>
#include "ProcessExplorer/Modules.h"
#include "ProcessExplorer/Handles.h"
static std::vector<pe::ProcRow> Procs()
{
    std::vector<pe::ProcRow> v;
    HANDLE s = ::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W e{}; e.dwSize = sizeof(e);
    if (::Process32FirstW(s, &e)) do { pe::ProcRow r; r.pid = e.th32ProcessID; r.name = e.szExeFile; v.push_back(r); } while (::Process32NextW(s, &e));
    ::CloseHandle(s);
    return v;
}
static std::wstring Lower(std::wstring s) { std::transform(s.begin(), s.end(), s.begin(), towlower); return s; }
