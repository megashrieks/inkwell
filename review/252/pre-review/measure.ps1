param([ValidateSet('ws','startup','composed','quiet')][string]$Study, [switch]$Resume)
$ErrorActionPreference = 'Stop'
$out = $PSScriptRoot
$root = (Get-Item "$out\..\..\..").FullName
$exe = @{ A = "$out\base\build\release\gallery.exe"; B = "$root\build\release\gallery.exe" }
$launcher = "$root\build\release\launch.exe"
$dlls = 'CoreMessaging.dll','CoreUIComponents.dll','wintypes.dll','CRYPTBASE.dll'
if ($Study -eq 'ws') { & "$root\tools\memmap.ps1" -ProcessId $PID -Top 0 | Out-Null }
function Read-Load {
  [double](Get-Counter '\Processor(_Total)\% Processor Time').CounterSamples.CookedValue
}
function Wait-Load {
  $until = [DateTime]::UtcNow.AddSeconds(24)
  do {
    $value = Read-Load
    if ($value -lt 30 -or [DateTime]::UtcNow -ge $until) { return [math]::Round($value,1) }
    Start-Sleep -Seconds 2
  } while ($true)
}
$rounds = if ($Study -eq 'ws') { 1..6 } else { 0..8 }
$done = @()
if (Test-Path "$out\$Study.csv") {
  if (!$Resume) { throw "Results already exist: $Study.csv" }
  $done = @(Import-Csv "$out\$Study.csv" | ForEach-Object { "$($_.round)/$($_.backend)/$($_.build)" })
}
$deadline = [DateTime]::UtcNow.AddMinutes(22)
foreach ($i in $rounds) {
  $order = if ($i % 2 -eq 1) { 'A','B' } else { 'B','A' }
  $backends = if ($Study -eq 'ws') { 'D3D11','CPU' } else { 'D3D11' }
  foreach ($backend in $backends) { foreach ($b in $order) {
    if ($done -contains "$i/$backend/$b") { continue }
    $row = [ordered]@{round=$i; build=$b; backend=$backend}
    $opt = @{ FilePath=$exe[$b]; PassThru=$true; WindowStyle='Normal' }
    if ($Study -eq 'ws') {
      if ($backend -eq 'CPU') { $opt.ArgumentList = '--cpu' }
      $p = Start-Process @opt
      try {
        Start-Sleep -Seconds 4
        $pages = [IwMemMap]::Scan($p.Id)
        $p.Refresh()
        if (!$p.MainWindowHandle -or !$pages.Count) { throw 'No gallery window or memory sample' }
        $row.privateMiB = ($pages | Measure-Object Priv -Sum).Sum / 1MB
        $row.four = @($p.Modules | Where-Object ModuleName -in $dlls).Count
        $row.d3d = @($p.Modules | Where-Object ModuleName -eq 'd3d11.dll').Count
      } finally {
        if (!$p.HasExited) { $null=$p.CloseMainWindow(); if (!$p.WaitForExit(3500)) { Stop-Process -Id $p.Id } }
        $p.Dispose()
      }
    } elseif ($Study -in 'startup','quiet') {
      $file = "$out\$Study-$b-$i.json"
      $opt.ArgumentList = "--bench `"$file`""
      $row.cpu = if ($i) { Wait-Load } else { Read-Load }
      if ($Study -eq 'quiet' -and $i) {
        while ($row.cpu -ge 30) {
          if ([DateTime]::UtcNow -gt $deadline) { return }
          $row.cpu = Wait-Load
        }
      }
      $p = Start-Process @opt
      try {
        if (!$p.WaitForExit(180000)) { Stop-Process -Id $p.Id; throw 'gallery timed out' }
        if (!(Test-Path $file)) { throw "Missing report; exit $($p.ExitCode)" }
        $j = Get-Content $file -Raw | ConvertFrom-Json
        $t = $j.startup_ms
        if (!$t.process_to_shown -or !$t.activate) { throw 'Missing startup milestone' }
        $row.shown = $t.process_to_shown
        $row.activated = [math]::Round(($t.process_to_shown + $t.activate),3)
        $row.activateStep = $t.activate
        $row.device = $j.backend.name
        $row.exitCode = $p.ExitCode
      } finally { $p.Dispose() }
    } else {
      $row.cpu = if ($i) { Wait-Load } else { Read-Load }
      $observe = if ($Resume) { 4000 } else { 1200 }
      $s = & $launcher $exe[$b] --observe $observe --idle 0 --show 1
      if ($LASTEXITCODE -or $s -notmatch '(?:^|\s)first=(-?[\d.]+)') { throw 'No composed-frame sample' }
      $row.first = [double]$Matches[1]
      if ($row.first -lt 0) { throw 'No composed frame detected' }
    }
    [pscustomobject]$row | Export-Csv "$out\$Study.csv" -NoTypeInformation -Append
  }}
}
