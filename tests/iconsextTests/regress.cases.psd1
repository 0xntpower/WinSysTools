# iconsext /save, original against rebuild, one saved file per case.
# The whole-folder comparison (every icon and cursor of shell32 and comctl32)
# is in integration.ps1. Both sides are x86 and read SysWOW64.
@{
    Normalize = @{
    }

    Cases = @(
        @{ Name = 'iconsext-save-shell32-1'; Tool = 'iconsext'; Orig = 'iconsext\iconsext.unpacked.exe'
            Configs = @('Release|Win32')
            Args = @('/save', 'C:\Windows\System32\shell32.dll', '{work}', '-icons'); Output = '{work}\shell32_1.ico' }
        @{ Name = 'iconsext-save-comctl32-cur'; Tool = 'iconsext'; Orig = 'iconsext\iconsext.unpacked.exe'
            Configs = @('Release|Win32')
            Args = @('/save', 'C:\Windows\System32\comctl32.dll', '{work}', '-cursors'); Output = '{work}\comctl32_102.cur' }
        @{ Name = 'iconsext-save-comctl32-asico'; Tool = 'iconsext'; Orig = 'iconsext\iconsext.unpacked.exe'
            Configs = @('Release|Win32')
            Args = @('/save', 'C:\Windows\System32\comctl32.dll', '{work}', '-cursors', '-asico'); Output = '{work}\comctl32_102.ico' }
    )
}
