# Whois regress cases (format in tests\regress.cases.psd1). The usage paths only.
# The referral cases need fake servers and live in integration.ps1.
@{
    Normalize = @{
    }

    Cases = @(
        @{ Name = 'whois-usage'; Tool = 'Whois'; Orig = 'sysinternals\whois64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-nobanner', '-accepteula') }
        @{ Name = 'whois-q'; Tool = 'Whois'; Orig = 'sysinternals\whois64.exe'
            Args = @('-nobanner', '-accepteula', '/?') }
        @{ Name = 'whois-too-many'; Tool = 'Whois'; Orig = 'sysinternals\whois64.exe'
            Args = @('-nobanner', '-accepteula', 'a.com', 'b.net', 'c.org') }
        @{ Name = 'whois-no-dot'; Tool = 'Whois'; Orig = 'sysinternals\whois64.exe'
            Args = @('-nobanner', '-accepteula', 'nodot') }
        @{ Name = 'whois-bad-switch'; Tool = 'Whois'; Orig = 'sysinternals\whois64.exe'
            Args = @('-nobanner', '-accepteula', '-x', 'a.com') }
    )
}
