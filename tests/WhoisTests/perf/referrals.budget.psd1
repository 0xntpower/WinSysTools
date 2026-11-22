@{ Budgets = @{
    'Whois.LoopSeconds'      = @{ Max = 5; Unit = 's'; Recorded = '2026-11-22 dev box, 0.3 s. The original never exits (4,311 queries in 12 s)' }
    'Whois.SingleOutSeconds' = @{ Max = 5; Unit = 's'; Recorded = '2026-11-22 dev box, 0.3 s for the nine queries. The original never exits' }
    'Whois.StallSeconds'     = @{ Max = 20; Unit = 's'; Recorded = '2026-11-22 dev box, 15.2 s, one 15 s receive timeout. The original waits forever' }
} }
