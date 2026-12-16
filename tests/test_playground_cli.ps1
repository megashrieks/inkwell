# Exercise the playground's Windows process entry point. Starts only the playground image build.bat
# just linked (tests\capture_cli.ps1). An option that takes a value (--scale) must not hide a later
# --screenshot: release rejects it and debug asks for it first, neither starts the window.
param([ValidateSet('debug','release')][string]$Config = 'debug')
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
. (Join-Path $PSScriptRoot 'capture_cli.ps1')
$case = Join-Path $root ("build\playground-cli-" + [guid]::NewGuid())
$null = New-Item $case -ItemType Directory
try {
    Use-CaptureImage $root $Config playground
    function Invoke-Playground([string]$arguments, [int]$expected) { Invoke-Capture playground $arguments $expected $case }
    Test-CaptureGuard playground $case
    $png = Join-Path $case 'classes.png'
    $report = Join-Path $case 'smoke.txt'
    $smoke = "--smoke `"$report`""
    foreach ($argsText in @("$smoke --scale --timing", "$smoke --scale", "$smoke --scale 1.5x",
                            "$smoke --scale 0", "$smoke --scale -1", "$smoke --scale inf",
                            "$smoke --page --timing", '--smoke --timing')) {
        $errorText = Invoke-Playground $argsText 2
        if ($errorText -notmatch 'usage: playground' -or (Test-Path -LiteralPath $report)) {
            throw "Expected a usage error without starting smoke: $argsText ($errorText)"
        }
    }
    $errorText = Invoke-Playground "$smoke --scale 1.5 --timing" 3
    if ($errorText -notmatch 'capture-only mode refused interactive startup') { throw 'Valid smoke options were rejected.' }
    $prefixes = '--scale ', '--page / ', '--size 800x600 '
    if ($Config -eq 'release') {
        foreach ($prefix in @('') + $prefixes) {
            $errorText = Invoke-Playground "${prefix}--screenshot /classes `"$png`"" 2
            if ($errorText.TrimEnd([char[]]"`r`n") -cne '--screenshot is only in debug builds: use build\debug\playground.exe') {
                throw "Unexpected release diagnostic for '$prefix': $errorText"
            }
            if (Test-Path -LiteralPath $png) { throw 'Release playground wrote a screenshot.' }
        }
        'Playground executable: guarded startup exits 3; release rejects screenshot requests after value options.'
        return
    }
    foreach ($prefix in $prefixes) {
        $errorText = Invoke-Playground "${prefix}--screenshot /classes `"$png`"" 2
        if ($errorText -notmatch '--screenshot must come first' -or (Test-Path -LiteralPath $png)) {
            throw "Misplaced capture after '$prefix': $errorText"
        }
    }
    $errorText = Invoke-Playground "--screenshot /classes `"$png`" --classes --timing" 2
    if ($errorText -notmatch '--classes needs a value' -or (Test-Path -LiteralPath $png)) { throw $errorText }
    $argsHud = "--screenshot /classes `"$png`" --tool hud"
    $null = Invoke-Playground $argsHud 0
    Add-Type -AssemblyName System.Drawing
    $image = [Drawing.Bitmap]::new($png)
    try { $null = $image.GetPixel(0, 0) } finally { $image.Dispose() }
    $first = [BitConverter]::ToString($sha.ComputeHash([IO.File]::ReadAllBytes($png)))
    Remove-Item -LiteralPath $png
    $null = Invoke-Playground $argsHud 0
    $second = [BitConverter]::ToString($sha.ComputeHash([IO.File]::ReadAllBytes($png)))
    if ($first -ne $second) { throw "Untimed /classes HUD captures differ: $first != $second" }
    $null = Invoke-Playground "--screenshot /classes `"$png`" --scale 1.5 --timing --element hud-total" 0
    'Playground executable: guarded startup exits 3; misplaced requests fail; untimed HUD PNGs match; --timing shows the frame total.'
} finally {
    Close-CaptureImages
    Remove-Item -LiteralPath $case -Recurse -Force
}