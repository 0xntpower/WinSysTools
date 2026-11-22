# SimpleProgramDebugger headless exports, original against rebuild. A headless
# run has an empty event list, so each file is the format's frame: BOM, header
# line, HTML template with the credit line, XML root. The HTML credit line links
# to the repository instead of nirsoft.net since 2026-11-18 (analysis note), so
# the two HTML cases normalise that one link. Rows are covered by the unit tests
# and integration.ps1.
@{
    Normalize = @{
        SimpleProgramDebugger = @(
            @{ Pattern = 'h\x00t\x00t\x00p\x00[^"]*?"'; Replace = 'LINK"' }
        )
    }

    Cases = @(
        @{ Name = 'spd-stext'; Tool = 'SimpleProgramDebugger'; Orig = 'simpleprogramdebugger-x64\SimpleProgramDebugger.exe'
            Args = @('/stext', '{work}\out.txt'); Output = '{work}\out.txt' }
        @{ Name = 'spd-stab'; Tool = 'SimpleProgramDebugger'; Orig = 'simpleprogramdebugger-x64\SimpleProgramDebugger.exe'
            Args = @('/stab', '{work}\out.txt'); Output = '{work}\out.txt' }
        @{ Name = 'spd-stabular'; Tool = 'SimpleProgramDebugger'; Orig = 'simpleprogramdebugger-x64\SimpleProgramDebugger.exe'
            Args = @('/stabular', '{work}\out.txt'); Output = '{work}\out.txt' }
        @{ Name = 'spd-scomma'; Tool = 'SimpleProgramDebugger'; Orig = 'simpleprogramdebugger-x64\SimpleProgramDebugger.exe'
            Args = @('/scomma', '{work}\out.csv'); Output = '{work}\out.csv' }
        @{ Name = 'spd-sxml'; Tool = 'SimpleProgramDebugger'; Orig = 'simpleprogramdebugger-x64\SimpleProgramDebugger.exe'
            Args = @('/sxml', '{work}\out.xml'); Output = '{work}\out.xml'; Checks = @('XmlStrict') }
        @{ Name = 'spd-shtml'; Tool = 'SimpleProgramDebugger'; Orig = 'simpleprogramdebugger-x64\SimpleProgramDebugger.exe'
            Args = @('/shtml', '{work}\out.html'); Output = '{work}\out.html' }
        @{ Name = 'spd-sverhtml'; Tool = 'SimpleProgramDebugger'; Orig = 'simpleprogramdebugger-x64\SimpleProgramDebugger.exe'
            Args = @('/sverhtml', '{work}\out.html'); Output = '{work}\out.html' }
    )
}
