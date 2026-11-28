# MIMEView regress cases beyond the shared /stab case. MIMEView lists this
# machine's HKCR MIME types, the same data for both sides, nothing sensitive.
#
# Two differences are recorded in analysis\MIMEView.md and named by the rules:
# the HTML credit link names this project instead of the original's mirror, and
# the original keeps a content type in a 64-byte field (63 characters, F0c-1)
# where the rebuild keeps the whole name. The cut rules shorten the content type
# cell to 63 characters on both sides. The tabular column is 30 wide, so it
# needs no rule. Win32 only, as for /stab: the original is x86.
@{
    Normalize = @{
        MIMEView = @(@{ Pattern = 'href="[^"]*" target="newwin"'; Replace = 'href="URL" target="newwin"' })
    }

    Cases = @(
        @{ Name = 'mimeview-stext'; Tool = 'MIMEView'; Orig = 'mimeview\MIMEView.exe'
            Configs = @('Release|Win32')
            Normalize = @(@{ Pattern = '(?m)^(Content Type      : [^\r\n]{63})[^\r\n]+'; Replace = '$1' })
            Args = @('/stext', '{work}\mime.txt'); Output = '{work}\mime.txt' }
        @{ Name = 'mimeview-stabular'; Tool = 'MIMEView'; Orig = 'mimeview\MIMEView.exe'
            Configs = @('Release|Win32')
            Args = @('/stabular', '{work}\mime.txt'); Output = '{work}\mime.txt' }
        @{ Name = 'mimeview-shtml'; Tool = 'MIMEView'; Orig = 'mimeview\MIMEView.exe'
            Configs = @('Release|Win32')
            Normalize = @(@{ Pattern = '(<tr><td bgcolor=#E6E6FF><nobr>&nbsp;[^<]{63})[^<]+(</norbr>)'; Replace = '$1$2' })
            Args = @('/shtml', '{work}\mime.htm'); Output = '{work}\mime.htm' }
        @{ Name = 'mimeview-sverhtml'; Tool = 'MIMEView'; Orig = 'mimeview\MIMEView.exe'
            Configs = @('Release|Win32')
            Normalize = @(@{ Pattern = '(Content Type</nobr></b><td bgcolor=#FFFFF0><nobr>[^&<]{63})[^&<]+(&nbsp;)'; Replace = '$1$2' })
            Args = @('/sverhtml', '{work}\mime.htm'); Output = '{work}\mime.htm' }
    )
}
