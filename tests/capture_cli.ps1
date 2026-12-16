# Shared by the executable capture tests (test_gallery_cli.ps1, test_files_cli.ps1, test_editor_cli.ps1); dot-source it.
# They start only the local images build.bat just linked: build.bat passes each image's SHA-256 in
# IW_JUST_LINKED_<APP>_SHA256. Before any launch the image's bytes must match that digest and contain
# the app's versioned capture-only guard, and the image stays read-locked through the runs. Each child
# gets the guard in its environment, so a dispatch miss exits 3 before interactive startup, and a
# redirected profile, so nothing it does can reach the user's settings.
# Never supply digests computed from unknown executables: they would make them trusted.
$sha = [Security.Cryptography.SHA256]::Create()
$images = @{}

function Get-CaptureGuard([string]$app) { "IW_$($app.ToUpperInvariant())_CAPTURE_ONLY_V1" }

function Open-CaptureImage([string]$path, [string]$app, [string]$expected) {
    if ($expected -notmatch '\A[0-9a-f]{64}\z') { throw "No trusted link digest for ${app}; rebuild with build.bat." }
    # A flag string alone is not provenance.
    $lock = [IO.File]::Open($path, 'Open', 'Read', 'Read')
    try {
        $reader = [IO.BinaryReader]::new($lock, [Text.Encoding]::ASCII, $true)
        try { $bytes = $reader.ReadBytes([int]$lock.Length) } finally { $reader.Dispose() }
        if ([BitConverter]::ToString($sha.ComputeHash($bytes)).Replace('-','') -ne $expected) {
            throw "Refusing $app image: does not match the trusted link digest."
        }
        if (![Text.Encoding]::ASCII.GetString($bytes).Contains((Get-CaptureGuard $app) + [char]0)) {
            throw "Refusing $app image: missing the capture-only guard; rebuild with build.bat."
        }
        return $lock
    } catch { $lock.Dispose(); throw }
}

# Verifies and read-locks build\<Config>\<app>.exe; Invoke-Capture starts only images opened here.
function Use-CaptureImage([string]$root, [string]$config, [string]$app) {
    $path = Join-Path $root "build\$config\$app.exe"
    $digest = [Environment]::GetEnvironmentVariable("IW_JUST_LINKED_$($app.ToUpperInvariant())_SHA256")
    $images[$app] = Open-CaptureImage $path $app $digest
}

function Invoke-Capture([string]$app, [string]$arguments, [int]$expected, [string]$case) {
    $info = [Diagnostics.ProcessStartInfo]::new($images[$app].Name, $arguments)
    $info.UseShellExecute = $false
    $info.CreateNoWindow = $true
    $info.WorkingDirectory = $case
    $info.EnvironmentVariables[(Get-CaptureGuard $app)] = '1'
    $profilePath = Join-Path $case 'unused-profile'
    foreach ($key in 'USERPROFILE', 'HOME', 'APPDATA', 'LOCALAPPDATA') { $info.EnvironmentVariables[$key] = $profilePath }
    $info.RedirectStandardError = $true
    $p = [Diagnostics.Process]::Start($info)
    try {
        $stderr = $p.StandardError.ReadToEndAsync()
        # Bound a hang, not screenshot speed.
        if (!$p.WaitForExit(120000)) { $p.Kill(); $p.WaitForExit(); throw "$app did not exit: $arguments" }
        if ($p.ExitCode -ne $expected) { throw "$app returned $($p.ExitCode), expected ${expected}: $($stderr.Result)" }
        if (Test-Path -LiteralPath $profilePath) { throw "$app created a profile or settings directory: $arguments" }
        return $stderr.Result
    } finally { $p.Dispose() }
}

# A dispatch miss under the guard (here an unknown flag) exits 3 with the refusal, before startup.
function Test-CaptureGuard([string]$app, [string]$case) {
    $errorText = Invoke-Capture $app '--misspelled-screenshot' 3 $case
    if ($errorText -notmatch 'capture-only mode refused interactive startup') { throw "Missing $app guard: $errorText" }
}

function Close-CaptureImages {
    foreach ($lock in $images.Values) { $lock.Dispose() }
    $images.Clear()
    $sha.Dispose()
}
