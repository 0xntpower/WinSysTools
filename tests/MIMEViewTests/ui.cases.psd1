# MIMEView frame checks for tests\gui\ui-loop.ps1 (format in its header).
# The original is x86 only, so both rebuild platforms are measured against it.
# Its class brush is COLOR_BTNFACE and its flat toolbar is transparent, so the
# empty toolbar area reads 240,240,240 on both sides (F0c-2, 2026-11-22).
@{
    Cases = @(
        @{ Name = 'mimeview-toolbar'; Tool = 'MIMEView'; Orig = 'mimeview\MIMEView.exe'
            Configs = @('Release|Win32', 'Release|x64'); ToolbarRgb = @(240, 240, 240); CompareXY = $true
            ConfigKeys = @('HKCU:\Software\NirSoft\MIMEView', 'HKCU:\Software\0xntpower\MIMEView') }
    )
}
