# Run after a Windows debug or release build. All fixtures stay under the ignored build directory.
param([ValidateSet('debug','release')][string]$Config = 'debug', [switch]$Benches)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$guard = Join-Path $root "build\$Config\check_names.exe"
$case = Join-Path $root ("build\tool-test-" + [guid]::NewGuid())
New-Item $case -ItemType Directory | Out-Null
Push-Location $case
try {
  $source = Join-Path $root 'tools'
  if ($Benches) {
    $result = Join-Path $case 'starts.jsonl'
    & (Join-Path $root 'build\release\bench\bench_anim.exe') --filter anim_1000_transitions_start --repeat 6 --json $result
    if ($LASTEXITCODE) { throw 'Transition start validation failed' }
    $starts = Get-Content -Raw $result | ConvertFrom-Json
    if ($starts.samples -ne 6 -or $starts.counters.started -ne 2000) { throw 'A transition cancellation was timed as a start' }
    if ($starts.alloc_scope -ne 'calling_thread') { throw 'Allocation scope is missing or misleading' }
  }
  Copy-Item (Join-Path $root '.gitignore') .
  $policy = Get-Content (Join-Path $source 'name_policy.inc')
  foreach ($path in @($policy | ForEach-Object { if ($_ -match '^\s*\{"([^"]+)"') { $Matches[1] } }) | Sort-Object -Unique) {
    New-Item (Split-Path $path -Parent) -ItemType Directory -Force | Out-Null
    Copy-Item (Join-Path $root $path) $path
  }
  function Check-Archive([bool]$clean) {
    $diagnostics = & $guard 2>&1
    if (($LASTEXITCODE -eq 0) -ne $clean) { throw "Unexpected archive result: $diagnostics" }
  }
  Check-Archive $true
  $notice = 'src/ui/theme.h'
  $changed = [IO.File]::ReadAllText((Resolve-Path $notice)).Replace('theme.css and preflight.css', 'theme.css and  preflight.css')
  [IO.File]::WriteAllText((Resolve-Path $notice), $changed)
  Check-Archive $false
  Remove-Item -LiteralPath $notice
  Check-Archive $false
  Copy-Item (Join-Path $root $notice) $notice
  [IO.File]::AppendAllText((Resolve-Path $notice), "`n// Archive-only edit outside the required notice.`n")
  Check-Archive $true
  Copy-Item -LiteralPath (Join-Path $root $notice) -Destination $notice
  $name = 'Lu' + 'cide'
  foreach ($encoding in [Text.Encoding]::Unicode, [Text.Encoding]::BigEndianUnicode) {
    [IO.File]::WriteAllBytes((Join-Path $case 'untracked.txt'), $encoding.GetBytes($name + '2'))
    Check-Archive $false
  }
  Remove-Item untracked.txt
  # Valid TrueType and OpenType CFF binary headers are skipped without UTF-16 fallback, while plain
  # text starting with "OTTO" is still audited.
  $ttf = [byte[]]@(0,1,0,0, 0,1, 0,16, 0,0, 0,0, 0x68,0x65,0x61,0x64, 0,0,0,0, 0,0,0,28, 0,0,0,4) + [Text.Encoding]::BigEndianUnicode.GetBytes($name)
  [IO.File]::WriteAllBytes((Join-Path $case 'font.ttf'), $ttf)
  Check-Archive $true
  $otf = [byte[]]@(0x4f,0x54,0x54,0x4f, 0,1, 0,16, 0,0, 0,0, 0x43,0x46,0x46,0x20, 0,0,0,0, 0,0,0,28, 0,0,0,4) + [Text.Encoding]::BigEndianUnicode.GetBytes($name)
  [IO.File]::WriteAllBytes((Join-Path $case 'font.otf'), $otf)
  Check-Archive $true
  Remove-Item font.ttf, font.otf
  [IO.File]::WriteAllText((Join-Path $case 'otto.txt'), "OTTO notes about $name in plain text`n")
  Check-Archive $false
  Remove-Item otto.txt
  New-Item 'otp_input' -ItemType Directory | Out-Null
  [IO.File]::WriteAllText((Join-Path $case 'otp_input\otp_input.h'), 'vault')
  Check-Archive $true

  . (Join-Path $source 'reference_identity.ps1')
  $a = Get-ReferenceIdentity $guard
  Copy-Item $guard renamed.exe
  $b = Get-ReferenceIdentity (Resolve-Path renamed.exe)
  $c = Get-ReferenceIdentity (Join-Path $root "build\$Config\tests.exe")
  if ($a.id -ne $b.id -or $a.id -eq $c.id -or !$a.file_version -or !$a.sha256) { throw 'Executable identity mismatch' }
  . (Join-Path $source 'benchlog.ps1')
  $BenchHistory = Join-Path $case 'history.jsonl'
  Add-BenchRecord @{} 'test' 'startup' $a.id 'default' 1 @{} $a | Out-Null
  $row = Get-Content $BenchHistory -Raw | ConvertFrom-Json
  if ($row.app -ne $a.id -or $row.executable.sha256 -ne $a.sha256 -or $row.executable.file_version -ne $a.file_version) {
    throw 'Reference record lost its executable identity'
  }

  # A failed gallery can leave a well-formed memory report. It must not reach history.
  New-Item 'build\release' -ItemType Directory -Force | Out-Null
  New-Item 'build\release\gallery.exe' -ItemType File | Out-Null
  New-Item tools -ItemType Directory -Force | Out-Null
  Copy-Item (Join-Path $source 'memmap.ps1') tools
  Copy-Item (Join-Path $source 'benchlog.ps1') tools
  & {
    function Start-Process($FilePath, $ArgumentList, $WindowStyle, [switch]$PassThru) {
      Set-Content -LiteralPath $ArgumentList[1] 'at the last checkpoint: 1 MB private resident, 2 MB commit, 1 MB ours'
      Microsoft.PowerShell.Management\Start-Process $env:ComSpec -ArgumentList '/d /c exit 7' -PassThru -NoNewWindow
    }
    $history = Join-Path $case 'rejected.jsonl'
    try { & .\tools\memmap.ps1 -Scenarios -Record 'test rejection' -History $history; throw 'Accepted rejected gallery' }
    catch { if ($_.Exception.Message -notlike 'gallery default exited 7*') { throw } }
    if (Test-Path $history) { throw 'Recorded rejected gallery' }
  }

  foreach ($file in 'icons.ps1','icon-sketches.txt','icon-aliases.inc') { Copy-Item (Join-Path $source $file) tools }
  & .\tools\icons.ps1
  $generated = 'src/ui/icons_data.inc'
  if ((Get-FileHash $generated).Hash -ne (Get-FileHash (Join-Path $root $generated)).Hash) { throw 'Offline icon rebuild differs' }
  'Archive, encoding, attribution, offline icons and identity regressions passed.'
} finally {
  Pop-Location
  Remove-Item -LiteralPath $case -Recurse -Force
}
