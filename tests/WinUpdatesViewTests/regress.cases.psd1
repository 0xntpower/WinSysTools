# WinUpdatesView regress cases: the seven /s* exports, original against rebuild.
#
# The input is this machine's Windows Update history read through the Windows
# Update Agent API, the same for both sides, non-empty and free of secrets. It
# needs no elevation. Each side reads its settings from a fresh /cfg file in its
# work folder, so a .cfg left beside either exe never applies.
#
# The original's JSON writer escapes only the double quote, so a description
# with a line break (KB890830 has one) is not strict JSON on either side (S-L21,
# kept as the original). The JSON case therefore has no JsonStrict check. The
# XML writer turns line breaks into <br> as the original does, so the XML is
# not checked strictly either. WinUpdatesViewTests covers both on its own input.
@{
    # The HTML credit line links to this project where the original links to its
    # nirsoft.net page (deliberate deviation, analysis\WinUpdatesView.md).
    Normalize = @{
        WinUpdatesView = @(@{ Pattern = 'https://github\.com/0xntpower/WinSysTools|https://www\.nirsoft\.net/utils/windows_updates_history_viewer\.html'; Replace = '<home>' })
    }

    Cases = @(
        @{ Name = 'winupdatesview-stext'; Tool = 'WinUpdatesView'; Orig = 'winupdatesview-x64\WinUpdatesView.exe'
            Files = @(@{ Name = 'wuv.cfg'; Kind = 'Text'; Encoding = 'ascii'; Content = "[General]`r`nAddExportHeaderLine=1`r`n" })
            Args = @('/cfg', '{work}\wuv.cfg', '/stext', '{work}\out.txt'); Output = '{work}\out.txt'; Encoding = 'utf16'; Timeout = 120 }
        @{ Name = 'winupdatesview-stab'; Tool = 'WinUpdatesView'; Orig = 'winupdatesview-x64\WinUpdatesView.exe'
            Files = @(@{ Name = 'wuv.cfg'; Kind = 'Text'; Encoding = 'ascii'; Content = "[General]`r`nAddExportHeaderLine=1`r`n" })
            Args = @('/cfg', '{work}\wuv.cfg', '/stab', '{work}\out.txt'); Output = '{work}\out.txt'; Encoding = 'utf16'; Timeout = 120 }
        @{ Name = 'winupdatesview-scomma'; Tool = 'WinUpdatesView'; Orig = 'winupdatesview-x64\WinUpdatesView.exe'
            Files = @(@{ Name = 'wuv.cfg'; Kind = 'Text'; Encoding = 'ascii'; Content = "[General]`r`nAddExportHeaderLine=1`r`n" })
            Args = @('/cfg', '{work}\wuv.cfg', '/scomma', '{work}\out.csv'); Output = '{work}\out.csv'; Timeout = 120 }
        @{ Name = 'winupdatesview-shtml'; Tool = 'WinUpdatesView'; Orig = 'winupdatesview-x64\WinUpdatesView.exe'
            Files = @(@{ Name = 'wuv.cfg'; Kind = 'Text'; Encoding = 'ascii'; Content = "[General]`r`nAddExportHeaderLine=1`r`n" })
            Args = @('/cfg', '{work}\wuv.cfg', '/shtml', '{work}\out.html'); Output = '{work}\out.html'; Encoding = 'utf16'; Timeout = 120 }
        @{ Name = 'winupdatesview-sverhtml'; Tool = 'WinUpdatesView'; Orig = 'winupdatesview-x64\WinUpdatesView.exe'
            Files = @(@{ Name = 'wuv.cfg'; Kind = 'Text'; Encoding = 'ascii'; Content = "[General]`r`nAddExportHeaderLine=1`r`n" })
            Args = @('/cfg', '{work}\wuv.cfg', '/sverhtml', '{work}\out.html'); Output = '{work}\out.html'; Encoding = 'utf16'; Timeout = 120 }
        @{ Name = 'winupdatesview-sxml'; Tool = 'WinUpdatesView'; Orig = 'winupdatesview-x64\WinUpdatesView.exe'
            Files = @(@{ Name = 'wuv.cfg'; Kind = 'Text'; Encoding = 'ascii'; Content = "[General]`r`nAddExportHeaderLine=1`r`n" })
            Args = @('/cfg', '{work}\wuv.cfg', '/sxml', '{work}\out.xml'); Output = '{work}\out.xml'; Encoding = 'utf16'; Timeout = 120 }
        @{ Name = 'winupdatesview-sjson'; Tool = 'WinUpdatesView'; Orig = 'winupdatesview-x64\WinUpdatesView.exe'
            Files = @(@{ Name = 'wuv.cfg'; Kind = 'Text'; Encoding = 'ascii'; Content = "[General]`r`nAddExportHeaderLine=1`r`n" })
            Args = @('/cfg', '{work}\wuv.cfg', '/sjson', '{work}\out.json'); Output = '{work}\out.json'; Encoding = 'utf16'; Timeout = 120 }
        @{ Name = 'winupdatesview-scomma-gmt-sort'; Tool = 'WinUpdatesView'; Orig = 'winupdatesview-x64\WinUpdatesView.exe'
            Files = @(@{ Name = 'wuv.cfg'; Kind = 'Text'; Encoding = 'ascii'; Content = "[General]`r`nShowTimeInGMT=1`r`nHideWindowsDefender=1`r`n" })
            Args = @('/cfg', '{work}\wuv.cfg', '/sort', '~Install Date', '/sort', 'Title', '/scomma', '{work}\out.csv'); Output = '{work}\out.csv'; Timeout = 120 }
    )
}
