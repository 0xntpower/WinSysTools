# SimpleWMIView regress cases: the /s* exports, original against rebuild.
#
# The input is WMI on this machine, read without elevation, the same for both
# sides. The classes are chosen for values that do not change while the cases
# run: Win32_BIOS (string and uint16 arrays), Win32_Service and Win32_SystemDriver
# (many rows with equal keys, for the sort order), Win32_ComputerSystemProduct,
# and a free WQL query. Each side reads a fresh /cfg in its work folder.
@{
    # The HTML credit line links to this project where the original links to
    # nirsoft.net (deliberate deviation, analysis\SimpleWMIView.md).
    Normalize = @{
        SimpleWMIView = @(@{ Pattern = 'https://github\.com/0xntpower/WinSysTools|http://www\.nirsoft\.net/'; Replace = '<home>' })
    }

    Cases = @(
        @{ Name = 'simplewmiview-bios-scomma'; Tool = 'SimpleWMIView'; Orig = 'simplewmiview-x64\SimpleWMIView.exe'
            Files = @(@{ Name = 'swv.cfg'; Kind = 'Text'; Encoding = 'ascii'; Content = "[General]`r`nAddExportHeaderLine=1`r`n" })
            Args = @('/cfg', '{work}\swv.cfg', '/Namespace', 'root\cimv2', '/Class', 'Win32_BIOS', '/scomma', '{work}\out.csv'); Output = '{work}\out.csv'; Timeout = 120 }
        @{ Name = 'simplewmiview-bios-sxml'; Tool = 'SimpleWMIView'; Orig = 'simplewmiview-x64\SimpleWMIView.exe'
            Files = @(@{ Name = 'swv.cfg'; Kind = 'Text'; Encoding = 'ascii'; Content = "[General]`r`nAddExportHeaderLine=1`r`n" })
            Args = @('/cfg', '{work}\swv.cfg', '/Namespace', 'root\cimv2', '/Class', 'Win32_BIOS', '/sxml', '{work}\out.xml'); Output = '{work}\out.xml'; Encoding = 'utf16'; Timeout = 120 }
        @{ Name = 'simplewmiview-csp-stext'; Tool = 'SimpleWMIView'; Orig = 'simplewmiview-x64\SimpleWMIView.exe'
            Files = @(@{ Name = 'swv.cfg'; Kind = 'Text'; Encoding = 'ascii'; Content = "[General]`r`nAddExportHeaderLine=1`r`n" })
            Args = @('/cfg', '{work}\swv.cfg', '/Namespace', 'root\cimv2', '/Class', 'Win32_ComputerSystemProduct', '/stext', '{work}\out.txt'); Output = '{work}\out.txt'; Encoding = 'utf16'; Timeout = 120 }
        @{ Name = 'simplewmiview-driver-stab'; Tool = 'SimpleWMIView'; Orig = 'simplewmiview-x64\SimpleWMIView.exe'
            Files = @(@{ Name = 'swv.cfg'; Kind = 'Text'; Encoding = 'ascii'; Content = "[General]`r`nAddExportHeaderLine=1`r`n" })
            Args = @('/cfg', '{work}\swv.cfg', '/Namespace', 'root\cimv2', '/Class', 'SELECT Name,DisplayName,PathName,ServiceType,StartMode,TagId FROM Win32_SystemDriver', '/stab', '{work}\out.txt'); Output = '{work}\out.txt'; Encoding = 'utf16'; Timeout = 120 }
        @{ Name = 'simplewmiview-driver-sort'; Tool = 'SimpleWMIView'; Orig = 'simplewmiview-x64\SimpleWMIView.exe'
            Files = @(@{ Name = 'swv.cfg'; Kind = 'Text'; Encoding = 'ascii'; Content = "[General]`r`nAddExportHeaderLine=1`r`n" })
            Args = @('/cfg', '{work}\swv.cfg', '/Namespace', 'root\cimv2', '/Class', 'SELECT Name,ServiceType,StartMode,TagId FROM Win32_SystemDriver', '/sort', 'StartMode', '/sort', '~ServiceType', '/scomma', '{work}\out.csv'); Output = '{work}\out.csv'; Timeout = 120 }
        @{ Name = 'simplewmiview-service-shtml'; Tool = 'SimpleWMIView'; Orig = 'simplewmiview-x64\SimpleWMIView.exe'
            Files = @(@{ Name = 'swv.cfg'; Kind = 'Text'; Encoding = 'ascii'; Content = "[General]`r`nAddExportHeaderLine=1`r`n" })
            Args = @('/cfg', '{work}\swv.cfg', '/Namespace', 'root\cimv2', '/Class', 'SELECT Name,DisplayName,PathName,StartMode,ServiceType,ErrorControl FROM Win32_Service', '/shtml', '{work}\out.html'); Output = '{work}\out.html'; Encoding = 'utf16'; Timeout = 120 }
        @{ Name = 'simplewmiview-service-sverhtml'; Tool = 'SimpleWMIView'; Orig = 'simplewmiview-x64\SimpleWMIView.exe'
            Files = @(@{ Name = 'swv.cfg'; Kind = 'Text'; Encoding = 'ascii'; Content = "[General]`r`nAddExportHeaderLine=1`r`n" })
            Args = @('/cfg', '{work}\swv.cfg', '/Namespace', 'root\cimv2', '/Class', 'SELECT Name,StartMode,DesktopInteract FROM Win32_Service', '/sverhtml', '{work}\out.html'); Output = '{work}\out.html'; Encoding = 'utf16'; Timeout = 120 }
        @{ Name = 'simplewmiview-service-sjson'; Tool = 'SimpleWMIView'; Orig = 'simplewmiview-x64\SimpleWMIView.exe'
            Files = @(@{ Name = 'swv.cfg'; Kind = 'Text'; Encoding = 'ascii'; Content = "[General]`r`nAddExportHeaderLine=1`r`n" })
            Args = @('/cfg', '{work}\swv.cfg', '/Namespace', 'root\cimv2', '/Class', 'SELECT Name,PathName,StartMode FROM Win32_Service', '/sjson', '{work}\out.json'); Output = '{work}\out.json'; Encoding = 'utf16'; Timeout = 120 }
        @{ Name = 'simplewmiview-service-sxml'; Tool = 'SimpleWMIView'; Orig = 'simplewmiview-x64\SimpleWMIView.exe'
            Files = @(@{ Name = 'swv.cfg'; Kind = 'Text'; Encoding = 'ascii'; Content = "[General]`r`nAddExportHeaderLine=1`r`n" })
            Args = @('/cfg', '{work}\swv.cfg', '/Namespace', 'root\cimv2', '/Class', 'SELECT Name,PathName,DesktopInteract FROM Win32_Service', '/sxml', '{work}\out.xml'); Output = '{work}\out.xml'; Encoding = 'utf16'; Timeout = 120 }
        @{ Name = 'simplewmiview-service-stabular'; Tool = 'SimpleWMIView'; Orig = 'simplewmiview-x64\SimpleWMIView.exe'
            Files = @(@{ Name = 'swv.cfg'; Kind = 'Text'; Encoding = 'ascii'; Content = "[General]`r`nAddExportHeaderLine=1`r`n" })
            Args = @('/cfg', '{work}\swv.cfg', '/Namespace', 'root\cimv2', '/Class', 'SELECT Name,StartMode,ErrorControl FROM Win32_Service', '/stabular', '{work}\out.txt'); Output = '{work}\out.txt'; Encoding = 'utf16'; Timeout = 120 }
    )
}
