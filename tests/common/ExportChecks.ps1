# ExportChecks.ps1 -- strict checks for export files a tool binary wrote (T-H5).
# Dot-source it. Each function returns $null when the file passes, or a short
# reason when it fails. The C++ twin for tests that call WriteReport directly is
# ExportChecks.h.
#
#   Test-XmlStrict    .NET XmlReader with DTD processing prohibited and no resolver
#   Test-JsonStrict   System.Text.Json. ConvertFrom-Json is not used because it
#                     accepts raw control characters, single quotes, trailing
#                     commas and even a truncated array, which hides S-L21.
#   Test-CsvFormula   any cell that starts with = + - or @ (S-L9, once opted in)
#   Test-RawMarkup    the "<x-inj" sentinel unescaped. -Ansi reads the bytes as
#                     cp1252, the ANSI case, so a best-fit fullwidth "<" shows.

function Test-XmlStrict([string]$Path) {
    $settings = [Xml.XmlReaderSettings]::new()
    $settings.DtdProcessing = [Xml.DtdProcessing]::Prohibit
    $settings.XmlResolver = $null
    $reader = $null
    try {
        $reader = [Xml.XmlReader]::Create($Path, $settings)
        while ($reader.Read()) { }
        return $null
    }
    catch { return "XML: $($_.Exception.InnerException.Message ?? $_.Exception.Message)" }
    finally { if ($reader) { $reader.Dispose() } }
}

function Test-JsonStrict([string]$Path) {
    try {
        $bytes = [ReadOnlyMemory[byte]]::new([IO.File]::ReadAllBytes($Path))
        $doc = [Text.Json.JsonDocument]::Parse($bytes, [Text.Json.JsonDocumentOptions]::new())
        $doc.Dispose()
        return $null
    }
    catch { return "JSON: $($_.Exception.InnerException.Message ?? $_.Exception.Message)" }
}

function Test-CsvFormula([string]$Path, [char]$Separator = ',') {
    $text = [IO.File]::ReadAllText($Path)
    $hits = [Collections.Generic.List[string]]::new()
    $cell = [Text.StringBuilder]::new()
    $quoted = $false
    $fieldStart = $true
    $flush = {
        if ($cell.Length -and '=+-@'.Contains($cell[0])) { $hits.Add($cell.ToString()) }
        [void]$cell.Clear()
    }
    for ($i = 0; $i -lt $text.Length; $i++) {
        $c = $text[$i]
        if ($quoted) {
            if ($c -ne '"') { [void]$cell.Append($c) }
            elseif ($i + 1 -lt $text.Length -and $text[$i + 1] -eq '"') { [void]$cell.Append('"'); $i++ }
            else { $quoted = $false }
            continue
        }
        if ($c -eq '"' -and $fieldStart) { $quoted = $true; $fieldStart = $false; continue }
        if ($c -eq $Separator -or $c -eq "`n") { & $flush; $fieldStart = $true; continue }
        if ($c -eq "`r" -and $i + 1 -lt $text.Length -and $text[$i + 1] -eq "`n") { continue }
        [void]$cell.Append($c)
        $fieldStart = $false
    }
    & $flush
    if ($hits.Count) { return "CSV: $($hits.Count) formula cells, first [$($hits[0])]" }
    return $null
}

function Test-RawMarkup([string]$Path, [switch]$Ansi, [string]$Sentinel = '<x-inj') {
    $bytes = [IO.File]::ReadAllBytes($Path)
    $text = if ($Ansi) { [Text.Encoding]::GetEncoding(1252).GetString($bytes) } else { [Text.Encoding]::UTF8.GetString($bytes) }
    if ($text.Contains($Sentinel)) { return "raw markup: $Sentinel found" }
    return $null
}

# Runs the named checks over one file: XmlStrict, JsonStrict, CsvFormula,
# RawMarkup, RawMarkupAnsi. Returns the failure reasons.
function Invoke-ExportChecks([string]$Path, [string[]]$Checks) {
    foreach ($c in $Checks) {
        $r = switch ($c) {
            'XmlStrict' { Test-XmlStrict $Path }
            'JsonStrict' { Test-JsonStrict $Path }
            'CsvFormula' { Test-CsvFormula $Path }
            'RawMarkup' { Test-RawMarkup $Path }
            'RawMarkupAnsi' { Test-RawMarkup $Path -Ansi }
            default { "unknown check $c" }
        }
        if ($r) { $r }
    }
}
