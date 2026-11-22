# Strings regress cases (format in tests\regress.cases.psd1). The window-edge set
# lives in the shared file. These add the usage paths and the -b and -f edges on
# a small invented file: "hello", "ab", UTF-16 "Wide" and "tail".
@{
    Normalize = @{
    }

    Cases = @(
        @{ Name = 'strings-usage'; Tool = 'Strings'; Orig = 'sysinternals\strings64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-nobanner', '-accepteula') }
        @{ Name = 'strings-q'; Tool = 'Strings'; Orig = 'sysinternals\strings64.exe'
            Args = @('-nobanner', '-accepteula', '-?') }
        @{ Name = 'strings-b-zero'; Tool = 'Strings'; Orig = 'sysinternals\strings64.exe'
            Args = @('-nobanner', '-accepteula', '-b', '0', 'x.bin') }
        @{ Name = 'strings-known-o'; Tool = 'Strings'; Orig = 'sysinternals\strings64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Files = @(@{ Name = 'known.bin'; Kind = 'Hex'; Value = '010268656c6c6f000061620057006900640065000000ff7461696c' })
            Args = @('-nobanner', '-accepteula', '-o', 'known.bin') }
        @{ Name = 'strings-known-b-negative'; Tool = 'Strings'; Orig = 'sysinternals\strings64.exe'
            Files = @(@{ Name = 'known.bin'; Kind = 'Hex'; Value = '010268656c6c6f000061620057006900640065000000ff7461696c' })
            Args = @('-nobanner', '-accepteula', '-b', '-5', 'known.bin') }
        @{ Name = 'strings-known-f-tail'; Tool = 'Strings'; Orig = 'sysinternals\strings64.exe'
            Files = @(@{ Name = 'known.bin'; Kind = 'Hex'; Value = '010268656c6c6f000061620057006900640065000000ff7461696c' })
            Args = @('-nobanner', '-accepteula', '-a', '-o', '-f', '23', 'known.bin') }
    )
}
