# From the worktree: build.bat layer-probe, then tools\d3d11_layer_probe.ps1.
# Generate only a private diagnostic copy: the experiment never changes the shipping shader or backend.
param([switch]$Generate, [string[]]$Variants = @(), [ValidateSet('simple','button')]$Scene = 'simple',
      [ValidateRange(1,100)][int]$Rounds = 6, [string]$Out = 'build\artifacts\layer-probe',
      [ValidateSet('memory','pixels','time')]$Mode = 'memory')
$ErrorActionPreference = 'Stop'
Push-Location (Split-Path $PSScriptRoot -Parent)
try {
  if ($Generate) {
    $src = [IO.File]::ReadAllText((Resolve-Path 'src\gpu\gpu_d3d11.cpp'))
    function Replace-One($from, $to) {
      if ([regex]::Matches($script:src, [regex]::Escape($from)).Count -ne 1) { throw "Renderer changed: $from" }
      $script:src = $script:src.Replace($from,$to)
    }
    Replace-One 'failed(create_texture(1, 1, TexFormat::RGBA8, &dummy[1]), err, "CreateTexture2D")' '(!probe_no_dummy && failed(create_texture(probe_carve ? 256 : 1, probe_carve ? 128 : 1, TexFormat::RGBA8, &dummy[1]), err, "CreateTexture2D"))'
    # A dummy image is never sampled by a non-image quad. Do not bind the scratch RTV as an SRV.
    Replace-One 'batch.image ? tex(batch.image).srv : d->dummy[1].srv' 'batch.image ? tex(batch.image).srv : (probe_carve ? nullptr : d->dummy[1].srv)'
    Replace-One 'none = d->dummy[1].srv' 'none = probe_carve ? nullptr : d->dummy[1].srv'
    Replace-One 'HRESULT hr = device->CreateTexture2D(&td, nullptr, &l.tex);' "if (!probe_native) { td.Format = probe_format; td.MiscFlags = probe_misc; }`n  HRESULT hr = device->CreateTexture2D(&td, nullptr, &l.tex);"
    Replace-One 'for (const DrawStep& step : plan.steps)' "if (probe_at_steps) probe_at_steps();`n    for (const DrawStep& step : plan.steps)"
    [IO.File]::WriteAllText((Join-Path $PWD 'build\release\gen\layer_probe_backend.inc'), $src)
    return
  }
  $exe = (Resolve-Path 'build\release\d3d11_layer_probe.exe').Path
  $null = New-Item -ItemType Directory -Force $Out
  $outPath = (Resolve-Path $Out).Path
  if (!$Variants.Count) {
    $Variants = if ($Mode -eq 'memory' -and $Scene -eq 'simple') {
      'none','group','texture','no-bind','rt-only','sr-only','sr-dynamic','bgra','srgb','r8','shared','tiny','large',
      'rtv','srv','views','bind','clear','draw','draw-bgra','bgra-group','srgb-group','shared-group','carve','carve-none','early-group','handoff','no-dummy','no-dummy-none'
    } else { 'none','group','native','bgra-group','srgb-group','shared-group','carve','carve-none','no-dummy','no-dummy-none' }
  }
  $csv = Join-Path $outPath "$Mode-$Scene.csv"
  if (Test-Path $csv) { throw "Refusing to overwrite $csv; use a fresh -Out directory." }
  function Median($x) {
    $a = @($x | Sort-Object)
    ($a[[int][math]::Floor(($a.Count-1)/2)] + $a[[int][math]::Floor($a.Count/2)]) / 2
  }
  function Wait-BenchWindow {
    while (-not [string]::IsNullOrWhiteSpace($env:IW_BENCH_WINDOW) -and (Test-Path -LiteralPath $env:IW_BENCH_WINDOW)) { Start-Sleep 60 }
  }
  if ($Mode -eq 'pixels') {
    if (-not ('IwLayerDiff' -as [type])) {
      Add-Type 'public static class IwLayerDiff { public static long Count(byte[] a, byte[] b) {
        if (a.Length != b.Length || a.Length != 1920*1230*4) throw new System.Exception("wrong frame length");
        long n=0; for(int i=0;i<a.Length;i+=4) if (a[i]!=b[i] || a[i+1]!=b[i+1] || a[i+2]!=b[i+2] || a[i+3]!=b[i+3]) ++n;
        return n; } }'
    }
    foreach ($s in @($Scene,'nested','damage')) {
      $raw = Join-Path $outPath "frame-$s.rgba"
      try {
        foreach ($v in @('group') + @($Variants | Where-Object { $_ -ne 'group' })) {
          Wait-BenchWindow
          & $exe $v pixels $s $raw
          if ($LASTEXITCODE) { throw "$v $s pixel capture failed" }
          $bytes = [IO.File]::ReadAllBytes($raw)
          if ($v -eq 'group') { $ref = $bytes }
          [pscustomobject]@{scene=$s; variant=$v; pixels=[IwLayerDiff]::Count($ref,$bytes)} |
            Export-Csv $csv -NoTypeInformation -Append
        }
      } finally { Remove-Item $raw -ErrorAction SilentlyContinue }
    }
    return
  }
  if ($Mode -eq 'memory') { & "$PSScriptRoot\memmap.ps1" -ProcessId $PID -Top 0 | Out-Null }
  foreach ($i in 1..$Rounds) {
    $order = $Variants.Clone()
    if (($i % 2) -eq 0) { [array]::Reverse($order) }
    foreach ($v in $order) {
      Wait-BenchWindow
      if ($Mode -eq 'time') {
        $lines = @(& $exe $v time $Scene)
        if ($LASTEXITCODE) { throw "$v timing failed" }
        $a = @($lines | Where-Object { $_ -like 'frame *' })
        $cold = @($lines | Where-Object { $_ -like 'cold *' })
        $batch = @($lines | Where-Object { $_ -like 'batch *' })
        if ($a.Count -ne 64) { throw "$v did not render all frames" }
        if ($batch.Count -ne 8) { throw "$v did not retire all batched frames" }
        [pscustomobject]@{round=$i; variant=$v; retired=Median @($batch | ForEach-Object { [double]($_.Split(' ')[1]) });
          coldCpu=if ($cold) { [double]($cold[0].Split(' ')[1]) };
          coldGpu=if ($cold) { [double]($cold[0].Split(' ')[2]) }; cpu=Median @($a | ForEach-Object { [double]($_.Split(' ')[1]) });
          gpu=Median @($a | ForEach-Object { [double]($_.Split(' ')[2]) })} | Export-Csv $csv -NoTypeInformation -Append
        continue
      }
      $psi = New-Object Diagnostics.ProcessStartInfo $exe,"$v memory $Scene"
      $psi.UseShellExecute = $false
      $psi.CreateNoWindow = $true
      $psi.RedirectStandardOutput = $true
      $p = [Diagnostics.Process]::Start($psi)
      try {
        $watch = [Diagnostics.Stopwatch]::StartNew()
        $ready = $p.StandardOutput.ReadLineAsync()
        if (!$ready.Wait(3500) -or $ready.Result -notlike 'adapter=*') { throw "$v did not initialize before sample" }
        $r = $p.StandardOutput.ReadLineAsync()
        if (!$r.Wait([int][math]::Max(0,3950-$watch.ElapsedMilliseconds)) -or $r.Result -ne 'ready') { throw "$v did not trim before sample" }
        Start-Sleep -Milliseconds ([int][math]::Max(0,4000-$watch.ElapsedMilliseconds))
        $ms = $watch.ElapsedMilliseconds
        $private = ([IwMemMap]::Scan($p.Id) | Measure-Object Priv -Sum).Sum
        if (!$private -or $p.HasExited) { throw "$v four-second scan failed" }
        [pscustomobject]@{round=$i; variant=$v; private=[long]$private; ms=$ms; info=$ready.Result} |
          Export-Csv $csv -NoTypeInformation -Append
      } finally { if (!$p.HasExited) { $p.Kill(); $p.WaitForExit() }; $p.Dispose() }
    }
  }
} finally { Pop-Location }
