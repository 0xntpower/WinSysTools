# VNCPassView regress cases. The seeded cases read two synthetic values: the
# published VNC ciphertext of "Secure!" in the TightVNC location, and a 48-byte
# blob made with .NET DES whose plaintext holds markup, an E9 byte and a 01 byte
# in the ORL WinVNC3 location. Every real VNC location is listed under
# RequireAbsent, so a machine with VNC installed skips the case without reading
# it. The shared file holds the single-value /stab and /sxml cases.
#
# Two differences are recorded in analysis\VNCPassView.md: the HTML credit link
# names this project instead of nirsoft.net, and the XML drops C0 controls.
@{
    Normalize = @{
        VNCPassView = @(@{ Pattern = 'href="[^"]*" target="newwin"'; Replace = 'href="URL" target="newwin"' })
    }

    Cases = @(
        @{ Name = 'vncpassview-two-stext'; Tool = 'VNCPassView'; Orig = 'vncpassview\VNCPassView.exe'
            Configs = @('Release|Win32')
            Registry = @(
                @{ Key = 'HKCU:\Software\TightVNC\Server'; Name = 'Password'; Type = 'Binary'; Value = 'd7a514d8c556aade' }
                @{ Key = 'HKCU:\Software\ORL\WinVNC3'; Name = 'Password'; Type = 'Binary'; Value = 'bfda55537433d46959a04800b111adb02164dc5ccd52f00f3addbae1e417aad583c741fbbe4a7fd07efa1a846c311c61' })
            RequireAbsent = @(
                'HKCU:\Software\TightVNC', 'HKCU:\Software\RealVNC\WinVNC4', 'HKCU:\Software\ORL\WinVNC3',
                'HKLM:\SOFTWARE\TightVNC\Server', 'HKLM:\SOFTWARE\RealVNC\WinVNC4', 'HKLM:\SOFTWARE\ORL\WinVNC3',
                'HKLM:\SOFTWARE\WOW6432Node\TightVNC\Server', 'HKLM:\SOFTWARE\WOW6432Node\RealVNC\WinVNC4',
                'HKLM:\SOFTWARE\WOW6432Node\ORL\WinVNC3',
                'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\Ultravnc2_is1',
                'HKLM:\SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall\Ultravnc2_is1')
            Args = @('/stext', '{work}\out.txt'); Output = '{work}\out.txt' }
        @{ Name = 'vncpassview-two-stab-upper'; Tool = 'VNCPassView'; Orig = 'vncpassview\VNCPassView.exe'
            Configs = @('Release|Win32')
            Registry = @(
                @{ Key = 'HKCU:\Software\TightVNC\Server'; Name = 'Password'; Type = 'Binary'; Value = 'd7a514d8c556aade' }
                @{ Key = 'HKCU:\Software\ORL\WinVNC3'; Name = 'Password'; Type = 'Binary'; Value = 'bfda55537433d46959a04800b111adb02164dc5ccd52f00f3addbae1e417aad583c741fbbe4a7fd07efa1a846c311c61' })
            RequireAbsent = @(
                'HKCU:\Software\TightVNC', 'HKCU:\Software\RealVNC\WinVNC4', 'HKCU:\Software\ORL\WinVNC3',
                'HKLM:\SOFTWARE\TightVNC\Server', 'HKLM:\SOFTWARE\RealVNC\WinVNC4', 'HKLM:\SOFTWARE\ORL\WinVNC3',
                'HKLM:\SOFTWARE\WOW6432Node\TightVNC\Server', 'HKLM:\SOFTWARE\WOW6432Node\RealVNC\WinVNC4',
                'HKLM:\SOFTWARE\WOW6432Node\ORL\WinVNC3',
                'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\Ultravnc2_is1',
                'HKLM:\SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall\Ultravnc2_is1')
            Args = @('/STAB', '{work}\out.txt'); Output = '{work}\out.txt' }
        @{ Name = 'vncpassview-two-stabular'; Tool = 'VNCPassView'; Orig = 'vncpassview\VNCPassView.exe'
            Configs = @('Release|Win32')
            Registry = @(
                @{ Key = 'HKCU:\Software\TightVNC\Server'; Name = 'Password'; Type = 'Binary'; Value = 'd7a514d8c556aade' }
                @{ Key = 'HKCU:\Software\ORL\WinVNC3'; Name = 'Password'; Type = 'Binary'; Value = 'bfda55537433d46959a04800b111adb02164dc5ccd52f00f3addbae1e417aad583c741fbbe4a7fd07efa1a846c311c61' })
            RequireAbsent = @(
                'HKCU:\Software\TightVNC', 'HKCU:\Software\RealVNC\WinVNC4', 'HKCU:\Software\ORL\WinVNC3',
                'HKLM:\SOFTWARE\TightVNC\Server', 'HKLM:\SOFTWARE\RealVNC\WinVNC4', 'HKLM:\SOFTWARE\ORL\WinVNC3',
                'HKLM:\SOFTWARE\WOW6432Node\TightVNC\Server', 'HKLM:\SOFTWARE\WOW6432Node\RealVNC\WinVNC4',
                'HKLM:\SOFTWARE\WOW6432Node\ORL\WinVNC3',
                'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\Ultravnc2_is1',
                'HKLM:\SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall\Ultravnc2_is1')
            Args = @('/stabular', '{work}\out.txt'); Output = '{work}\out.txt' }
        @{ Name = 'vncpassview-two-shtml'; Tool = 'VNCPassView'; Orig = 'vncpassview\VNCPassView.exe'
            Configs = @('Release|Win32')
            Registry = @(
                @{ Key = 'HKCU:\Software\TightVNC\Server'; Name = 'Password'; Type = 'Binary'; Value = 'd7a514d8c556aade' }
                @{ Key = 'HKCU:\Software\ORL\WinVNC3'; Name = 'Password'; Type = 'Binary'; Value = 'bfda55537433d46959a04800b111adb02164dc5ccd52f00f3addbae1e417aad583c741fbbe4a7fd07efa1a846c311c61' })
            RequireAbsent = @(
                'HKCU:\Software\TightVNC', 'HKCU:\Software\RealVNC\WinVNC4', 'HKCU:\Software\ORL\WinVNC3',
                'HKLM:\SOFTWARE\TightVNC\Server', 'HKLM:\SOFTWARE\RealVNC\WinVNC4', 'HKLM:\SOFTWARE\ORL\WinVNC3',
                'HKLM:\SOFTWARE\WOW6432Node\TightVNC\Server', 'HKLM:\SOFTWARE\WOW6432Node\RealVNC\WinVNC4',
                'HKLM:\SOFTWARE\WOW6432Node\ORL\WinVNC3',
                'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\Ultravnc2_is1',
                'HKLM:\SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall\Ultravnc2_is1')
            Checks = @('RawMarkup')
            Args = @('/shtml', '{work}\out.html'); Output = '{work}\out.html' }
        @{ Name = 'vncpassview-two-sverhtml'; Tool = 'VNCPassView'; Orig = 'vncpassview\VNCPassView.exe'
            Configs = @('Release|Win32')
            Registry = @(
                @{ Key = 'HKCU:\Software\TightVNC\Server'; Name = 'Password'; Type = 'Binary'; Value = 'd7a514d8c556aade' }
                @{ Key = 'HKCU:\Software\ORL\WinVNC3'; Name = 'Password'; Type = 'Binary'; Value = 'bfda55537433d46959a04800b111adb02164dc5ccd52f00f3addbae1e417aad583c741fbbe4a7fd07efa1a846c311c61' })
            RequireAbsent = @(
                'HKCU:\Software\TightVNC', 'HKCU:\Software\RealVNC\WinVNC4', 'HKCU:\Software\ORL\WinVNC3',
                'HKLM:\SOFTWARE\TightVNC\Server', 'HKLM:\SOFTWARE\RealVNC\WinVNC4', 'HKLM:\SOFTWARE\ORL\WinVNC3',
                'HKLM:\SOFTWARE\WOW6432Node\TightVNC\Server', 'HKLM:\SOFTWARE\WOW6432Node\RealVNC\WinVNC4',
                'HKLM:\SOFTWARE\WOW6432Node\ORL\WinVNC3',
                'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\Ultravnc2_is1',
                'HKLM:\SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall\Ultravnc2_is1')
            Checks = @('RawMarkup')
            Args = @('/sverhtml', '{work}\out.html'); Output = '{work}\out.html' }
        @{ Name = 'vncpassview-two-sxml'; Tool = 'VNCPassView'; Orig = 'vncpassview\VNCPassView.exe'
            Configs = @('Release|Win32')
            Registry = @(
                @{ Key = 'HKCU:\Software\TightVNC\Server'; Name = 'Password'; Type = 'Binary'; Value = 'd7a514d8c556aade' }
                @{ Key = 'HKCU:\Software\ORL\WinVNC3'; Name = 'Password'; Type = 'Binary'; Value = 'bfda55537433d46959a04800b111adb02164dc5ccd52f00f3addbae1e417aad583c741fbbe4a7fd07efa1a846c311c61' })
            RequireAbsent = @(
                'HKCU:\Software\TightVNC', 'HKCU:\Software\RealVNC\WinVNC4', 'HKCU:\Software\ORL\WinVNC3',
                'HKLM:\SOFTWARE\TightVNC\Server', 'HKLM:\SOFTWARE\RealVNC\WinVNC4', 'HKLM:\SOFTWARE\ORL\WinVNC3',
                'HKLM:\SOFTWARE\WOW6432Node\TightVNC\Server', 'HKLM:\SOFTWARE\WOW6432Node\RealVNC\WinVNC4',
                'HKLM:\SOFTWARE\WOW6432Node\ORL\WinVNC3',
                'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\Ultravnc2_is1',
                'HKLM:\SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall\Ultravnc2_is1')
            Normalize = @(@{ Pattern = '\x01'; Replace = '' })
            Checks = @('XmlStrict', 'RawMarkup')
            Args = @('/sxml', '{work}\out.xml'); Output = '{work}\out.xml' }

        # Nothing seeded: the empty framing of the formats that have one.
        @{ Name = 'vncpassview-empty-shtml'; Tool = 'VNCPassView'; Orig = 'vncpassview\VNCPassView.exe'
            Configs = @('Release|Win32')
            RequireAbsent = @(
                'HKCU:\Software\TightVNC', 'HKCU:\Software\RealVNC\WinVNC4', 'HKCU:\Software\ORL\WinVNC3',
                'HKLM:\SOFTWARE\TightVNC\Server', 'HKLM:\SOFTWARE\RealVNC\WinVNC4', 'HKLM:\SOFTWARE\ORL\WinVNC3',
                'HKLM:\SOFTWARE\WOW6432Node\TightVNC\Server', 'HKLM:\SOFTWARE\WOW6432Node\RealVNC\WinVNC4',
                'HKLM:\SOFTWARE\WOW6432Node\ORL\WinVNC3',
                'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\Ultravnc2_is1',
                'HKLM:\SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall\Ultravnc2_is1')
            Args = @('/shtml', '{work}\out.html'); Output = '{work}\out.html' }
        @{ Name = 'vncpassview-empty-sverhtml'; Tool = 'VNCPassView'; Orig = 'vncpassview\VNCPassView.exe'
            Configs = @('Release|Win32')
            RequireAbsent = @(
                'HKCU:\Software\TightVNC', 'HKCU:\Software\RealVNC\WinVNC4', 'HKCU:\Software\ORL\WinVNC3',
                'HKLM:\SOFTWARE\TightVNC\Server', 'HKLM:\SOFTWARE\RealVNC\WinVNC4', 'HKLM:\SOFTWARE\ORL\WinVNC3',
                'HKLM:\SOFTWARE\WOW6432Node\TightVNC\Server', 'HKLM:\SOFTWARE\WOW6432Node\RealVNC\WinVNC4',
                'HKLM:\SOFTWARE\WOW6432Node\ORL\WinVNC3',
                'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\Ultravnc2_is1',
                'HKLM:\SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall\Ultravnc2_is1')
            Args = @('/sverhtml', '{work}\out.html'); Output = '{work}\out.html' }
    )
}
