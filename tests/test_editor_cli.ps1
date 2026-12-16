# Exercise the editor's Windows process entry point, not just the in-memory fixture command. Starts
# only the editor image build.bat just linked (tests\capture_cli.ps1).
param([ValidateSet('debug','release')][string]$Config = 'debug')
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
. (Join-Path $PSScriptRoot 'capture_cli.ps1')
$case = Join-Path $root ("build\editor-cli-" + [guid]::NewGuid())
$null = New-Item $case -ItemType Directory
try {
    # Inert data, never a process: even a matching digest and --screenshot string are not a guard.
    $unsupported = Join-Path $case 'unsupported.bin'
    $data = [Text.Encoding]::ASCII.GetBytes('--screenshot')
    [IO.File]::WriteAllBytes($unsupported, $data)
    $digest = [BitConverter]::ToString($sha.ComputeHash($data)).Replace('-','')
    try { (Open-CaptureImage $unsupported editor $digest).Dispose(); throw 'Accepted an unsupported image' }
    catch { if ($_.Exception.Message -notlike '*missing the capture-only guard*') { throw } }
    [IO.File]::AppendAllText($unsupported, (Get-CaptureGuard editor) + [char]0)
    try { (Open-CaptureImage $unsupported editor $digest).Dispose(); throw 'Accepted a substituted image' }
    catch { if ($_.Exception.Message -notlike '*does not match the trusted link digest*') { throw } }
    try { (Open-CaptureImage $unsupported editor '').Dispose(); throw 'Accepted an image without a digest' }
    catch { if ($_.Exception.Message -notlike '*No trusted link digest*') { throw } }

    Use-CaptureImage $root $Config editor
    function Invoke-Editor([string]$arguments, [int]$expected) { Invoke-Capture editor $arguments $expected $case }
    Test-CaptureGuard editor $case
    # --theme and --mode are checked before the guard: bad values exit 2 with a hint, good ones reach it.
    $errorText = Invoke-Editor '--theme dark' 2
    if ($errorText -notmatch 'unknown theme "dark" \(the mode is --mode dark\)') { throw "Old theme flag: $errorText" }
    $errorText = Invoke-Editor '--theme "Graphite Lime"' 2
    if ($errorText -notmatch 'ids are lowercase with hyphens: --theme graphite-lime') { throw "Theme name: $errorText" }
    $errorText = Invoke-Editor '--mode sepia' 2
    if ($errorText -notmatch 'unknown mode "sepia"') { throw "Unknown mode: $errorText" }
    $errorText = Invoke-Editor '--theme graphite-lime --mode dark' 3
    if ($errorText -notmatch 'capture-only mode refused interactive startup') { throw "Theme flags: $errorText" }
    $name = -join [char[]](0x627, 0x644, 0x627, 0x633, 0x645)
    $bad = Join-Path $case 'invalid.png'
    if ($Config -eq 'release') {
        foreach ($prefix in '', '--theme dark ', '--plugins ') {
            $errorText = Invoke-Editor "${prefix}--screenshot /mention `"$bad`"" 2
            if ($errorText.TrimEnd([char[]]"`r`n") -cne '--screenshot is only in debug builds: use build\debug\editor.exe') {
                throw "Unexpected release diagnostic: $errorText"
            }
            if (Test-Path -LiteralPath $bad) { throw 'The release editor wrote a screenshot.' }
        }
        'Editor executable: preflight refused inert images; guarded startup exits 3; bad --theme and --mode values exit 2; release rejects screenshot requests.'
        return
    }

    Add-Type -AssemblyName System.Drawing
    $hashes = foreach ($route in '/', '/mention', '/close', '/outline') {
        $file = if ($route -eq '/') { 'sample' } else { $route.Substring(1) }
        $pair = foreach ($i in 1, 2) {
            $png = Join-Path $case "$file $name $i.png"
            $null = Invoke-Editor "--screenshot $route `"$png`" --size 900x600 --scale 1.25" 0
            $image = [Drawing.Bitmap]::new($png)
            try {
                if ($image.Width -ne 1125 -or $image.Height -ne 750) { throw "Wrong capture dimensions for $route" }
                $null = $image.GetPixel(0, 0)
            } finally { $image.Dispose() }
            [BitConverter]::ToString($sha.ComputeHash([IO.File]::ReadAllBytes($png)))
        }
        if ($pair[0] -ne $pair[1]) { throw "Non-repeatable editor $route capture: $pair" }
        $pair[0]
    }
    if (@($hashes | Select-Object -Unique).Count -ne 4) { throw 'Editor routes rendered the same image' }
    $errorText = Invoke-Editor "--screenshot `"$case`" `"$bad`"" 2
    if ($errorText -notmatch 'choose /, /dirty, /mention' -or (Test-Path -LiteralPath $bad)) { throw "Invalid route: $errorText" }
    $errorText = Invoke-Editor "--theme dark --screenshot / `"$bad`"" 2
    if ($errorText -notmatch '--screenshot must come first' -or (Test-Path -LiteralPath $bad)) {
        throw "Misplaced capture: $errorText"
    }
    $errorText = Invoke-Editor "--screenshot / `"$bad`" --theme dark" 2
    if ($errorText -notmatch 'the mode is --mode dark' -or (Test-Path -LiteralPath $bad)) {
        throw "Bad theme flag: $errorText"
    }
    $palettePng = Join-Path $case 'palette.png'
    $null = Invoke-Editor "--screenshot /palette `"$palettePng`" --size 900x600 --mode light" 0
    $themePng = Join-Path $case 'theme.png'
    $null = Invoke-Editor "--screenshot /theme `"$themePng`" --size 900x600 --theme blue --mode dark" 0
    if ((Get-Item -LiteralPath $palettePng).Length -lt 64 -or (Get-Item -LiteralPath $themePng).Length -lt 64) {
        throw 'Empty palette or theme capture'
    }
    $missing = Join-Path $case 'missing\out.png'
    $errorText = Invoke-Editor "--screenshot / `"$missing`"" 1
    if ($errorText -notmatch 'cannot write' -or (Test-Path -LiteralPath $missing)) { throw "Write failure: $errorText" }
    # An absolute output path beyond MAX_PATH. Checked and removed through \\?\ (Windows PowerShell's
    # own path handling may stop at MAX_PATH).
    $long = Join-Path $case (('a' * 230) + '.png')
    if ($long.Length -le 260) { throw 'The long output path is too short to test MAX_PATH' }
    $null = Invoke-Editor "--screenshot / `"$long`" --size 320x200" 0
    $bytes = [IO.File]::ReadAllBytes('\\?\' + $long)
    if ($bytes.Length -lt 8 -or $bytes[1] -ne 0x50 -or $bytes[2] -ne 0x4E -or $bytes[3] -ne 0x47) { throw 'Long output path: not a PNG' }
    [IO.File]::Delete('\\?\' + $long)
    'Editor executable: preflight refused inert images; guarded startup exits 3; bad --theme and --mode values exit 2; four scaled routes repeat across processes and differ; folder paths, misplaced flags and unwritable outputs fail; a path beyond MAX_PATH works.'
} finally {
    Close-CaptureImages
    Remove-Item -LiteralPath $case -Recurse -Force
}
