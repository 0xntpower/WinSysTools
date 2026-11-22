# Regress cases: original against rebuild on the same input (tests\regress.ps1).
# A group puts its own cases in tests\<Tool>Tests\regress.cases.psd1, same format.
#
# Normalize   per-tool table. Rules for a tool apply to every case of that tool,
#             in every case file, after the built-in rules (the exe's full path,
#             its file name and the work folder all become <exe>). A rule is a
#             .NET regex Pattern and its Replace text, applied to both sides.
# Cases       one hashtable each:
#   Name           unique, also the work folder name
#   Tool           src\<Tool>\<Tool>.vcxproj, or Project = 'src\...\x.vcxproj'
#   Exe            rebuild exe name when it is not <Tool>.exe (LoadOrdC64.exe)
#   Orig           the original, relative to REWS_TARGETS
#   Configs        'Configuration|Platform' list, default Release|x64
#   Args           arguments for both sides. Placeholders {work} {fixtures}
#                  {tests} {repo} {targets} {case} expand per side.
#   Output         'stdout' (default) or the file the tool writes, as {work}\name
#   Encoding       'latin1' (default, byte for byte) or 'utf16' for normalising
#   Files          inputs made fresh in each side's work folder:
#                  Kind Text (Content, Encoding utf8 utf16 ascii, Bom), Hex
#                  (Value), Copy (From) or StringsEdges (Seed, Size)
#   Registry       synthetic values seeded before the case and removed after:
#                  Key, Name, Type (Binary, String, DWord), Value (hex for Binary)
#   RequireAbsent  keys or paths that must not exist. If one does, real data is
#                  there and the case is skipped without reading it.
#   Checks         ExportChecks.ps1 names run on the rebuild's output:
#                  XmlStrict JsonStrict CsvFormula RawMarkup RawMarkupAnsi
#   Normalize      extra rules for this case only
#   IgnoreExit, IgnoreStdErr, Timeout (seconds, default 60)
#
# Only synthetic inputs. Sensitive tools run here only on a seeded synthetic
# value with every real location listed under RequireAbsent.
@{
    Normalize = @{
    }

    Cases = @(
        # Strings on seeded noise with runs planted across the 64 KiB window edges.
        @{ Name = 'strings-edges-default'; Tool = 'Strings'; Orig = 'sysinternals\strings64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Files = @(@{ Name = 'edges.bin'; Kind = 'StringsEdges'; Seed = 7; Size = 300000 })
            Args = @('-nobanner', '-accepteula', 'edges.bin') }
        @{ Name = 'strings-edges-o-n3'; Tool = 'Strings'; Orig = 'sysinternals\strings64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Files = @(@{ Name = 'edges.bin'; Kind = 'StringsEdges'; Seed = 7; Size = 300000 })
            Args = @('-nobanner', '-accepteula', '-o', '-n', '3', 'edges.bin') }
        @{ Name = 'strings-edges-u-o'; Tool = 'Strings'; Orig = 'sysinternals\strings64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Files = @(@{ Name = 'edges.bin'; Kind = 'StringsEdges'; Seed = 11; Size = 200000 })
            Args = @('-nobanner', '-accepteula', '-u', '-o', 'edges.bin') }

        # Coreinfo reads the CPU, which is the same for both sides on one machine.
        @{ Name = 'coreinfo-default'; Tool = 'Coreinfo'; Orig = 'sysinternals\Coreinfo64.exe'
            Configs = @('Release|x64')
            Args = @('-accepteula', '-nobanner') }
        @{ Name = 'coreinfo-c'; Tool = 'Coreinfo'; Orig = 'sysinternals\Coreinfo64.exe'
            Configs = @('Release|x64')
            Args = @('-accepteula', '-nobanner', '-c') }

        # MIMEView lists HKCR MIME types, the same data for both sides. The original
        # keeps the type name in a 64-byte field (sub_402A98, 63 characters), the
        # rebuild keeps the whole name. The rule cuts the first column at 63 on both
        # sides until that deviation is recorded or reverted in analysis\MIMEView.md.
        # Win32 only: the original is x86, and an x64 build reads the 64-bit CLSID
        # view, so its handler columns differ by design.
        @{ Name = 'mimeview-stab'; Tool = 'MIMEView'; Orig = 'mimeview\MIMEView.exe'
            Configs = @('Release|Win32')
            Normalize = @(@{ Pattern = '(?m)^([^\t\r\n]{63})[^\t\r\n]+\t'; Replace = '$1	' })
            Args = @('/stab', '{work}\mime.txt'); Output = '{work}\mime.txt' }

        # VNCPassView on the published "Secure!" blob in a TightVNC location (analysis\VNCPassView.md).
        @{ Name = 'vncpassview-tightvnc-stab'; Tool = 'VNCPassView'; Orig = 'vncpassview\VNCPassView.exe'
            Configs = @('Release|Win32')
            Registry = @(@{ Key = 'HKCU:\Software\TightVNC\Server'; Name = 'Password'; Type = 'Binary'; Value = 'd7a514d8c556aade' })
            RequireAbsent = @(
                'HKCU:\Software\TightVNC', 'HKCU:\Software\RealVNC\WinVNC4', 'HKCU:\Software\ORL\WinVNC3',
                'HKLM:\SOFTWARE\TightVNC\Server', 'HKLM:\SOFTWARE\RealVNC\WinVNC4', 'HKLM:\SOFTWARE\ORL\WinVNC3',
                'HKLM:\SOFTWARE\WOW6432Node\TightVNC\Server', 'HKLM:\SOFTWARE\WOW6432Node\RealVNC\WinVNC4',
                'HKLM:\SOFTWARE\WOW6432Node\ORL\WinVNC3',
                'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\Ultravnc2_is1',
                'HKLM:\SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall\Ultravnc2_is1')
            Args = @('/stab', '{work}\vnc.txt'); Output = '{work}\vnc.txt' }
        @{ Name = 'vncpassview-tightvnc-sxml'; Tool = 'VNCPassView'; Orig = 'vncpassview\VNCPassView.exe'
            Configs = @('Release|Win32')
            Registry = @(@{ Key = 'HKCU:\Software\TightVNC\Server'; Name = 'Password'; Type = 'Binary'; Value = 'd7a514d8c556aade' })
            RequireAbsent = @(
                'HKCU:\Software\TightVNC', 'HKCU:\Software\RealVNC\WinVNC4', 'HKCU:\Software\ORL\WinVNC3',
                'HKLM:\SOFTWARE\TightVNC\Server', 'HKLM:\SOFTWARE\RealVNC\WinVNC4', 'HKLM:\SOFTWARE\ORL\WinVNC3',
                'HKLM:\SOFTWARE\WOW6432Node\TightVNC\Server', 'HKLM:\SOFTWARE\WOW6432Node\RealVNC\WinVNC4',
                'HKLM:\SOFTWARE\WOW6432Node\ORL\WinVNC3',
                'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\Ultravnc2_is1',
                'HKLM:\SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall\Ultravnc2_is1')
            Args = @('/sxml', '{work}\vnc.xml'); Output = '{work}\vnc.xml'; Checks = @('XmlStrict') }
    )
}
