param(
    [Parameter(Mandatory = $true)]
    [ValidateSet('x86', 'x64')]
    [string] $Architecture,

    [Parameter(Mandatory = $true)]
    [string] $PluginPath,

    [string] $RunspxDirectory = $env:RUNSPX_DIR
)

$ErrorActionPreference = 'Stop'

function Get-Sha256([string] $Path) {
    $sha256 = [Security.Cryptography.SHA256]::Create()
    try {
        $stream = [IO.File]::OpenRead($Path)
        try {
            return [BitConverter]::ToString($sha256.ComputeHash($stream)).Replace('-', '')
        } finally {
            $stream.Dispose()
        }
    } finally {
        $sha256.Dispose()
    }
}

function Get-RunspxDirectory {
    if ($RunspxDirectory) {
        return (Resolve-Path -LiteralPath $RunspxDirectory).ProviderPath
    }

    $version = '1.4'
    $url = 'https://github.com/toroidj/runspx/releases/download/v1.4/runspx14.zip'
    $sha256 = '915F16F658BBE155BBA4D9C914608F9D3C80CDF52F801579ADCD2C9499024D4C'
    $root = Join-Path $PSScriptRoot 'vendor\runspx'
    $destination = Join-Path $root $version
    if ([IO.Directory]::Exists($destination)) {
        return $destination
    }

    $stage = Join-Path $root ([Guid]::NewGuid().ToString('N'))
    $null = [IO.Directory]::CreateDirectory($stage)
    try {
        Write-Host "Downloading runspx $version from TORO's GitHub release"
        $zip = Join-Path $stage 'runspx.zip'
        Invoke-WebRequest -UseBasicParsing -Uri $url -OutFile $zip -TimeoutSec 60
        if ((Get-Sha256 $zip) -ne $sha256) {
            throw "SHA-256 mismatch for $url"
        }

        Add-Type -AssemblyName System.IO.Compression.FileSystem
        $unpacked = Join-Path $stage 'unpacked'
        [IO.Compression.ZipFile]::ExtractToDirectory($zip, $unpacked)
        foreach ($name in @('runspi.exe', 'runsph.exe')) {
            if (![IO.File]::Exists((Join-Path $unpacked $name))) {
                throw "Missing $name in the runspx $version ZIP"
            }
        }
        try {
            [IO.Directory]::Move($unpacked, $destination)
        } catch [IO.IOException] {
            # Another architecture may have finished installing the same ZIP.
            if (![IO.Directory]::Exists($destination)) {
                throw
            }
        }
    } finally {
        [IO.Directory]::Delete($stage, $true)
    }
    return $destination
}

function Invoke-Runspx([string] $Case, [string[]] $Arguments) {
    $commandLine = (($Arguments | ForEach-Object { '"' + $_ + '"' }) -join ' ')
    $previousTemp = $env:TEMP
    $previousTmp = $env:TMP
    try {
        $env:TEMP = $fixture
        $env:TMP = $fixture
        $result = [RunspxConsole]::Run($runspx, $commandLine, $fixture)
    } finally {
        $env:TEMP = $previousTemp
        $env:TMP = $previousTmp
    }

    # Strip ConPTY's terminal control sequences before saving and parsing the log.
    $output = $result.Output -replace '\x1b\][^\x07\x1b]*(?:\x07|\x1b\\)', '' -replace '\x1b\[[0-?]*[ -/]*[@-~]', ''
    [IO.File]::WriteAllLines((Join-Path $fixture "$Case.log"),
        @("$runspx $commandLine", "Exit code: $($result.ExitCode)", $output))
    if ($result.TimedOut) {
        throw "$Case timed out"
    }
    if ($result.ExitCode -ne 0) {
        throw "$Case failed with exit code $($result.ExitCode)"
    }
    return $output
}

function Assert-Pages([string] $Directory, [string[]] $Expected, [int] $Height = 64) {
    $path = Join-Path $fixture $Directory
    $actual = @(Get-ChildItem -LiteralPath $path -File | Sort-Object Name | ForEach-Object Name)
    if (($actual -join ',') -cne ($Expected -join ',')) {
        throw ('{0}: expected {1}, got {2}' -f $Directory, ($Expected -join ', '), ($actual -join ', '))
    }
    foreach ($name in $Expected) {
        $bytes = [IO.File]::ReadAllBytes((Join-Path $path $name))
        if ($bytes.Length -ne (54 + 192 * 3 * $Height) -or
            [BitConverter]::ToUInt16($bytes, 0) -ne 0x4d42 -or
            [BitConverter]::ToInt32($bytes, 2) -ne $bytes.Length -or
            [BitConverter]::ToInt32($bytes, 10) -ne 54 -or
            [BitConverter]::ToInt32($bytes, 18) -ne 192 -or
            [Math]::Abs([BitConverter]::ToInt32($bytes, 22)) -ne $Height -or
            [BitConverter]::ToUInt16($bytes, 28) -ne 24 -or
            [BitConverter]::ToUInt32($bytes, 30) -ne 0) {
            throw "$Directory\$name is not the expected 192 x $Height uncompressed 24-bit BMP"
        }
    }
}

$plugin = Get-Item -LiteralPath $PluginPath
$pluginName = $plugin.Name
$runspxName = @{ x86 = 'runspi.exe'; x64 = 'runsph.exe' }[$Architecture]
$runspx = Join-Path (Get-RunspxDirectory) $runspxName
if (![IO.File]::Exists($runspx)) {
    throw "Missing $runspx. Check RUNSPX_DIR or remove the incomplete runspx cache and retry."
}

Add-Type -Path (Join-Path $PSScriptRoot 'RunspxConsole.cs')
Add-Type -AssemblyName System.Drawing
$fixture = Join-Path ([IO.Path]::GetTempPath()) ('AXTXT-runspx-' + [Guid]::NewGuid().ToString('N'))
$null = [IO.Directory]::CreateDirectory($fixture)
$passed = $false
try {
    [IO.File]::Copy($plugin.FullName, (Join-Path $fixture $pluginName))
    $ini = @'
[Plugin]
[Document]
FontFamily=Arial
FontSize=20
LineSpacing=8
Width=192
Height=64
MarginTop=16
MarginBottom=16
MarginLeft=8
MarginRight=8
'@
    [IO.File]::WriteAllText((Join-Path $fixture ($plugin.BaseName + '.ini')), $ini)

    $txt = 'three pages.txt'
    [IO.File]::WriteAllLines((Join-Path $fixture $txt), @('First', 'Second', 'Third'))
    $pages = @('page000001.bmp', 'page000002.bmp', 'page000003.bmp')
    $listing = Invoke-Runspx 'ansi-list' @($pluginName, $txt, '-ansi')
    $listedPages = @([regex]::Matches($listing, '(?im)page[0-9]+\.bmp(?=[ \t\r]*$)') | ForEach-Object Value)
    if (($listedPages -join ',') -cne ($pages -join ',')) {
        throw "Expected the listing to contain $($pages -join ', '), got $($listedPages -join ', ')"
    }

    $null = [IO.Directory]::CreateDirectory((Join-Path $fixture 'ansi all'))
    $null = Invoke-Runspx 'ansi-all' @($pluginName, $txt, '-ansi', '-e', 'ansi all')
    Assert-Pages 'ansi all' $pages

    $null = [IO.Directory]::CreateDirectory((Join-Path $fixture 'ansi single'))
    $null = Invoke-Runspx 'ansi-single' @($pluginName, $txt, '-ansi', '-e', 'ansi single', $pages[1])
    Assert-Pages 'ansi single' @($pages[1])
    $allPage = Get-Sha256 (Join-Path $fixture "ansi all\$($pages[1])")
    $singlePage = Get-Sha256 (Join-Path $fixture "ansi single\$($pages[1])")
    if ($allPage -ne $singlePage) {
        throw 'The individually extracted page differs from the page in the full extraction'
    }

    # Supplementary-plane characters exercise UTF-16 paths on legacy ANSI code pages.
    $unicode = [char]::ConvertFromUtf32(0x1f642)
    $md = "document $unicode.md"
    $destination = "markdown $unicode"
    $null = [IO.Directory]::CreateDirectory((Join-Path $fixture 'images'))
    $null = [IO.Directory]::CreateDirectory((Join-Path $fixture $destination))
    [IO.File]::WriteAllText((Join-Path $fixture $md), '![sample](images/color.png)')
    [IO.File]::WriteAllLines((Join-Path $fixture "$md.axtxt"), @('[Document]', 'Height=128'))
    $color = [Drawing.Color]::Magenta
    $image = New-Object Drawing.Bitmap 12, 12
    try {
        $graphics = [Drawing.Graphics]::FromImage($image)
        try {
            $graphics.Clear($color)
        } finally {
            $graphics.Dispose()
        }
        $image.Save((Join-Path $fixture 'images\color.png'), [Drawing.Imaging.ImageFormat]::Png)
    } finally {
        $image.Dispose()
    }

    $null = Invoke-Runspx 'unicode-markdown' @($pluginName, $md, '-e', $destination)
    Assert-Pages $destination @($pages[0]) 128
    $page = New-Object Drawing.Bitmap (Join-Path $fixture "$destination\$($pages[0])")
    try {
        $pixels = 0
        for ($y = 0; $y -lt $page.Height; ++$y) {
            for ($x = 0; $x -lt $page.Width; ++$x) {
                if ($page.GetPixel($x, $y).ToArgb() -eq $color.ToArgb()) {
                    ++$pixels
                }
            }
        }
        if ($pixels -ne 144) {
            throw "Expected 144 magenta pixels from the Markdown image, got $pixels"
        }
    } finally {
        $page.Dispose()
    }

    $html = "document $unicode.htm"
    $htmlDestination = "html $unicode"
    $null = [IO.Directory]::CreateDirectory((Join-Path $fixture $htmlDestination))
    [IO.File]::WriteAllText((Join-Path $fixture $html),
        '<!doctype html><link rel="stylesheet" href="print.css"><img src="images/color.png">')
    [IO.File]::WriteAllText((Join-Path $fixture 'print.css'),
        '@media print { img { width: 16px; height: 16px } } @media screen { img { display: none } }')
    [IO.File]::WriteAllLines((Join-Path $fixture "$html.axtxt"), @('[Document]', 'Height=128'))
    $listed = Invoke-Runspx 'unicode-html-list' @($pluginName, $html)
    if ($listed -notmatch '(?im)page000001\.bmp(?=[ \t\r]*$)') { throw 'HTML page was absent from the listing.' }
    $null = Invoke-Runspx 'unicode-html' @($pluginName, $html, '-e', $htmlDestination)
    Assert-Pages $htmlDestination @($pages[0]) 128
    $page = New-Object Drawing.Bitmap (Join-Path $fixture "$htmlDestination\$($pages[0])")
    try {
        if ($page.GetPixel(20, 28).ToArgb() -ne $color.ToArgb()) {
            throw 'HTML extraction did not apply the print stylesheet to the relative image.'
        }
    } finally {
        $page.Dispose()
    }

    $diskTest = Invoke-Runspx 'api-disk' @($pluginName, $txt, '-t', '-srcdisk')
    # Keep -tz after -srcmem to preserve the zero-byte mode. The Unicode comparison
    # in runspx 1.4 dereferences the missing disk entry when the source is NUL.
    $emptyTest = Invoke-Runspx 'api-empty' @($pluginName, $txt, '-srcmem', '-tz', '-ansi')
    if ($diskTest -notmatch '(?m)End test\.[ \t\r]*$' -or
        $emptyTest -notmatch '(?m)End test\.[ \t\r]*$') {
        throw 'runspx API diagnostics did not reach End test.'
    }

    $passed = $true
    Write-Host "PASS ($Architecture): runspx ANSI listing and extraction, Unicode Markdown and HTML images, API diagnostics"
} finally {
    if ($passed) {
        [IO.Directory]::Delete($fixture, $true)
    } else {
        Write-Host "runspx logs and fixtures: $fixture"
    }
}
