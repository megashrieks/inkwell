# Compare one route on two screenshot-capable revisions (or gallery.exe paths).
# tools\shots.ps1 -Before HEAD~1 -After HEAD -Route code-block --mode dark --size 1280x820
param(
    [Parameter(Mandatory)][string]$Before,
    [Parameter(Mandatory)][string]$After,
    [Parameter(Mandatory)][string]$Route,
    [Parameter(ValueFromRemainingArguments)][string[]]$CaptureArgs
)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$name = $Route.TrimStart('/')
if (!$name) { $name = 'overview' }
if ($name -notmatch '^[a-zA-Z0-9_-]+$' -or $name -eq 'all') { throw 'Choose one gallery route, for example -Route code-block.' }
$routeDir = Join-Path $root "build\artifacts\$name"
$null = New-Item -ItemType Directory -Path $routeDir -Force
$out = Join-Path $routeDir ([guid]::NewGuid().ToString('N'))
$null = New-Item -ItemType Directory -Path $out
$flags = $CaptureArgs

function Capture([string]$source, [string]$label) {
    $tree = $null
    try {
        if (Test-Path -LiteralPath $source -PathType Leaf) {
            $exe = (Resolve-Path -LiteralPath $source).Path
            if ([IO.Path]::GetExtension($exe) -ne '.exe') { throw "Expected a gallery.exe path, got '$source'." }
        } else {
            $commit = git -C $root rev-parse --verify --end-of-options "${source}^{commit}" 2>$null
            if ($LASTEXITCODE -ne 0) { throw "'$source' is neither a gallery.exe nor a commit. Check the path or fetch the ref." }
            $scratch = Join-Path $root ('build\shots-' + [guid]::NewGuid().ToString('N'))
            git -C $root worktree add --quiet --detach $scratch $commit
            if ($LASTEXITCODE -ne 0) { throw "Could not create build worktree for '$source'." }
            $tree = $scratch
            $main = Join-Path $tree 'apps\gallery\gallery.cpp'
            if (!(Test-Path -LiteralPath $main) -or !(Select-String -LiteralPath $main -SimpleMatch '--screenshot' -Quiet)) {
                throw "'$source' predates --screenshot. Supply a gallery.exe built with the capture command instead."
            }
            while ((Get-CimInstance Win32_OperatingSystem).FreePhysicalMemory -lt 4MB) { Start-Sleep 30 }
            $log = Join-Path $out "$label-build.log"
            & $env:ComSpec /d /c "call `"$tree\build.bat`" debug > `"$log`" 2>&1"
            if ($LASTEXITCODE -ne 0) { throw "Debug build of '$source' failed. See $log." }
            $exe = Join-Path $tree 'build\debug\gallery.exe'
        }
        # Older GUI binaries ignore unknown flags and enter the interactive event loop.
        if (![Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes($exe)).Contains('--screenshot')) {
            throw "'$exe' lacks --screenshot; use a capture-capable gallery build."
        }
        $dest = Join-Path $out "$label.png"
        if (Test-Path -LiteralPath $dest) { throw "Expected a fresh capture destination: $dest" }
        # Piping waits for a GUI-subsystem executable too, and inherits its diagnostics.
        & $exe --screenshot $Route $dest @flags | Out-Host
        if ($LASTEXITCODE -ne 0) { throw "Capture failed for '$source' (exit $LASTEXITCODE). Check the route and flags." }
        if (!(Test-Path -LiteralPath $dest -PathType Leaf)) {
            throw "'$source' exited successfully but did not create '$dest'. Use a gallery build that implements --screenshot."
        }
    } finally {
        if ($tree) {
            git -C $root worktree remove --force $tree
            if ($LASTEXITCODE -ne 0) { Write-Warning "Remove scratch worktree manually: $tree" }
        }
    }
}

Capture $Before 'before'
Capture $After 'after'

Add-Type -AssemblyName System.Drawing
$format = [Drawing.Imaging.PixelFormat]::Format32bppArgb
$codec = [Drawing.Imaging.ImageFormat]::Png
function Open-Capture([string]$label) {
    $path = Join-Path $out "$label.png"
    $image = $null
    try {
        $image = [Drawing.Image]::FromFile($path)
        if ($image.RawFormat.Guid -ne $codec.Guid) { throw 'unexpected image format' }
        return $image
    } catch {
        if ($image) { $image.Dispose() }
        throw "Cannot decode PNG '$path': $_. Use a capture-capable gallery and reduce --size, --scale or --frames."
    }
}
function Fits-Canvas([long]$width, [long]$height) {
    return $width -le 65535 -and $height -le 65535 -and $width * $height -le 64MB
}
# Normalize to one canvas and compare row-major ARGB words. Absent pixels count as
# changed even when the new pixel is transparent. Avoid GetPixel/SetPixel per pixel.
function Read-Pixels([Drawing.Bitmap]$bitmap) {
    $bounds = [Drawing.Rectangle]::new(0, 0, $bitmap.Width, $bitmap.Height)
    $bits = $bitmap.LockBits($bounds, [Drawing.Imaging.ImageLockMode]::ReadOnly, $format)
    try {
        $pixels = [int[]]::new($bitmap.Width * $bitmap.Height)
        [Runtime.InteropServices.Marshal]::Copy($bits.Scan0, $pixels, 0, $pixels.Length)
        return ,$pixels
    } finally { $bitmap.UnlockBits($bits) }
}

$beforeImage = $afterImage = $side = $diff = $null
try {
    $beforeImage = Open-Capture 'before'
    $afterImage = Open-Capture 'after'
    $bw = $beforeImage.Width; $bh = $beforeImage.Height
    $aw = $afterImage.Width; $ah = $afterImage.Height
    $w = [Math]::Max($bw, $aw); $h = [Math]::Max($bh, $ah)
    $dx = $bw; $dy = 0
    $sw = $bw + $aw; $sh = $h
    if (!(Fits-Canvas $sw $sh)) { $dx = 0; $dy = $bh; $sw = $w; $sh = $bh + $ah }
    if (!(Fits-Canvas $sw $sh)) {
        throw "Cannot combine ${bw}x${bh} and ${aw}x${ah}: each output must fit 65535 px per axis and 64 megapixels. Reduce --size, --scale or --frames."
    }
    # Locking the input pixels actually decodes both images before writing either comparison.
    $left = Read-Pixels $beforeImage
    $right = Read-Pixels $afterImage
    $side = [Drawing.Bitmap]::new($sw, $sh, $format)
    $g = [Drawing.Graphics]::FromImage($side)
    try {
        $g.DrawImageUnscaled($beforeImage, 0, 0)
        $g.DrawImageUnscaled($afterImage, $dx, $dy)
    } finally { $g.Dispose() }
    $side.Save((Join-Path $out 'side-by-side.png'), $codec)

    $marked = [int[]]::new($w * $h)
    $changed = 0
    for ($y = 0; $y -lt $h; $y++) {
        for ($x = 0; $x -lt $w; $x++) {
            $hasLeft = $x -lt $bw -and $y -lt $bh
            $hasRight = $x -lt $aw -and $y -lt $ah
            if ($hasLeft -ne $hasRight -or ($hasLeft -and $left[$y*$bw+$x] -ne $right[$y*$aw+$x])) {
                $marked[$y*$w+$x] = [int]0xffff2080
                $changed++
            } elseif ($hasLeft) {
                $marked[$y*$w+$x] = ($left[$y*$bw+$x] -band 0xffffff) -bor 0x40000000
            }
        }
    }
    $diff = [Drawing.Bitmap]::new($w, $h, $format)
    $bits = $diff.LockBits([Drawing.Rectangle]::new(0,0,$w,$h), [Drawing.Imaging.ImageLockMode]::WriteOnly, $format)
    try { [Runtime.InteropServices.Marshal]::Copy($marked, 0, $bits.Scan0, $marked.Length) }
    finally { $diff.UnlockBits($bits) }
    $diff.Save((Join-Path $out 'diff.png'), $codec)
    Write-Output "$changed changed pixels. Artifacts: $out"
} finally {
    foreach ($bitmap in @($beforeImage,$afterImage,$side,$diff)) { if ($bitmap) { $bitmap.Dispose() } }
}
