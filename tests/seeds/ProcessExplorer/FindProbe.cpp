// Seed for ProcessExplorerTests (G1, T-H6 and T-M12). The A/B harness that timed
// the Find fix in 98aadf4 (one handle snapshot per search). Usage:
// FindProbe.exe <needle> <out.txt>. Not built by run-tests. The permanent test is
// the snapshot-count seam described in 3A T-H6.
#include "FindProbe.inc"
#include <unordered_map>
int wmain(int, wchar_t** argv)
{
    std::wstring want = Lower(argv[1]);
    auto m_procs = Procs();
    FILE* f = _wfopen(argv[2], L"w, ccs=UTF-8");
    auto t0 = std::chrono::steady_clock::now();
    size_t hits = 0;
    // mirrors CFindHandleDlg::OnSearch after the change
    std::unordered_map<DWORD, size_t> slot;
    for (size_t i = 0; i < m_procs.size(); ++i) slot.emplace(m_procs[i].pid, i);
    std::vector<std::vector<pe::HandleRow>> handleHits(m_procs.size());
    pe::ForEachHandle([&slot](DWORD pid) { return slot.count(pid) != 0; },
        [&](DWORD pid, const ntx::SystemHandleTableEntryInfoEx& e, HANDLE dup) {
            if (!dup) return;
            pe::HandleRow h; h.type = pe::QueryHandleType(dup); h.name = pe::QueryHandleNameSafe(dup, e.GrantedAccess, h.type);
            if (h.name.empty()) return;
            if (Lower(h.name).find(want) != std::wstring::npos) handleHits[slot.at(pid)].push_back(std::move(h));
        });
    for (size_t i = 0; i < m_procs.size(); ++i)
    {
        const pe::ProcRow& p = m_procs[i];
        for (const pe::ModuleRow& m : pe::EnumModules(p.pid, false))
            if (Lower(m.path).find(want) != std::wstring::npos) { fwprintf(f, L"%u\tDLL\t%s\n", p.pid, m.path.c_str()); ++hits; }
        for (const pe::HandleRow& h : handleHits[i]) { fwprintf(f, L"%u\t%s\t%s\n", p.pid, h.type.c_str(), h.name.c_str()); ++hits; }
    }
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    fclose(f);
    wprintf(L"new procs=%zu hits=%zu ms=%lld\n", m_procs.size(), hits, ms);
}
