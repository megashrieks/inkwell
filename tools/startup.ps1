# External startup benchmark: launches each app config through launch.exe (DXGI desktop
# duplication, frame-accurate) in alternating rounds and prints medians.
#
#   tools\startup.ps1                         spike normal + maximized, 8 rounds after 1 warmup
#   tools\startup.ps1 -App gallery            the component gallery (apps\gallery) instead
#   tools\startup.ps1 -App files              the file manager (apps\files) opening -Folder (System32; no spaces), normal and
#                                             maximized; with -Reference the reference opens the same folder. -App all: every app
#   tools\startup.ps1 -Reference              add the app specified by -ReferenceExe or IW_REFERENCE_EXE
#   tools\startup.ps1 -Record "label"         append the medians to bench\history.jsonl
#
# Times are ms from just before CreateProcess (launch.cpp documents each one):
#   visible   window visible and uncloaked     first     first composed frame showing the window
#   content   first frame with real content    blank     content - first (window shown empty)
#   settled   last frame that changed          idle      CPU while nothing happens, Mcycles/s
# Round 0 is a warmup (a new binary's first launch includes antivirus scanning) and is excluded.
param([ValidateRange(1, 1000)][int]$Runs = 8, [int]$Observe = 2500, [int]$Idle = 2000, [switch]$NoBuild, [switch]$Reference,
      [string]$Record = '', [string]$Raw = '', [ValidateSet('spike', 'gallery', 'files', 'all')][string]$App = 'spike',
      [string]$Folder = "$env:SystemRoot\System32", [string]$ReferenceExe = $env:IW_REFERENCE_EXE)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'benchlog.ps1')
. (Join-Path $PSScriptRoot 'reference_identity.ps1')
$root = $BenchRoot
$bin = Join-Path $root 'build\release'
$spike = Join-Path $bin 'spike.exe'
$gallery = Join-Path $bin 'gallery.exe'
$files = Join-Path $bin 'files.exe'
$launch = Join-Path $bin 'launch.exe'

if (-not $NoBuild) {
  & $env:ComSpec /c "`"$root\build.bat`" release 2>&1" | Out-Host
  if ($LASTEXITCODE) { throw 'release build failed' }
}
$configs = @()
if ($App -eq 'spike' -or $App -eq 'all') {
  $configs += @{ app = 'spike'; config = 'normal'; exe = $spike; show = 1 }
  $configs += @{ app = 'spike'; config = 'maximized'; exe = $spike; show = 3 }
}
if ($App -eq 'gallery' -or $App -eq 'all') {
  $configs += @{ app = 'gallery'; config = 'normal'; exe = $gallery; show = 1 }
  $configs += @{ app = 'gallery'; config = 'maximized'; exe = $gallery; show = 3 }
}
# The file manager opens the folder without its saved settings (--fresh: the same window every run).
if ($App -eq 'files' -or $App -eq 'all') {
  $configs += @{ app = 'files'; config = 'normal'; exe = $files; show = 1; args = "--fresh $Folder" }
  $configs += @{ app = 'files'; config = 'maximized'; exe = $files; show = 3; args = "--fresh $Folder" }
}
foreach ($f in @($launch) + @($configs | ForEach-Object { $_.exe } | Select-Object -Unique)) {
  if (-not (Test-Path $f)) { throw "$f not found (run without -NoBuild)" }
}
if ($Reference) {
  if ($ReferenceExe -and (Test-Path -LiteralPath $ReferenceExe -PathType Leaf)) {
    $identity = Get-ReferenceIdentity $ReferenceExe
    # Opening the files app's folder when the files app runs (the reference keeps its own window state).
    $refargs = if ($App -eq 'files') { "$Folder" } else { $null }
    $refconfig = if ($App -eq 'files') { 'folder' } else { 'default' }
    $configs += @{ app = $identity.id; config = $refconfig; exe = $ReferenceExe; show = 1; identity = $identity; args = $refargs }
  } else { Write-Warning 'Set -ReferenceExe or IW_REFERENCE_EXE to the reference file manager executable' }
}

$ctx = if ($Record) { Get-BenchContext } else { $null }  # before the runs: the commit being measured
$rows = @()
for ($r = 0; $r -le $Runs; $r++) {
  foreach ($c in $configs) {
    $largs = @('--observe', $Observe, '--idle', $Idle, '--show', $c.show)
    if ($c.args) { $largs += @('--args', $c.args) }
    $out = & $launch $c.exe @largs
    if ($LASTEXITCODE) { throw "launch.exe failed for $($c.app) $($c.config)" }
    $kv = [ordered]@{ app = $c.app; config = $c.config; run = $r }
    if ($c.identity) { $kv.file_version = $c.identity.file_version; $kv.sha256 = $c.identity.sha256 }
    foreach ($f in ($out -split "`t")) { $i = $f.IndexOf('='); if ($i -gt 0) { $kv[$f.Substring(0, $i)] = $f.Substring($i + 1).Trim() } }
    $rows += [pscustomobject]$kv
    Start-Sleep -Milliseconds 300
  }
}
if (-not $Raw) { $Raw = Join-Path $bin 'startup-runs.tsv' }
$rows | ForEach-Object { ($_.PSObject.Properties | ForEach-Object { "$($_.Name)=$($_.Value)" }) -join "`t" } | Set-Content $Raw

# -1 means "never happened" in launch.exe output.
function Num($v) { if ($null -eq $v -or $v -eq '') { return [double]::NaN }; $d = [double]$v; if ($d -lt 0) { [double]::NaN } else { $d } }
function Med($runs, $key) { Get-Median @($runs | ForEach-Object { Num $_.$key }) }

$table = foreach ($c in $configs) {
  $m = @($rows | Where-Object { $_.app -eq $c.app -and $_.config -eq $c.config -and $_.run -gt 0 })
  $content = @($m | ForEach-Object { Num $_.content } | Where-Object { -not [double]::IsNaN($_) })
  $metrics = [ordered]@{
    visible_ms = Round-Metric (Med $m 'vis') 1
    first_frame_ms = Round-Metric (Med $m 'first') 1
    content_ms = Round-Metric (Med $m 'content') 1
    content_min_ms = Round-Metric ($content | Measure-Object -Minimum).Minimum 1
    content_max_ms = Round-Metric ($content | Measure-Object -Maximum).Maximum 1
    blank_ms = Round-Metric (Get-Median @($m | ForEach-Object { (Num $_.content) - (Num $_.first) })) 1
    settled_ms = Round-Metric (Med $m 'settle') 1
    input_idle_ms = Round-Metric (Med $m 'idle') 1
    private_ws_mb = Round-Metric (Med $m 'private_ws_mb') 1
    private_mb = Round-Metric (Med $m 'private_mb') 1
    working_set_mb = Round-Metric (Med $m 'ws_mb') 1
    threads = Med $m 'threads'
    handles = Med $m 'handles'
    gdi_objects = Med $m 'gdi'
    user_objects = Med $m 'user'
    modules = Get-Median @($m | ForEach-Object { @($_.modules -split ',').Count })
    idle_mcycles_per_s = Round-Metric (Med $m 'idle_mcycles_per_s') 2
    idle_cpu_ms_per_s = Round-Metric (Med $m 'idle_cpu_ms_per_s') 2
    client = $m[0].client
  }
  if ($Record) { Add-BenchRecord $ctx $Record 'startup' $c.app $c.config $m.Count $metrics $c.identity | Out-Host }
  $row = [ordered]@{ app = $c.app; config = $c.config }
  foreach ($k in $metrics.Keys) { $row[$k] = $metrics[$k] }
  [pscustomobject]$row
}

"`nExternal startup, ms from CreateProcess (median of rounds 1..$Runs; raw runs in $Raw)"
$table | Format-Table app, config, visible_ms, first_frame_ms, content_ms, blank_ms, settled_ms, private_ws_mb, private_mb,
  threads, modules, idle_mcycles_per_s, client -AutoSize | Out-String -Width 300
foreach ($c in $configs) {
  $m = @($rows | Where-Object { $_.app -eq $c.app -and $_.config -eq $c.config })
  "{0} {1}: content per round (round 0 = warmup): {2}" -f $c.app, $c.config, (($m | ForEach-Object { $_.content }) -join ', ')
}
