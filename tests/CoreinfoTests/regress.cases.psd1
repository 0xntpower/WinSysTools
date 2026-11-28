# Coreinfo regress cases (format in tests\regress.cases.psd1). The default and -c
# cases live in the shared file. These add the other switches. Both sides read the
# same CPU on this machine.
@{
    Normalize = @{
    }

    Cases = @(
        @{ Name = 'coreinfo-f'; Tool = 'Coreinfo'; Orig = 'sysinternals\Coreinfo64.exe'
            Args = @('-accepteula', '-nobanner', '-f') }
        @{ Name = 'coreinfo-g'; Tool = 'Coreinfo'; Orig = 'sysinternals\Coreinfo64.exe'
            Args = @('-accepteula', '-nobanner', '-g') }
        @{ Name = 'coreinfo-l'; Tool = 'Coreinfo'; Orig = 'sysinternals\Coreinfo64.exe'
            Args = @('-accepteula', '-nobanner', '-l') }
        @{ Name = 'coreinfo-n'; Tool = 'Coreinfo'; Orig = 'sysinternals\Coreinfo64.exe'
            Args = @('-accepteula', '-nobanner', '-n') }
        @{ Name = 'coreinfo-s'; Tool = 'Coreinfo'; Orig = 'sysinternals\Coreinfo64.exe'
            Args = @('-accepteula', '-nobanner', '-s') }
        @{ Name = 'coreinfo-v'; Tool = 'Coreinfo'; Orig = 'sysinternals\Coreinfo64.exe'
            Args = @('-accepteula', '-nobanner', '-v') }
        @{ Name = 'coreinfo-m'; Tool = 'Coreinfo'; Orig = 'sysinternals\Coreinfo64.exe'
            Args = @('-accepteula', '-nobanner', '-m') }
        @{ Name = 'coreinfo-usage'; Tool = 'Coreinfo'; Orig = 'sysinternals\Coreinfo64.exe'
            Args = @('-accepteula', '-nobanner', '-?') }
    )
}
