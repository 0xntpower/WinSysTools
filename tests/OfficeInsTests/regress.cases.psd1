# OfficeIns regress cases: the six /s* exports, original against rebuild.
#
# Four synthetic add-ins are seeded under FrontPage, an application no Office
# install on this box uses, so nothing ever tries to load them. Their
# LoadBehavior values keep them disconnected. Add-Seed removes the whole
# FrontPage key afterwards. The real add-ins on the box are listed too, they are
# the same input for both sides and hold no secrets.
#
# Seeds: markup with quotes and an ampersand, a fullwidth less-than and
# greater-than pair (best fit turns it into real markup under cp1252, the S-M16
# case), a FriendlyName-only add-in, and a C0 control character.
#
# The XML writer drops C0 controls (S-L10 lead decision, a deliberate deviation
# in analysis\OfficeIns.md), so the sxml case removes U+0001 from both sides
# before comparing. The original's own .Net column tags start with a dot, which
# no XML parser accepts, so sxml is checked for raw markup only. OfficeInsTests
# parses the XML strictly on the other columns.
@{
    # The credit link points at this project where the original names nirsoft.net
    # (deliberate deviation, analysis\OfficeIns.md).
    Normalize = @{
        OfficeIns = @(@{ Pattern = 'https://github\.com/0xntpower/WinSysTools|http://www\.nirsoft\.net/'; Replace = '<home>' })
    }

    Cases = @(
        @{ Name = 'officeins-stext'; Tool = 'OfficeIns'; Orig = 'officeins-x64\OfficeIns.exe'
            Registry = @(
                @{ Key = 'HKCU:\Software\Microsoft\Office\FrontPage\Addins\RewsSynth.Markup'; Name = 'Description'; Type = 'String'; Value = '<x-inj a="1"> a&b "quoted"' }
                @{ Key = 'HKCU:\Software\Microsoft\Office\FrontPage\Addins\RewsSynth.Markup'; Name = 'LoadBehavior'; Type = 'DWord'; Value = 0 }
                @{ Key = 'HKCU:\Software\Microsoft\Office\FrontPage\Addins\RewsSynth.Wide'; Name = 'Description'; Type = 'String'; Value = "`u{FF1C}x-inj`u{FF1E} wide" }
                @{ Key = 'HKCU:\Software\Microsoft\Office\FrontPage\Addins\RewsSynth.Wide'; Name = 'LoadBehavior'; Type = 'DWord'; Value = 8 }
                @{ Key = 'HKCU:\Software\Microsoft\Office\FrontPage\Addins\RewsSynth.Friendly'; Name = 'FriendlyName'; Type = 'String'; Value = 'Friendly only' }
                @{ Key = 'HKCU:\Software\Microsoft\Office\FrontPage\Addins\RewsSynth.Friendly'; Name = 'LoadBehavior'; Type = 'DWord'; Value = 9 }
                @{ Key = 'HKCU:\Software\Microsoft\Office\FrontPage\Addins\RewsSynth.Ctl'; Name = 'Description'; Type = 'String'; Value = "ctl`u{1}x" }
            )
            Args = @('/stext', '{work}\out.txt'); Output = '{work}\out.txt' }
        @{ Name = 'officeins-stab'; Tool = 'OfficeIns'; Orig = 'officeins-x64\OfficeIns.exe'
            Registry = @(
                @{ Key = 'HKCU:\Software\Microsoft\Office\FrontPage\Addins\RewsSynth.Markup'; Name = 'Description'; Type = 'String'; Value = '<x-inj a="1"> a&b "quoted"' }
                @{ Key = 'HKCU:\Software\Microsoft\Office\FrontPage\Addins\RewsSynth.Wide'; Name = 'Description'; Type = 'String'; Value = "`u{FF1C}x-inj`u{FF1E} wide" }
                @{ Key = 'HKCU:\Software\Microsoft\Office\FrontPage\Addins\RewsSynth.Friendly'; Name = 'FriendlyName'; Type = 'String'; Value = 'Friendly only' }
            )
            Args = @('/stab', '{work}\out.txt'); Output = '{work}\out.txt' }
        @{ Name = 'officeins-stabular'; Tool = 'OfficeIns'; Orig = 'officeins-x64\OfficeIns.exe'
            Registry = @(
                @{ Key = 'HKCU:\Software\Microsoft\Office\FrontPage\Addins\RewsSynth.Markup'; Name = 'Description'; Type = 'String'; Value = '<x-inj a="1"> a&b "quoted"' }
                @{ Key = 'HKCU:\Software\Microsoft\Office\FrontPage\Addins\RewsSynth.Friendly'; Name = 'FriendlyName'; Type = 'String'; Value = 'Friendly only' }
            )
            Args = @('/stabular', '{work}\out.txt'); Output = '{work}\out.txt' }
        @{ Name = 'officeins-shtml'; Tool = 'OfficeIns'; Orig = 'officeins-x64\OfficeIns.exe'
            Registry = @(
                @{ Key = 'HKCU:\Software\Microsoft\Office\FrontPage\Addins\RewsSynth.Markup'; Name = 'Description'; Type = 'String'; Value = '<x-inj a="1"> a&b "quoted"' }
                @{ Key = 'HKCU:\Software\Microsoft\Office\FrontPage\Addins\RewsSynth.Wide'; Name = 'Description'; Type = 'String'; Value = "`u{FF1C}x-inj`u{FF1E} wide" }
                @{ Key = 'HKCU:\Software\Microsoft\Office\FrontPage\Addins\RewsSynth.Friendly'; Name = 'FriendlyName'; Type = 'String'; Value = 'Friendly only' }
            )
            Checks = @('RawMarkup')
            Args = @('/shtml', '{work}\out.html'); Output = '{work}\out.html' }
        @{ Name = 'officeins-sverhtml'; Tool = 'OfficeIns'; Orig = 'officeins-x64\OfficeIns.exe'
            Registry = @(
                @{ Key = 'HKCU:\Software\Microsoft\Office\FrontPage\Addins\RewsSynth.Markup'; Name = 'Description'; Type = 'String'; Value = '<x-inj a="1"> a&b "quoted"' }
                @{ Key = 'HKCU:\Software\Microsoft\Office\FrontPage\Addins\RewsSynth.Wide'; Name = 'Description'; Type = 'String'; Value = "`u{FF1C}x-inj`u{FF1E} wide" }
            )
            Checks = @('RawMarkup')
            Args = @('/sverhtml', '{work}\out.html'); Output = '{work}\out.html' }
        @{ Name = 'officeins-sxml'; Tool = 'OfficeIns'; Orig = 'officeins-x64\OfficeIns.exe'
            Registry = @(
                @{ Key = 'HKCU:\Software\Microsoft\Office\FrontPage\Addins\RewsSynth.Markup'; Name = 'Description'; Type = 'String'; Value = '<x-inj a="1"> a&b "quoted"' }
                @{ Key = 'HKCU:\Software\Microsoft\Office\FrontPage\Addins\RewsSynth.Wide'; Name = 'Description'; Type = 'String'; Value = "`u{FF1C}x-inj`u{FF1E} wide" }
                @{ Key = 'HKCU:\Software\Microsoft\Office\FrontPage\Addins\RewsSynth.Ctl'; Name = 'Description'; Type = 'String'; Value = "ctl`u{1}x" }
            )
            Normalize = @(@{ Pattern = '\x01'; Replace = '' })
            Checks = @('RawMarkup')
            Args = @('/sxml', '{work}\out.xml'); Output = '{work}\out.xml' }
    )
}
