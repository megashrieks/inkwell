# Virtual list benchmarks (ui/virtual_list.h): mount (first frame), wheel and scrollbar drag frame
# costs, jumps, heap allocations per frame and memory per row, at 100k and 1M rows of fixed and
# measured heights, recycled and keyed.
#
#   tools\vlist_bench.ps1                     release build, 5 runs, medians
#   tools\vlist_bench.ps1 -Runs 9 -NoBuild
#   tools\vlist_bench.ps1 -Record "label"     also appends the medians to bench\history.jsonl
#
# The numbers come from the release tests' ui_vlist_bench_* cases run with -v (headless Screen: the
# runtime's render, style, layout and paint on the CPU canvas, no window or GPU). Each prints
# "BENCH <config> metric=value ..." lines; a record per config goes to the history.
param([int]$Runs = 5, [switch]$NoBuild, [string]$Record = '')
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'benchlog.ps1')
$root = Split-Path $PSScriptRoot -Parent
$exe = Join-Path $root 'build\release\tests.exe'

if (-not $NoBuild) {
  & $env:ComSpec /c "call `"$root\build.bat`" release 2>&1" | Select-Object -Last 3 | Out-Host
  if ($LASTEXITCODE) { throw 'release build failed' }
}
if (-not (Test-Path $exe)) { throw "$exe not found (run without -NoBuild)" }

$samples = [ordered]@{}  # config -> metric -> list of values
for ($r = 0; $r -lt $Runs; $r++) {
  $out = & $exe ui_vlist_bench -v 2>&1
  if ($LASTEXITCODE) {
    $out | Select-String 'FAIL|expected|left|right' | Out-Host
    throw "ui_vlist_bench failed (run $($r + 1))"
  }
  foreach ($line in $out) {
    if ("$line" -notmatch '^BENCH (\S+) (.*)$') { continue }
    $config = $Matches[1]
    if (-not $samples.Contains($config)) { $samples[$config] = [ordered]@{} }
    foreach ($kv in $Matches[2].Trim() -split '\s+') {
      $k, $v = $kv -split '=', 2
      if (-not $samples[$config].Contains($k)) { $samples[$config][$k] = [System.Collections.Generic.List[double]]::new() }
      $samples[$config][$k].Add([double]::Parse($v, [Globalization.CultureInfo]::InvariantCulture))
    }
  }
}

$context = if ($Record) { Get-BenchContext } else { $null }
foreach ($config in $samples.Keys) {
  $metrics = [ordered]@{}
  foreach ($k in $samples[$config].Keys) { $metrics[$k] = Round-Metric (Get-Median $samples[$config][$k].ToArray()) 4 }
  $text = ($metrics.Keys | ForEach-Object { "$_=$($metrics[$_])" }) -join ' '
  "{0,-20} {1}" -f $config, $text
  if ($Record) { Add-BenchRecord $context $Record 'vlist_bench' 'tests' $config $Runs $metrics }
}
