# Strings end to end on invented files.
#
#   - -s does not descend into a junction (S-L31): a tree holding a junction out
#     of itself and one back to its root prints each real file once
#   - a 5 GiB sparse file prints offsets past 2 GiB and 4 GiB as the original's
#     32-bit values, byte for byte with the original when REWS_TARGETS is set
#   - a negative -b scans the whole file, as the original does (S-L30)
param([string]$Root = (Join-Path $env:TEMP 'rews-tests'), [switch]$Elevated)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '..\common\TestKit.ps1')

$repo = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$b = Invoke-RewsBuild -Project (Join-Path $repo 'src\Strings\Strings.vcxproj') -Configuration Release -Platform x64 -Root $Root
if (-not $b.Ok) { Write-Host "FAIL Strings build: $($b.First)"; exit 1 }
$exe = Join-Path $b.OutDir 'Strings.exe'
$orig = if ($env:REWS_TARGETS) { Join-Path $env:REWS_TARGETS 'sysinternals\strings64.exe' } else { '' }
$haveOrig = $orig -and (Test-Path $orig)

Add-Type -TypeDefinition @'
using System;
using System.IO;
using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;
public static class RewsSparse {
    [DllImport("kernel32.dll", SetLastError = true)]
    static extern bool DeviceIoControl(SafeFileHandle h, uint code, IntPtr i, uint n, IntPtr o, uint m, out uint r, IntPtr ov);
    public static void Make(string path, long size, long[] offsets, string[] texts) {
        using (var fs = new FileStream(path, FileMode.Create, FileAccess.ReadWrite)) {
            uint r;
            if (!DeviceIoControl(fs.SafeFileHandle, 0x000900C4, IntPtr.Zero, 0, IntPtr.Zero, 0, out r, IntPtr.Zero))
                throw new IOException("FSCTL_SET_SPARSE failed " + Marshal.GetLastWin32Error());
            fs.SetLength(size);
            for (int k = 0; k < offsets.Length; k++) {
                fs.Position = offsets[k];
                byte[] b = System.Text.Encoding.ASCII.GetBytes(texts[k]);
                fs.Write(b, 0, b.Length);
            }
        }
    }
}
'@ -ErrorAction SilentlyContinue

$work = Join-Path $Root "work\StringsTests-$PID"
Remove-Item $work -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force (Join-Path $work 'tree\a\b'), (Join-Path $work 'outside') | Out-Null
[IO.File]::WriteAllText((Join-Path $work 'tree\top.txt'), "top-level-string`0")
[IO.File]::WriteAllText((Join-Path $work 'tree\a\mid.txt'), "middle-string`0")
[IO.File]::WriteAllText((Join-Path $work 'tree\a\b\deep.txt'), "deep-string`0")
[IO.File]::WriteAllText((Join-Path $work 'outside\other.txt'), "outside-tree-string`0")
New-Item -ItemType Junction -Path (Join-Path $work 'tree\a\out') -Target (Join-Path $work 'outside') | Out-Null
New-Item -ItemType Junction -Path (Join-Path $work 'tree\a\b\loop') -Target (Join-Path $work 'tree') | Out-Null
$sparse = Join-Path $work 'sparse5g.bin'
[RewsSparse]::Make($sparse, 5368709120L, @(1000L, 2147483000L, 3000000000L, 4294967000L, 4500000000L, 5368709000L),
    @('early-string', ('straddles-2GiB-' + 'x' * 900), 'around-3e9', ('straddles-4GiB-' + 'y' * 400), 'after-4GiB', 'near-end'))

$failed = 0
function Verdict([bool]$ok, [string]$what) {
    if ($ok) { Write-Host "PASS $what" } else { Write-Host "FAIL $what"; $script:failed++ }
}
function Bytes([string]$file) { [IO.File]::ReadAllText($file, [Text.Encoding]::Latin1) }

# Junctions are not followed.
$out = Join-Path $work 'tree.out'
$r = Invoke-Quiet -Exe $exe -Arguments @('-nobanner', '-accepteula', '-s', (Join-Path $work 'tree')) -StdOutFile $out -Timeout 120
$lines = @((Bytes $out) -split "`r`n" | Where-Object { $_ })
$expected = @('tree\top.txt: top-level-string', 'tree\a\mid.txt: middle-string', 'tree\a\b\deep.txt: deep-string') | ForEach-Object { (Join-Path $work '') + $_ }
Verdict ($r.Exit -eq 0 -and ($lines -join '|') -eq ($expected -join '|')) 'Strings -s skips junctions and prints each file once'

# Offsets past 2 GiB and 4 GiB in the original's 32-bit form.
$mine = Join-Path $work 'sparse.rebuild.out'
$r = Invoke-Quiet -Exe $exe -Arguments @('-nobanner', '-accepteula', '-o', '-n', '6', $sparse) -StdOutFile $mine -Timeout 300
$text = Bytes $mine
Verdict ($r.Exit -eq 0 -and $text.Contains('3000000000:around-3e9') -and $text.Contains('205032704:after-4GiB') -and $text.Contains('4294967000:straddles-4GiB-')) 'Strings prints 32-bit offsets on a 5 GiB file'
if ($haveOrig) {
    $theirs = Join-Path $work 'sparse.original.out'
    $o = Invoke-Quiet -Exe $orig -Arguments @('-nobanner', '-accepteula', '-o', '-n', '6', $sparse) -StdOutFile $theirs -Timeout 300
    Verdict ($o.Exit -eq $r.Exit -and (Get-FileHash $mine).Hash -eq (Get-FileHash $theirs).Hash) 'Strings 5 GiB sparse file matches the original'
}

# A negative -b scans everything, like the original.
$top = Join-Path $work 'tree\top.txt'
$r = Invoke-Quiet -Exe $exe -Arguments @('-nobanner', '-accepteula', '-b', '-5', $top) -Timeout 60
Verdict ($r.Exit -eq 0 -and $r.StdOut.Trim() -eq 'top-level-string') 'Strings -b -5 scans the whole file'
if ($haveOrig) {
    $o = Invoke-Quiet -Exe $orig -Arguments @('-nobanner', '-accepteula', '-b', '-5', $top) -Timeout 60
    Verdict ($o.StdOut -eq $r.StdOut -and $o.Exit -eq $r.Exit) 'Strings -b -5 matches the original'
}

Remove-Item $work -Recurse -Force -ErrorAction SilentlyContinue
if ($failed) { exit 1 }
exit 0
