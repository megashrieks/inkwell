# Benchmark runner: the bench executables (bench\bench_*.cpp and the abstraction tax suite
# bench\tax_*.cpp: one per file, built by "build.bat bench") in release, several runs each,
# compared with the last record of this machine and power source in bench\history.jsonl, with
# sampled flame graphs and Chrome traces on request.
#
#   tools\perf.ps1                          build, run every benchmark 3 times, compare, report
#   tools\perf.ps1 -Filter cascade,paint    only the executables or cases whose name has a word
#   tools\perf.ps1 -NoBuild -Runs 5 -Seconds 2
#   tools\perf.ps1 -Flame                   also a sampled flame graph (.html, .folded, .lines.txt) and
#                                           a Chrome trace of every case, into build\perf\<commit>, with
#                                           an index.html linking them
#   tools\perf.ps1 -Flame -Baseline build\perf\3a7cbeb
#                                           also differential flame graphs against an earlier -Flame
#                                           run (red: slower, blue: faster) and the functions whose
#                                           self time changed most
#   tools\perf.ps1 -Record "label"          append the results to bench\history.jsonl (deliberate
#                                           milestones only, like bench.ps1; with -Flame, the top
#                                           self-time functions of each case go in too)
#   tools\perf.ps1 -Smoke                   each executable once with tiny counts (CI: none may rot)
#   tools\perf.ps1 -Filter tax -Runs 5      the abstraction tax suite (#158): each abstraction against the same
#                                           output written by hand, as ratios (tax_x: abstraction / hand)
#   tools\perf.ps1 -Filter tax -TaxThreshold 1.05
#                                           also fails when a case's tax_x is above 1.05 or its outputs differ
#                                           (off by default: 0)
#   tools\perf.ps1 -History scratch.jsonl   compare with (and -Record into) another history file:
#                                           before/after a merge without touching bench\history.jsonl
#   tools\perf.ps1 -Exclude gpu             leaves out the executables or cases whose name has a word
#   tools\perf.ps1 -Against 3dda039         A/B against another commit: its bench executables are built
#                                           once into build\perf\base-<commit>\ (git archive + build.bat
#                                           bench), then each executable runs alternately with its
#                                           baseline (base, new, new, base, base, new...: ABBA, after an
#                                           unmeasured smoke run of each): both see the same machine
#                                           load, which a shared machine changes between separate runs
#                                           by 2x. Reports new/base per case, counter and heap changes.
#
# Timing: every case reports per run its median and p10 per iteration (the harness picks batch
# sizes and stops when the median is stable). Across runs the script takes the median of each; the
# comparison uses p10, the least disturbed by other work on the machine, and calls a change a
# regression only beyond the noise: max(5%, 3 x the spread of the runs). Work counters (elements
# visited, styles resolved, layout runs, quads...) are deterministic: any change is reported as
# such, whatever the timing says, and a counter that differs between runs is reported as
# nondeterministic. Memory: each case's heap (ours on Windows) with its data alive, compared the
# same way (a change beyond max(5%, 64 KB) is reported).
param([string[]]$Filter = @(), [int]$Runs = 3, [double]$Seconds = 1, [switch]$NoBuild, [switch]$Flame,
      [string]$Baseline = '', [string]$Record = '', [switch]$Smoke, [int]$Hz = 2000, [string]$History = '',
      [string]$Against = '', [string[]]$Exclude = @(), [double]$TaxThreshold = 0)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'benchlog.ps1')
if ($History) { $script:BenchHistory = [IO.Path]::GetFullPath($History) }
$root = $BenchRoot
$onWindows = $IsWindows -or $env:OS -eq 'Windows_NT'
$exeExt = if ($onWindows) { '.exe' } else { '' }
$benchDir = Join-Path $root 'build/release/bench'

if (-not $NoBuild) {
  if ($onWindows) { & $env:ComSpec /c "call `"$root\build.bat`" bench 2>&1" | Out-Host }  # call: keeps the exit code
  else { & sh (Join-Path $root 'build.sh') bench | Out-Host }
  if ($LASTEXITCODE) { throw 'bench build failed' }
}
$exes = @(Get-ChildItem $benchDir -File | Where-Object { ($_.Name -like "bench_*$exeExt" -or $_.Name -like "tax_*$exeExt") -and ($onWindows -or -not $_.Extension) } | Sort-Object Name)
if (-not $exes.Count) { throw "no bench executables in $benchDir (run without -NoBuild)" }
function Matches-Filter([string]$name) {
  foreach ($f in $Exclude) { foreach ($w in ($f -split ',')) { if ($w -and $name -like "*$w*") { return $false } } }
  if (-not $Filter.Count) { return $true }
  foreach ($f in $Filter) { foreach ($w in ($f -split ',')) { if ($w -and $name -like "*$w*") { return $true } } }
  return $false
}
# An executable runs when its name or one of its cases matches; its cases are filtered by the same words.
$selected = @()
foreach ($e in $exes) {
  $cases = @(& $e.FullName --list)
  if ($LASTEXITCODE) { throw "$($e.Name) --list exited with $LASTEXITCODE" }
  $want = @($cases | Where-Object { (Matches-Filter $e.BaseName) -or (Matches-Filter $_) })
  if ($want.Count) { $selected += [pscustomobject]@{ exe = $e; name = $e.BaseName; cases = $want; all = ($want.Count -eq $cases.Count) } }
}
if (-not $selected.Count) { throw "no benchmark matches $($Filter -join ',')" }

if ($Smoke) {
  $failed = 0
  foreach ($s in $selected) {
    $out = & $s.exe.FullName --smoke 2>&1
    if ($LASTEXITCODE) { $failed++; "FAIL $($s.name) (exit $LASTEXITCODE)"; $out | Out-Host } else { "ok   $($s.name) ($($s.cases.Count) cases)" }
  }
  if ($failed) { throw "$failed benchmark executables failed" }
  return
}

function Fmt-Ns($ns) {
  if ($null -eq $ns) { return '-' }
  if ($ns -lt 1e3) { return '{0:N1} ns' -f $ns }
  if ($ns -lt 1e6) { return '{0:N2} us' -f ($ns / 1e3) }
  return '{0:N3} ms' -f ($ns / 1e6)
}

# ---- A/B against another commit's executables, alternating runs
$commit = (git -C $root rev-parse --short HEAD 2>$null)
if ($Against) {
  $baseCommit = (git -C $root rev-parse --short $Against 2>$null)
  if (-not $baseCommit) { throw "unknown commit $Against" }
  $baseDir = Join-Path $root "build/perf/base-$baseCommit"
  $baseBench = Join-Path $baseDir 'src/build/release/bench'
  # Written after a successful build only: a failed or interrupted one is built again next time.
  $baseDone = Join-Path $baseDir 'built'
  if (-not (Test-Path $baseDone)) {
    if (-not $onWindows) { throw '-Against builds the baseline with build.bat (Windows)' }
    Remove-Item -Recurse -Force $baseDir -ErrorAction SilentlyContinue
    New-Item -ItemType Directory -Force (Join-Path $baseDir 'src') | Out-Null
    $zip = Join-Path $baseDir 'src.zip'
    git -C $root archive --format=zip -o $zip $baseCommit
    if ($LASTEXITCODE) { throw "git archive $baseCommit failed" }
    Expand-Archive -Path $zip -DestinationPath (Join-Path $baseDir 'src')
    Remove-Item $zip
    & $env:ComSpec /c "set IW_COMMIT_OVERRIDE=$baseCommit&& call `"$baseDir\src\build.bat`" bench 2>&1" | Out-Host
    # A baseline where some executables do not build (a bug fixed since) still compares the rest:
    # the missing ones report "no baseline".
    if ($LASTEXITCODE) {
      if (-not (Get-ChildItem $baseBench -Filter "bench_*$exeExt" -ErrorAction SilentlyContinue)) { throw "baseline bench build failed ($baseCommit)" }
      Write-Warning "baseline bench build failed in part ($baseCommit): its missing executables have no baseline"
    }
    Set-Content $baseDone $baseCommit
  }
  $abDir = Join-Path $root "build/perf/ab"
  New-Item -ItemType Directory -Force $abDir | Out-Null
  $ab = @{}  # case -> @{ base = records; new = records }
  $abOrder = @()
  $skips = [ordered]@{}
  $sw = [Diagnostics.Stopwatch]::StartNew()
  foreach ($s in $selected) {
    $baseExe = Join-Path $baseBench $s.exe.Name
    if (-not (Test-Path $baseExe)) { Write-Host ("{0,-34} new (no baseline)" -f $s.name); continue }
    $baseCases = @(& $baseExe --list)
    if ($LASTEXITCODE) { throw "$baseExe --list exited with $LASTEXITCODE" }
    $common = @($s.cases | Where-Object { $baseCases -contains $_ })
    if (-not $common.Count) { continue }
    $filterArgs = @('--filter', ($common -join ','))
    # Unmeasured: both executables loaded once (file cache, first-touch pages), so neither side's
    # first run is the cold one.
    foreach ($exe in @($baseExe, $s.exe.FullName)) {
      $out = & $exe @filterArgs --smoke 2>&1
      if ($LASTEXITCODE) { throw "$exe --smoke (warm-up) exited with $LASTEXITCODE`n$($out -join "`n")" }
    }
    for ($r = 0; $r -lt $Runs; $r++) {
      # ABBA: each side goes first in every other round, so a drift in machine state (clocks, other
      # work) does not always favor the same side.
      $sides = if ($r % 2) { @('new', 'base') } else { @('base', 'new') }
      foreach ($v in $sides) {
        $exe = if ($v -eq 'base') { $baseExe } else { $s.exe.FullName }
        $json = Join-Path $abDir "$($s.name).$v.$r.jsonl"
        Remove-Item $json -ErrorAction SilentlyContinue
        & $exe @filterArgs --seconds $Seconds --json $json | Out-Null
        if ($LASTEXITCODE) { throw "$exe exited with $LASTEXITCODE" }
        foreach ($line in Get-Content $json) {
          $rec = $line | ConvertFrom-Json
          if ($rec.skipped) { $skips[$rec.case] = $rec.skipped; continue }
          if (-not $ab.ContainsKey($rec.case)) { $ab[$rec.case] = @{ base = @(); new = @() }; $abOrder += $rec.case }
          $ab[$rec.case][$v] += $rec
        }
      }
    }
    Write-Host ("{0,-34} {1} cases x {2} runs each, alternating ({3:N0} s)" -f $s.name, $common.Count, $Runs, $sw.Elapsed.TotalSeconds)
  }
  $slower = 0
  $rows = foreach ($c in $abOrder) {
    $b = $ab[$c].base; $n = $ab[$c].new
    if (-not $b.Count -or -not $n.Count) { continue }
    # p10 per run (the least disturbed by other work), the best run of each side: on a shared
    # machine other work only ever adds time, so the quietest run is the closest to the code's own.
    # Noise: how far the median run is from the best one, on the noisier side.
    $bv = @($b | ForEach-Object { $_.ns.p10 }); $nv = @($n | ForEach-Object { $_.ns.p10 })
    $bm = ($bv | Measure-Object -Minimum).Minimum; $nm = ($nv | Measure-Object -Minimum).Minimum
    $noise = 0
    if ($bm -gt 0 -and $nm -gt 0) { $noise = [math]::Max(((Get-Median $bv) - $bm) / $bm, ((Get-Median $nv) - $nm) / $nm) }
    $d = if ($bm) { ($nm - $bm) / $bm } else { 0 }
    $tol = [math]::Max(0.05, 3 * $noise)
    $verdict = if ($d -gt $tol) { $slower++; 'SLOWER' } elseif ($d -lt -$tol) { 'faster' } else { '' }
    $notes = @()
    foreach ($k in $n[0].counters.PSObject.Properties.Name) {
      if ($k -like '*_ns') { continue }
      $bvK = @($b | ForEach-Object { if ($null -ne $_.counters) { $_.counters.$k } } | Where-Object { $null -ne $_ } | ForEach-Object { [double]$_ })
      $nvK = @($n | ForEach-Object { if ($null -ne $_.counters) { $_.counters.$k } } | Where-Object { $null -ne $_ } | ForEach-Object { [double]$_ })
      $o = Get-Median $bvK; $x = Get-Median $nvK
      if ($null -ne $o -and $null -ne $x -and [math]::Abs($o - $x) -gt 1e-3 * [math]::Max(1, [math]::Abs($o))) { $notes += ('{0} {1}->{2}' -f $k, (Round-Metric $o 3), (Round-Metric $x 3)) }
    }
    $ba = Get-Median @($b | ForEach-Object { $_.allocs }); $na = Get-Median @($n | ForEach-Object { $_.allocs })
    if ($na -gt $ba + 1e-3) { $notes += ('allocs {0}->{1}' -f (Round-Metric $ba 3), (Round-Metric $na 3)) }
    $bh = Get-Median @($b | ForEach-Object { if ($_.mem) { [double]$_.mem.heap } else { 0 } })
    $nh = Get-Median @($n | ForEach-Object { if ($_.mem) { [double]$_.mem.heap } else { 0 } })
    if ($bh -gt 0 -and [math]::Abs($nh - $bh) -gt [math]::Max(0.05 * $bh, 65536)) { $notes += ('heap {0:N2}->{1:N2} MB' -f ($bh / 1MB), ($nh / 1MB)) }
    [pscustomobject][ordered]@{ case = $c; base = Fmt-Ns $bm; new = Fmt-Ns $nm; change = '{0:+0.0;-0.0}%' -f (100 * $d)
      noise = '{0:N1}%' -f (100 * $noise); verdict = $verdict; notes = $notes -join '; ' }
  }
  "`nA/B: $commit against $baseCommit ($Runs alternating runs each; time: p10 per iteration, the best run of each side)"
  $rows | Format-Table -AutoSize | Out-String -Width 400
  foreach ($k in $skips.Keys) { "skipped ${k}: $($skips[$k])" }
  if ($slower) { Write-Warning "$slower cases slower than $baseCommit beyond their noise" }
  return
}

# ---- Runs
$commit = (git -C $root rev-parse --short HEAD 2>$null)
$runDir = Join-Path $root "build/perf/runs"
New-Item -ItemType Directory -Force $runDir | Out-Null
$results = @{}   # case -> list of run records
$skips = [ordered]@{}  # case -> why it did not run here (the executables' skip records)
$order = @()
$sw = [Diagnostics.Stopwatch]::StartNew()
foreach ($s in $selected) {
  $filterArgs = if ($s.all) { @() } else { @('--filter', ($s.cases -join ',')) }
  for ($r = 0; $r -lt $Runs; $r++) {
    $json = Join-Path $runDir "$($s.name).$r.jsonl"
    Remove-Item $json -ErrorAction SilentlyContinue
    & $s.exe.FullName @filterArgs --seconds $Seconds --json $json | Out-Null
    if ($LASTEXITCODE) { throw "$($s.name) exited with $LASTEXITCODE" }
    foreach ($line in Get-Content $json) {
      $rec = $line | ConvertFrom-Json
      if ($rec.skipped) { $skips[$rec.case] = $rec.skipped; continue }  # not run here: kept out of the numbers
      if (-not $results.ContainsKey($rec.case)) { $results[$rec.case] = @(); $order += $rec.case }
      $results[$rec.case] += $rec
    }
  }
  Write-Host ("{0,-34} {1} cases x {2} runs ({3:N0} s)" -f $s.name, $s.cases.Count, $Runs, $sw.Elapsed.TotalSeconds)
}

function Spread($vals) {
  $m = Get-Median $vals
  if (-not $m) { return 0 }
  return (($vals | Measure-Object -Maximum).Maximum - ($vals | Measure-Object -Minimum).Minimum) / $m
}
foreach ($k in $skips.Keys) { "skipped ${k}: $($skips[$k])" }
if (-not $order.Count) { 'no case ran here (all skipped)'; return }
$summary = [ordered]@{}
foreach ($c in $order) {
  $rs = $results[$c]
  $r0 = $rs[0]
  $p10 = @($rs | ForEach-Object { $_.ns.p10 })
  $med = @($rs | ForEach-Object { $_.ns.median })
  # Counters must repeat exactly between runs (deterministic work); time counters (*_ns) need not.
  $nondet = @()
  foreach ($k in $r0.counters.PSObject.Properties.Name) {
    if ($k -like '*_ns') { continue }
    $vals = @($rs | ForEach-Object { [double]$_.counters.$k })
    if ((($vals | Measure-Object -Maximum).Maximum - ($vals | Measure-Object -Minimum).Minimum) -gt 1e-6 * [math]::Max(1, [math]::Abs($vals[0]))) { $nondet += $k }
  }
  $counters = [ordered]@{}
  foreach ($k in $r0.counters.PSObject.Properties.Name) { $counters[$k] = Round-Metric (Get-Median @($rs | ForEach-Object { [double]$_.counters.$k })) 3 }
  $metrics = [ordered]@{}
  foreach ($k in $r0.metrics.PSObject.Properties.Name) { $metrics[$k] = Round-Metric (Get-Median @($rs | ForEach-Object { [double]$_.metrics.$k })) 3 }
  $summary[$c] = [ordered]@{
    bench = $r0.bench
    ns_p10 = Round-Metric (Get-Median $p10) 1
    ns_median = Round-Metric (Get-Median $med) 1
    ns_mean = Round-Metric (Get-Median @($rs | ForEach-Object { $_.ns.mean })) 1
    noise = Round-Metric ([math]::Max((Spread $p10), (Get-Median @($rs | ForEach-Object { $_.noise })))) 4
    allocs = Round-Metric (Get-Median @($rs | ForEach-Object { $_.allocs })) 3
    heap = [long](Get-Median @($rs | ForEach-Object { if ($_.mem) { [double]$_.mem.heap } else { 0 } }))
    private_ws = [long](Get-Median @($rs | ForEach-Object { if ($_.mem) { [double]$_.mem.private_ws } else { 0 } }))
    counters = $counters
    metrics = $metrics
    nondeterministic = $nondet
  }
}

# ---- Comparison with the last record of this machine and power source
$host_ = $results[$order[0]][0].host
$cpu = $results[$order[0]][0].cpu
$power = $results[$order[0]][0].power
$last = @{}
if (Test-Path $BenchHistory) {
  foreach ($line in Get-Content $BenchHistory) {
    if (-not $line.Trim()) { continue }
    $h = $line | ConvertFrom-Json
    if ($h.tool -ne 'perf' -or $h.machine.host -ne $host_ -or $h.machine.cpu -ne $cpu -or $h.machine.power -ne $power) { continue }
    $last[$h.config] = $h  # the latest wins
  }
}
$regressions = 0
$rows = foreach ($c in $order) {
  $s = $summary[$c]
  $prev = $last[$c]
  $delta = ''
  $verdict = ''
  $work = @()
  if ($prev) {
    $old = [double]$prev.metrics.ns_p10
    $tol = [math]::Max(0.05, 3 * [math]::Max([double]$s.noise, [double]$prev.metrics.noise))
    if ($old -gt 0) {
      $d = ($s.ns_p10 - $old) / $old
      $delta = '{0:+0.0;-0.0}%' -f ($d * 100)
      if ($d -gt $tol) { $verdict = 'SLOWER'; $regressions++ } elseif ($d -lt -$tol) { $verdict = 'faster' }
    }
    foreach ($k in $s.counters.Keys) {
      if ($k -like '*_ns') { continue }
      $o = $prev.metrics.counters.$k
      if ($null -ne $o -and [math]::Abs([double]$o - [double]$s.counters[$k]) -gt 1e-6 * [math]::Max(1, [math]::Abs([double]$o))) {
        $work += "$k $o->$($s.counters[$k])"
      }
    }
    if ($prev.metrics.allocs -lt $s.allocs) { $work += "allocs $($prev.metrics.allocs)->$($s.allocs)" }
    $oh = [double]$prev.metrics.heap
    if ($oh -gt 0 -and [math]::Abs($s.heap - $oh) -gt [math]::Max(0.05 * $oh, 65536)) {
      $work += 'heap {0:N2}->{1:N2} MB ({2:+0.0;-0.0}%)' -f ($oh / 1MB), ($s.heap / 1MB), (100 * ($s.heap - $oh) / $oh)
    }
  }
  if ($work.Count -and -not $verdict) { $verdict = 'work changed' }
  [pscustomobject][ordered]@{
    case = $c; p10 = Fmt-Ns $s.ns_p10; median = Fmt-Ns $s.ns_median; noise = '{0:N1}%' -f (100 * $s.noise)
    calling_thread_allocs = $s.allocs; heap = '{0:N2} MB' -f ($s.heap / 1MB); vs_last = $delta; verdict = $verdict
    notes = (@($work) + @($s.nondeterministic | ForEach-Object { "nondeterministic $_" })) -join '; '
  }
}
"`nBenchmarks ($Runs runs each, $commit, $cpu, power $power); time = p10 per iteration across runs"
$rows | Format-Table -AutoSize | Out-String -Width 400

# The overhead suite: UI stack against the direct path per scene and interaction.
$over = @($order | Where-Object { $_ -like 'overhead_*' })
if ($over.Count) {
  "Overhead suite: the UI stack (input + render + style + layout + paint) against the direct path (the same draw list"
  "from precomputed quads); the backend (offscreen GPU) is the same for both. us per frame (ui: median; stages and"
  "other: means)."
  $ot = foreach ($c in $over) {
    $s = $summary[$c]; $k = $s.counters; $m = $s.metrics
    # Stage times: the timed frames after the measured ones (stage_*_ns metrics), else the counters.
    $st = if ($null -ne $m.stage_total_ns) {
      @{ total = $m.stage_total_ns; input = [double]$m.stage_input_ns; render = $m.stage_render_ns; style = $m.stage_style_ns
         layout = $m.stage_layout_ns; paint = $m.stage_paint_ns }
    } else {
      @{ total = $s.ns_mean; input = 0; render = $k.render_ns; style = $k.style_ns; layout = $k.layout_ns; paint = $k.paint_ns }
    }
    [pscustomobject][ordered]@{
      case = $c -replace '^overhead_', ''
      ui = '{0:N2}' -f ($s.ns_median / 1e3); input = '{0:N2}' -f ($st.input / 1e3)
      render = '{0:N2}' -f ($st.render / 1e3); style = '{0:N2}' -f ($st.style / 1e3)
      layout = '{0:N2}' -f ($st.layout / 1e3); paint = '{0:N2}' -f ($st.paint / 1e3)
      other = '{0:N2}' -f (($st.total - $st.input - $st.render - $st.style - $st.layout - $st.paint) / 1e3)  # means
      direct = '{0:N3}' -f ($m.direct_ns / 1e3); x = '{0:N0}' -f $m.overhead_x
      submit = '{0:N2}' -f ($m.submit_ns / 1e3); e2e_x = '{0:N1}' -f $m.end_to_end_x
      quads = $m.frame_quads; same = $m.identical
    }
  }
  $ot | Format-Table -AutoSize | Out-String -Width 400
}

# The abstraction tax suite (#158): each abstraction against the same output written by hand.
$taxCases = @($order | Where-Object { $_ -like 'tax_*' -and $null -ne $summary[$_].metrics.tax_x })
$taxFailed = @()
if ($taxCases.Count) {
  "Abstraction tax (#158): abstraction / hand-written, both sides alternating in each run. tax_x: median of the runs'"
  "median ratios; p10..p90: the spread of one run's per-sample ratios; extra calling-thread allocs per iteration; bytes_x: memory"
  "kept for the workload (where it applies); same: identical outputs. Target: tax_x <= 1.05, 0 extra allocs, same 1."
  $tt = foreach ($c in $taxCases) {
    $s = $summary[$c]; $m = $s.metrics
    $over = $TaxThreshold -gt 0 -and ([double]$m.tax_x -gt $TaxThreshold -or $m.identical -ne 1)
    if ($over) { $taxFailed += $c }
    [pscustomobject][ordered]@{
      case = $c -replace '^tax_', ''; tax_x = '{0:N2}' -f $m.tax_x; 'p10..p90' = '{0:N2}..{1:N2}' -f $m.tax_p10, $m.tax_p90
      abstraction = Fmt-Ns $s.ns_median; hand = Fmt-Ns $m.hand_ns; extra_allocs = $m.extra_allocs
      bytes_x = if ($null -ne $m.bytes_x) { '{0:N2}' -f $m.bytes_x } else { '' }; same = $m.identical
      verdict = if ($over) { 'OVER' } else { '' }
    }
  }
  $tt | Format-Table -AutoSize | Out-String -Width 400
}

# ---- Flame graphs and traces
$flameDir = ''
if ($Flame) {
  $tag = if ((git -C $root status --porcelain -- . ':!bench/history.jsonl' 2>$null)) { "$commit-dirty" } else { $commit }
  $flameDir = Join-Path $root "build/perf/$tag"
  New-Item -ItemType Directory -Force $flameDir | Out-Null
  Remove-Item (Join-Path $flameDir 'sampled.jsonl') -ErrorAction SilentlyContinue  # appended to by every executable below
  foreach ($s in $selected) {
    $filterArgs = if ($s.all) { @() } else { @('--filter', ($s.cases -join ',')) }
    $base = Join-Path $flameDir $s.name
    & $s.exe.FullName @filterArgs --seconds ([math]::Max($Seconds, 1)) --hz $Hz --sample $base --profile "$base.trace.json" --json (Join-Path $flameDir 'sampled.jsonl') | Out-Null
    if ($LASTEXITCODE) { throw "$($s.name) exited with $LASTEXITCODE (sampling)" }
  }
  $flameExe = Join-Path $benchDir "flame$exeExt"
  $index = @('<!doctype html><meta charset="utf-8"><title>inkwell perf ' + $tag + '</title>',
             '<style>body{font:13px system-ui,sans-serif;margin:16px}td,th{padding:2px 10px;text-align:left}th{border-bottom:1px solid #ccc}code{font-size:12px}</style>',
             "<h1>inkwell benchmarks: $tag</h1><p>$cpu, power $power. Flame graphs: sampled stacks of the measured iterations; traces: profiler zones (open in ui.perfetto.dev or edge://tracing).</p>",
             '<table><tr><th>case</th><th>p10</th><th>flame graph</th><th>trace</th><th>diff</th><th>top self time</th></tr>')
  $topSelf = @{}
  $diffReport = @()
  foreach ($line in Get-Content (Join-Path $flameDir 'sampled.jsonl')) {
    $rec = $line | ConvertFrom-Json
    if ($rec.skipped) { continue }
    $topSelf[$rec.case] = $rec.top_self
  }
  foreach ($c in $order) {
    $s = $summary[$c]
    $exeName = $s.bench
    $many = ($selected | Where-Object { $_.name -eq $exeName }).cases.Count -gt 1
    $stem = if ($many) { "$exeName.$c" } else { $exeName }
    $html = "$stem.html"; $trace = if ($many) { "$exeName.trace.$c.json" } else { "$exeName.trace.json" }
    $diffCell = ''
    if ($Baseline) {
      $bf = Join-Path $Baseline "$stem.folded"
      $nf = Join-Path $flameDir "$stem.folded"
      if ((Test-Path $bf) -and (Test-Path $nf)) {
        & $flameExe diff $bf $nf (Join-Path $flameDir "$stem.diff.html") "$c`: $(Split-Path $Baseline -Leaf) -> $tag" | Out-Null
        if ($LASTEXITCODE) { throw "flame diff failed for $c (exit $LASTEXITCODE)" }
        $diffCell = "<a href=`"$stem.diff.html`">diff</a>"
        $diffReport += "== $c"
        $topDiff = @(& $flameExe topdiff $bf $nf 8)
        if ($LASTEXITCODE) { throw "flame topdiff failed for $c (exit $LASTEXITCODE)" }
        $diffReport += $topDiff
      }
    }
    $top = ($topSelf[$c] | Select-Object -First 3 | ForEach-Object { '{0} {1}%' -f [System.Net.WebUtility]::HtmlEncode($_[0]), $_[1] }) -join '<br>'
    $index += "<tr><td>$c</td><td>$(Fmt-Ns $s.ns_p10)</td><td><a href=`"$html`">flame</a></td><td><a href=`"$trace`">trace</a></td><td>$diffCell</td><td><code>$top</code></td></tr>"
  }
  $index += '</table>'
  Set-Content (Join-Path $flameDir 'index.html') $index
  if ($diffReport.Count) { Set-Content (Join-Path $flameDir 'diff.txt') $diffReport; "Self time changes against $Baseline (per iteration):"; $diffReport | Out-Host }
  "Flame graphs, traces and index: $(Join-Path $flameDir 'index.html')"
}

# ---- Record
if ($Record) {
  $ctx = if ($onWindows) { Get-BenchContext } else {
    [ordered]@{ date = (Get-Date).ToString('yyyy-MM-ddTHH:mm:sszzz'); commit = $commit
      dirty = [bool](git -C $root status --porcelain -- . ':!bench/history.jsonl' 2>$null)
      machine = [ordered]@{ host = $host_ } }
  }
  # The executables' own view of the machine is what comparisons match on.
  $ctx.machine.host = $host_
  $ctx.machine['cpu'] = $cpu
  $ctx.machine.power = $power
  foreach ($c in $order) {
    $s = $summary[$c]
    $m = [ordered]@{ ns_p10 = $s.ns_p10; ns_median = $s.ns_median; noise = $s.noise; alloc_scope = 'calling_thread'; allocs = $s.allocs; heap = $s.heap; private_ws = $s.private_ws
                     counters = $s.counters; metrics = $s.metrics }
    if ($Flame -and $topSelf[$c]) { $m.top_self = @($topSelf[$c] | Select-Object -First 5) }
    Add-BenchRecord $ctx $Record 'perf' $s.bench $c $Runs $m | Out-Null
  }
  "recorded $($order.Count) cases -> $BenchHistory ($Record)"
}
if ($regressions) { Write-Warning "$regressions cases slower than the last record beyond their noise" }
if ($taxFailed.Count) { throw "$($taxFailed.Count) tax cases above -TaxThreshold $TaxThreshold or with different outputs: $($taxFailed -join ', ')" }
