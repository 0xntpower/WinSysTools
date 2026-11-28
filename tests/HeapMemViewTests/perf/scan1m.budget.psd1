@{ Budgets = @{
    'HeapMemView.Scan1M.ReadsPerEntry' = @{ Max = 0.01; Unit = 'reads'; Recorded = '2026-11-22 dev box, 2,093 reads for 1,000,221 entries (0.0021), the original algorithm makes one per entry' }
    'HeapMemView.Scan1M.Seconds' = @{ Max = 1.5; Unit = 's'; Recorded = '2026-11-22 dev box under load, 0.22 s against 2.2 s for the original algorithm on the same helper' }
    'HeapMemView.CorruptLastValidEntry.Seconds' = @{ Max = 5.0; Unit = 's'; Recorded = '2026-11-22, 0.003 s, the walk stops at the end of the segment reservation' }
} }
