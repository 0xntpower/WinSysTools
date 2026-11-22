# Fails when the git index holds anything the sensitive-data guardrails in
# CLAUDE.md forbid. It scans the whole index (under a second here), so the
# pre-commit hook, the pre-push hook and CI all run the same check.
#
#   forbidden types   exports, captures, dumps, screenshots, mail, binaries
#   binary content    anything git sees as binary except .ico .bmp .cur .rc
#   product keys      5x5 key shapes not listed by SHA-256 in allowed-keys.sha256
#   DPAPI and RDP     the DPAPI blob header (hex and Base64) and mstsc password lines
#   user paths        absolute paths under a drive's Users folder, which name the account
#
# Findings print the file and line only, never the matched text.
# tests/fixtures/ is exempt. Fixtures are synthetic by rule, review them by hand.
$ErrorActionPreference = 'Stop'
Set-Location (git rev-parse --show-toplevel)
$bad = [System.Collections.Generic.List[string]]::new()
$fixtures = '^tests/fixtures/'
$exclude = @('--', '.', ':!tests/fixtures')

foreach ($p in git ls-files) {
    if ($p -match $fixtures -or $p -eq '.claude/settings.json') { continue }
    if ($p -match '\.(csv|tsv|html?|xml|json|ssp|pcap|pcapng|cap|etl|evtx|dmp|mdmp|pst|ost|msg|eml|rdp|reg|cfg|png|jpg|exe|dll|sys|bin|pdb|obj|lib)$') {
        $bad.Add("forbidden type: $p")
    }
}
foreach ($l in git ls-files --eol) {
    $info, $p = $l -split "`t", 2
    if ($info -match '^i/-text' -and $p -notmatch '\.(ico|bmp|cur|rc)$' -and $p -notmatch $fixtures) { $bad.Add("binary content: $p") }
}

# Product keys. allowed-keys.sha256 holds one SHA-256 per line, then a note.
$allowFile = Join-Path $PSScriptRoot 'allowed-keys.sha256'
$allowed = @(Get-Content $allowFile -ErrorAction SilentlyContinue | Where-Object { $_ -match '^[0-9A-Fa-f]{64}\b' } | ForEach-Object { $_.Substring(0, 64).ToUpperInvariant() })
foreach ($hit in git grep --cached -n -o -E '[A-Z0-9]{5}(-[A-Z0-9]{5}){4}' @exclude) {
    $f, $ln, $k = $hit -split ':', 3
    $h = (Get-FileHash -Algorithm SHA256 -InputStream ([IO.MemoryStream]::new([Text.Encoding]::ASCII.GetBytes($k)))).Hash
    if ($allowed -notcontains $h) { $bad.Add("product key not on the allowlist: ${f}:$ln") }
}

# DPAPI blob header as hex and as Base64, and the mstsc password line. The
# patterns are split so this file does not match itself.
$blob = ('01000000' + 'd08c9ddf0115d1118c7a00c04fc297eb') + '|' + ('AQAAANCMnd8B' + 'FdERjHoAwE/Cl\+s') + '|' + ('password ' + '51:b:[0-9a-f]{32}')
foreach ($hit in git grep --cached -n -i -E $blob @exclude) {
    $f, $ln, $null = $hit -split ':', 3
    $bad.Add("DPAPI or RDP password blob: ${f}:$ln")
}

# Absolute user-profile paths.
foreach ($hit in git grep --cached -n -i -E '[a-z]:[\\/]users[\\/]' @exclude) {
    $f, $ln, $null = $hit -split ':', 3
    $bad.Add("user profile path: ${f}:$ln")
}

if ($bad.Count) {
    $bad | Sort-Object -Unique | ForEach-Object { Write-Host "BLOCKED $_" }
    Write-Host "check-sensitive: $($bad.Count) findings"
    exit 1
}
Write-Host 'check-sensitive: clean'
exit 0 # the last git grep that found nothing left LASTEXITCODE at 1
