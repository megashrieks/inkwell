# Interleaved A/B of the files app: base (695c17a) vs new, release binaries copied to
# build\artifacts\base and build\artifacts\new. Each round runs both, alternating order.
param([int]$Rounds = 5, [string]$Folder = "$env:TEMP\iw-fs-bench\files-100000")
$ErrorActionPreference = 'Stop'
$art = $PSScriptRoot
$out = Join-Path $art 'ab'
New-Item -ItemType Directory -Force $out | Out-Null
for ($r = 0; $r -lt $Rounds; $r++) {
  $order = if ($r % 2) { @('new', 'base') } else { @('base', 'new') }
  foreach ($v in $order) {
    $exe = Join-Path $art "$v\files.exe"
    $json = Join-Path $out "$v-app-$r.json"
    $p = Start-Process -FilePath $exe -ArgumentList @('--fresh', '--bench', $json, '--bench-folder', $Folder) -PassThru -Wait
    "$v app round $r exit $($p.ExitCode)"
    & (Join-Path $art "$v\tests.exe") files_bench_model_100k -v 2>&1 | Out-File -Encoding utf8 (Join-Path $out "$v-model-$r.txt")
  }
}
