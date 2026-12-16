# Exercise Files' Windows process entry point, not just the in-memory fixture command. Starts only the
# Files image build.bat just linked (tests\capture_cli.ps1).
param([ValidateSet('debug','release')][string]$Config = 'debug')
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
. (Join-Path $PSScriptRoot 'capture_cli.ps1')
$case = Join-Path $root ("build\files-cli-" + [guid]::NewGuid())
$null = New-Item $case -ItemType Directory
try {
    # Inert data, never a process: even a matching digest and --screenshot string are not a guard.
    $unsupported = Join-Path $case 'unsupported.bin'
    $data = [Text.Encoding]::ASCII.GetBytes('--screenshot')
    [IO.File]::WriteAllBytes($unsupported, $data)
    $digest = [BitConverter]::ToString($sha.ComputeHash($data)).Replace('-','')
    try { (Open-CaptureImage $unsupported files $digest).Dispose(); throw 'Accepted an unsupported image' }
    catch { if ($_.Exception.Message -notlike '*missing the capture-only guard*') { throw } }
    [IO.File]::AppendAllText($unsupported, (Get-CaptureGuard files) + [char]0)
    try { (Open-CaptureImage $unsupported files $digest).Dispose(); throw 'Accepted a substituted image' }
    catch { if ($_.Exception.Message -notlike '*does not match the trusted link digest*') { throw } }
    try { (Open-CaptureImage $unsupported files '').Dispose(); throw 'Accepted an image without a digest' }
    catch { if ($_.Exception.Message -notlike '*No trusted link digest*') { throw } }

    Use-CaptureImage $root $Config files
    function Invoke-Files([string]$arguments, [int]$expected) { Invoke-Capture files $arguments $expected $case }
    Test-CaptureGuard files $case
    # --theme and --mode are read before the guard: a bad value exits 2 with a hint, good ones reach it.
    $errorText = Invoke-Files '--theme dark' 2
    if ($errorText -notmatch 'unknown theme "dark" \(the mode is --mode dark\)') { throw "Old theme flag: $errorText" }
    $errorText = Invoke-Files '--theme "Graphite Lime"' 2
    if ($errorText -notmatch 'ids are lowercase with hyphens: --theme graphite-lime') { throw "Theme name: $errorText" }
    $errorText = Invoke-Files '--mode sepia' 2
    if ($errorText -notmatch 'unknown mode "sepia"') { throw "Unknown mode: $errorText" }
    $errorText = Invoke-Files '--theme graphite-lime --mode dark' 3
    if ($errorText -notmatch 'capture-only mode refused interactive startup') { throw "Theme flags: $errorText" }
    $name = -join [char[]](0x627, 0x644, 0x627, 0x633, 0x645)
    $bad = Join-Path $case 'invalid.png'
    if ($Config -eq 'release') {
        foreach ($prefix in '', '--size 800x600 ', '--scale ') {
            $errorText = Invoke-Files "${prefix}--screenshot grid `"$bad`"" 2
            if ($errorText.TrimEnd([char[]]"`r`n") -cne '--screenshot is only in debug builds: use build\debug\files.exe') {
                throw "Unexpected release diagnostic: $errorText"
            }
            if (Test-Path -LiteralPath $bad) { throw 'Release Files wrote a screenshot.' }
        }
        'Files executable: preflight refused inert images; guarded startup exits 3; bad --theme and --mode values exit 2; release rejects screenshot requests.'
        return
    }

    Add-Type -AssemblyName System.Drawing
    $hashes = foreach ($route in 'list', 'grid', 'empty', 'palette') {
        $pair = foreach ($i in 1, 2) {
            $png = Join-Path $case "$route $name $i.png"
            $null = Invoke-Files "--screenshot /$route `"$png`" --size 900x600 --scale 1.25" 0
            $image = [Drawing.Bitmap]::new($png)
            try {
                if ($image.Width -ne 1125 -or $image.Height -ne 750) { throw "Wrong capture dimensions for $route" }
                $null = $image.GetPixel(0, 0)
            } finally { $image.Dispose() }
            [BitConverter]::ToString($sha.ComputeHash([IO.File]::ReadAllBytes($png)))
        }
        if ($pair[0] -ne $pair[1]) { throw "Non-repeatable Files $route capture: $pair" }
        $pair[0]
    }
    if (@($hashes | Select-Object -Unique).Count -ne 4) { throw 'Files fixtures rendered the same image' }
    $errorText = Invoke-Files "--screenshot `"$case`" `"$bad`"" 2
    if ($errorText -notmatch 'list, grid, empty, palette or theme' -or (Test-Path -LiteralPath $bad)) { throw "Invalid route: $errorText" }
    $errorText = Invoke-Files "--size 900x600 --screenshot grid `"$bad`"" 2
    if ($errorText -notmatch '--screenshot must come first' -or (Test-Path -LiteralPath $bad)) {
        throw "Misplaced capture: $errorText"
    }
    $missing = Join-Path $case 'missing\out.png'
    $errorText = Invoke-Files "--screenshot list `"$missing`"" 1
    if ($errorText -notmatch 'cannot write' -or (Test-Path -LiteralPath $missing)) { throw "Write failure: $errorText" }
    # An absolute output path beyond MAX_PATH. Checked and removed through \\?\ (Windows PowerShell's
    # own path handling may stop at MAX_PATH).
    $long = Join-Path $case (('a' * 230) + '.png')
    if ($long.Length -le 260) { throw 'The long output path is too short to test MAX_PATH' }
    $null = Invoke-Files "--screenshot list `"$long`" --size 320x200" 0
    $bytes = [IO.File]::ReadAllBytes('\\?\' + $long)
    if ($bytes.Length -lt 8 -or $bytes[1] -ne 0x50 -or $bytes[2] -ne 0x4E -or $bytes[3] -ne 0x47) { throw 'Long output path: not a PNG' }
    [IO.File]::Delete('\\?\' + $long)
    'Files executable: preflight refused inert images; guarded startup exits 3; bad --theme and --mode values exit 2; four scaled fixtures repeat across processes and differ; folder paths, misplaced flags and unwritable outputs fail; a path beyond MAX_PATH works.'
} finally {
    Close-CaptureImages
    Remove-Item -LiteralPath $case -Recurse -Force
}
