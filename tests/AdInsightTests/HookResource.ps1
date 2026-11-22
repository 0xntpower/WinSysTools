# HookResource.ps1 -- Get-HookResource <exe> returns the bytes of the BINRES
# resource 1170 (the embedded hook DLL) of an AdInsight build, read with the exe
# mapped as a data file, so none of its code runs.
if (-not ('Rews.HookRes' -as [type])) {
    Add-Type -Namespace Rews -Name HookRes -MemberDefinition @'
[DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
public static extern IntPtr LoadLibraryExW(string path, IntPtr file, uint flags);
[DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
public static extern IntPtr FindResourceW(IntPtr module, IntPtr name, string type);
[DllImport("kernel32.dll", SetLastError = true)]
public static extern uint SizeofResource(IntPtr module, IntPtr res);
[DllImport("kernel32.dll", SetLastError = true)]
public static extern IntPtr LoadResource(IntPtr module, IntPtr res);
[DllImport("kernel32.dll")]
public static extern IntPtr LockResource(IntPtr data);
[DllImport("kernel32.dll")]
public static extern bool FreeLibrary(IntPtr module);
'@
}

function Get-HookResource([string]$Exe) {
    $asData = 0x00000002 -bor 0x00000020 # LOAD_LIBRARY_AS_DATAFILE, LOAD_LIBRARY_AS_IMAGE_RESOURCE
    $m = [Rews.HookRes]::LoadLibraryExW($Exe, [IntPtr]::Zero, $asData)
    if ($m -eq [IntPtr]::Zero) { throw "cannot map $Exe" }
    try {
        $r = [Rews.HookRes]::FindResourceW($m, [IntPtr]1170, 'BINRES')
        if ($r -eq [IntPtr]::Zero) { throw "no BINRES 1170 in $Exe" }
        $size = [Rews.HookRes]::SizeofResource($m, $r)
        $p = [Rews.HookRes]::LockResource([Rews.HookRes]::LoadResource($m, $r))
        $bytes = [byte[]]::new($size)
        [Runtime.InteropServices.Marshal]::Copy($p, $bytes, 0, $size)
        return , $bytes
    }
    finally { [void][Rews.HookRes]::FreeLibrary($m) }
}
