# The build's job runner (build.bat): compiles and links in parallel, each job a background process
# whose output goes to <Out>\jobs\<name>.log and .err and is printed when it finishes.
#   powershell -File tools\build_jobs.ps1 -Out build\release -Tests        tests.exe, only what is stale
#   powershell -File tools\build_jobs.ps1 -Out build\release -All -Tests -Jobs build\release\jobs.txt
#                                                                          the full build: every job
# -Tests adds the tests executable: its translation units (tests\tests.cpp and tests\tests_*.cpp, objects
# in <Out>\units\) and their link into <Out>\tests.exe. The objects of units no longer in tests\ are
# removed with their records. Leave <Out>\tests alone: Windows links <Out>\tests.exe.
# -Jobs lists more jobs, one per line as name|after|command|check, for example
#   gallery-link|inkwell,gallery|"C:\llvm\bin\clang-cl.exe" /nologo ... /Febuild\release\gallery.exe ...|
# after: the jobs (comma separated) that must succeed first. check: runs once the command succeeds.
# One build per output directory at a time (<Out>\build.lock, below); -LockHeld: the caller holds it.
# Up to date (skipped unless -All): a compile (/c, /Fo<obj>, a source) whose object is newer than its
# source, the files it read last time (headers and #embed files: the runner adds clang's -MMD -MF <depfile>,
# so files in the INCLUDE directories are not tracked), build.bat and this script, with the same command;
# a link (/Fe<exe>, no source) whose after jobs were all skipped and whose exe is newer than their outputs
# and than every object on its command line, with the same command. A link waits for the jobs that make
# the objects on its command line (after or not). Other jobs always run. The last command and included files are recorded per output
# (<Out>\jobs\<output's path under Out>.cmd and .deps), so a job is stale when another wrote its output.
# Environment from build.bat: CC, FLAGS (compile), RTFLAGS (the link's driver flags), LFLAGS.
# At most IW_JOBS jobs at a time (default: the processor count, and at most one per 1.5 GB of free
# memory), first the ready one with the longest expected time to the end of the build (its duration plus
# the longest chain of jobs waiting for it); a job starts only while free memory stays above IW_RESERVE_MB
# (default 1024) after its expected peak (this machine's last measured peak working set of that job's
# processes, else 1.5 GB), less what the running jobs may still grow (each one's expected peak less its
# current working set). One job always runs. After a failure no job starts; the build fails once the running
# ones finish, each failed job's log printed.
param([Parameter(Mandatory)][string]$Out, [switch]$All, [switch]$Tests, [string]$Jobs, [switch]$LockHeld)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'build_jobs_lib.ps1')
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root
[Environment]::CurrentDirectory = $root
$cc = $env:CC
$jobDir = Join-Path $Out 'jobs'
New-Item -ItemType Directory -Force $jobDir | Out-Null
# One build per output directory at a time: this runner takes the configuration's build lock (Open-BuildLock,
# <Out>\build.lock), so it waits while build.bat or another runner builds there, and a build waits for it.
# -LockHeld: the caller holds that lock (build.bat, for the whole build), so the runner runs under it.
$lock = $null
if (-not $LockHeld) {
  try { $lock = Open-BuildLock ([IO.Path]::Combine($root, $Out, 'build.lock')) "build_jobs: waiting for another build in $Out" }
  catch { Write-Host "error: $($_.Exception.Message)"; exit 1 }
}
$sw = [Diagnostics.Stopwatch]::StartNew()

function Get-FreeMB { [int]((Get-CimInstance Win32_OperatingSystem -Property FreePhysicalMemory).FreePhysicalMemory / 1KB) }
# The working set of each running job's process tree (clang-cl runs the compiler in a child process when it
# also links), sampled about once a second: the job's current and peak working sets.
$nextSample = 0.0
function Update-TreePeaks($running) {
  $roots = @{}
  foreach ($j in $running.Values) { $roots[$j.Name] = $j.Proc.Id }
  $sums = Measure-Trees @(Get-CimInstance Win32_Process -Property ProcessId, ParentProcessId, WorkingSetSize) $roots
  foreach ($j in $running.Values) {
    if (-not $sums.ContainsKey($j.Name)) { continue }
    $j.Current = [long]$sums[$j.Name]
    $j.Peak = [Math]::Max([long]$j.Peak, [long]$j.Current)
  }
}
$defaultMB = 1536
$maxJobs = if ($env:IW_JOBS) { [int]$env:IW_JOBS }
  else { [Math]::Max(1, [Math]::Min([Environment]::ProcessorCount, [int][Math]::Floor((Get-FreeMB) / $defaultMB))) }
$reserveMB = if ($env:IW_RESERVE_MB) { [int]$env:IW_RESERVE_MB } else { 1024 }
$scriptTicks = [Math]::Max((Get-Item build.bat).LastWriteTimeUtc.Ticks, (Get-Item $PSCommandPath).LastWriteTimeUtc.Ticks)
function Get-Ticks([string]$path) {
  $i = [IO.FileInfo]::new([IO.Path]::Combine($root, $path))
  if ($i.Exists) { $i.LastWriteTimeUtc.Ticks } else { -1 }
}

function New-Job([string]$name, [string[]]$after, [string]$cmdline, [string]$check) {
  $cmdline = $cmdline.Trim()
  if ($cmdline.StartsWith('"')) { $end = $cmdline.IndexOf('"', 1); $file = $cmdline.Substring(1, $end - 1) }
  else { $end = $cmdline.IndexOf(' '); $file = $cmdline.Substring(0, $end) }
  $rest = $cmdline.Substring($end + 1).Trim()
  $obj = if ($rest -match '(?:^|\s)/Fo(\S+\.obj)(?:\s|$)') { $Matches[1] } else { $null }
  $exe = if ($rest -match '(?:^|\s)/Fe(\S+\.exe)(?:\s|$)') { $Matches[1] } else { $null }
  $src = $null
  $tracked = $obj -and $rest -match '(?:^|\s)/c(?:\s|$)' -and
    $rest -match '(?:"([^"]+\.(?:cpp|mm|c))"|(?:^|\s)([^\s"]+\.(?:cpp|mm|c)))(?:\s|$)'
  if ($tracked) { $src = if ($Matches[1]) { $Matches[1] } else { $Matches[2] } }
  $compiles = $rest -match '(?:"[^"]+\.(?:cpp|mm|c)"|(?:^|\s)[^\s"/]+\.(?:cpp|mm|c))(?:\s|$)'
  $inputs = @()
  if ($exe) {
    $inputs = @([regex]::Matches($rest, '(?:^|\s)"?([^\s"/][^\s"]*\.obj)"?(?=\s|$)') | ForEach-Object { $_.Groups[1].Value })
  }
  # Expected peak working set (MB) and duration (s): measured here before, else typical values.
  $expect = $defaultMB; $secs = 60.0
  $stat = Join-Path $jobDir "$name.mem"
  if (Test-Path $stat) {
    $v = @((Get-Content $stat -Raw).Trim() -split '\s+')
    $expect = [int]$v[0]
    if ($v.Count -gt 1) { $secs = [double]::Parse($v[1], [Globalization.CultureInfo]::InvariantCulture) }
  } elseif ($exe -and $after.Count) { $expect = 1024; $secs = 5.0 }
  $output = if ($tracked) { $obj } else { $exe }
  $key = if ($output) { Get-OutputKey $Out $output } else { $name }
  [pscustomobject]@{
    Name = $name; After = $after; CmdLine = $cmdline; File = $file; ArgList = $rest; Check = $check
    Obj = $obj; Exe = $exe; Output = $output; Tracked = [bool]$tracked; Src = $src; Compiles = [bool]$compiles
    Inputs = $inputs
    Log = Join-Path $jobDir "$name.log"; Err = Join-Path $jobDir "$name.err"
    CmdFile = Join-Path $jobDir "$key.cmd"; Deps = Join-Path $jobDir "$key.deps"; DepFile = Join-Path $jobDir "$key.d"
    Expect = $expect; Secs = $secs; Rank = 0.0; State = 'pending'; Skipped = $false
    Proc = $null; Start = 0.0; Peak = [long]0; Current = [long]0
  }
}

$list = [Collections.Generic.List[object]]::new()
if ($Tests) {
  $unitDir = Join-Path $Out 'units'
  New-Item -ItemType Directory -Force $unitDir | Out-Null
  # Link the traced parser first so its copies of shared container templates win.
  $units = @(Get-ChildItem tests\tests.cpp, tests\tests_*.cpp | Sort-Object @{Expression = { $_.BaseName -ne 'tests_markdown_parser' }}, Name)
  Remove-StaleUnits $Out $unitDir $jobDir @($units | ForEach-Object BaseName)
  foreach ($u in $units) {
    $flags = $env:FLAGS
    if ($u.BaseName -eq 'tests_markdown_parser') { $flags += ' /clang:-fsanitize-coverage=trace-pc' }
    $list.Add((New-Job $u.BaseName @() "`"$cc`" $flags /c tests\$($u.Name) /Fo$unitDir\$($u.BaseName).obj" ''))
  }
  $objs = ($units | ForEach-Object { "$unitDir\$($_.BaseName).obj" }) -join ' '
  $list.Add((New-Job 'tests-link' @($units | ForEach-Object BaseName) `
    "`"$cc`" $env:RTFLAGS $objs /Fe$Out\tests.exe $env:LFLAGS /SUBSYSTEM:CONSOLE user32.lib gdi32.lib" ''))
}
if ($Jobs) {
  foreach ($line in [IO.File]::ReadAllLines((Resolve-Path $Jobs))) {
    if (-not $line.Trim()) { continue }
    $parts = $line -split '\|', 4
    if ($parts.Count -lt 3) { throw "build_jobs: expected name|after|command|check in $Jobs, got: $line" }
    $after = @($parts[1] -split ',' | ForEach-Object { $_.Trim() } | Where-Object { $_ })
    $list.Add((New-Job $parts[0].Trim() $after $parts[2] $(if ($parts.Count -gt 3) { $parts[3].Trim() } else { '' })))
  }
}
$byName = @{}
foreach ($j in $list) {
  if ($byName.ContainsKey($j.Name)) { throw "build_jobs: two jobs named $($j.Name)" }
  $byName[$j.Name] = $j
}
foreach ($j in $list) {
  foreach ($a in $j.After) { if (-not $byName.ContainsKey($a)) { throw "build_jobs: job $($j.Name) waits for unknown job $a" } }
}
$producer = @{}
foreach ($j in $list) { if ($j.Output) { $producer[$j.Output.ToLowerInvariant()] = $j.Name } }
foreach ($j in $list) {
  foreach ($i in $j.Inputs) {
    $p = $producer[$i.ToLowerInvariant()]
    if ($p -and $p -ne $j.Name -and $j.After -notcontains $p) { $j.After = @($j.After) + $p }
  }
}


# Rank: a job's expected duration plus the largest rank among the jobs waiting for it.
$waiting = @{}
foreach ($j in $list) { foreach ($a in $j.After) { if (-not $waiting.ContainsKey($a)) { $waiting[$a] = @() }; $waiting[$a] += $j } }
$ranked = @{}
function Set-Rank($j) {
  if ($ranked.ContainsKey($j.Name)) { return $j.Rank }
  $ranked[$j.Name] = $true
  $j.Rank = $j.Secs
  $tail = 0.0
  foreach ($w in @($waiting[$j.Name])) { if ($w) { $tail = [Math]::Max($tail, (Set-Rank $w)) } }
  $j.Rank = $j.Secs + $tail
  $j.Rank
}
foreach ($j in $list) { $null = Set-Rank $j }

function Test-UpToDate($j) {
  if ($All -or -not $j.Output -or -not (Test-Path $j.CmdFile)) { return $false }
  if ([IO.File]::ReadAllText([IO.Path]::Combine($root, $j.CmdFile)) -ne $j.CmdLine) { return $false }
  $t = Get-Ticks $j.Output
  if ($t -lt 0 -or $scriptTicks -gt $t) { return $false }
  if ($j.Tracked) {
    if (-not (Test-Path $j.Deps)) { return $false }
    $s = Get-Ticks $j.Src
    if ($s -lt 0 -or $s -gt $t) { return $false }
    foreach ($f in [IO.File]::ReadAllLines([IO.Path]::Combine($root, $j.Deps))) {
      if (-not $f) { continue }
      $d = Get-Ticks $f
      if ($d -lt 0 -or $d -gt $t) { return $false }
    }
    return $true
  }
  if ($j.Compiles -or -not $j.After.Count) { return $false }
  foreach ($a in $j.After) {
    $d = $byName[$a]
    if (-not $d.Skipped -or -not $d.Output -or (Get-Ticks $d.Output) -gt $t) { return $false }
  }
  foreach ($i in $j.Inputs) {
    $d = Get-Ticks $i
    if ($d -lt 0 -or $d -gt $t) { return $false }
  }
  return $true
}

$pending = [Collections.Generic.List[object]]::new()
foreach ($j in $list) { $pending.Add($j) }
$running = @{}
$failed = [Collections.Generic.List[string]]::new()
$ran = 0
$skipped = 0
while ($true) {
  $changed = $false
  if (-not $failed.Count) {
    $ready = @($pending | Where-Object { $w = $_; -not @($w.After | Where-Object { $byName[$_].State -ne 'done' }).Count } |
      Sort-Object -Property @{ Expression = 'Rank'; Descending = $true })
    foreach ($j in $ready) {
      if (Test-UpToDate $j) {
        $j.State = 'done'; $j.Skipped = $true; $skipped++; $changed = $true
        [void]$pending.Remove($j)
        continue
      }
      if ($running.Count -ge $maxJobs) { break }
      if (-not (Test-Admit (Get-FreeMB) @($running.Values) $j.Expect $reserveMB)) { break }
      [void]$pending.Remove($j)
      Remove-Item -ErrorAction SilentlyContinue $j.CmdFile
      $argList = $j.ArgList
      if ($j.Tracked) {
        Remove-Item -ErrorAction SilentlyContinue $j.Obj, $j.DepFile
        $argList += " /clang:-MMD `"/clang:-MF$($j.DepFile)`""
      }
      try {
        $j.Proc = Start-Process -FilePath $j.File -ArgumentList $argList -NoNewWindow -PassThru `
          -RedirectStandardOutput $j.Log -RedirectStandardError $j.Err
        $null = $j.Proc.Handle  # keeps the exit code readable after the process ends
      } catch {
        $j.State = 'failed'; $failed.Add($j.Name)
        Write-Host "error: job $($j.Name) did not start: $_"
        break
      }
      $j.State = 'running'; $j.Start = $sw.Elapsed.TotalSeconds; $ran++
      $running[$j.Name] = $j
    }
  }
  if ($changed) { continue }
  if (-not $running.Count) {
    if ($failed.Count -or -not $pending.Count) { break }
    throw "build_jobs: no job can start (waiting for each other?): $(($pending | ForEach-Object Name) -join ', ')"
  }
  Start-Sleep -Milliseconds 100
  if ($sw.Elapsed.TotalSeconds -ge $nextSample) {
    try { Update-TreePeaks $running } catch {}
    $nextSample = $sw.Elapsed.TotalSeconds + 1
  }
  foreach ($name in @($running.Keys)) {
    $j = $running[$name]
    $p = $j.Proc
    if (-not $p.HasExited) {
      try { $p.Refresh(); $j.Peak = [Math]::Max([long]$j.Peak, [long]$p.PeakWorkingSet64) } catch {}
      continue
    }
    $p.WaitForExit()
    $running.Remove($name)
    $secs = $sw.Elapsed.TotalSeconds - $j.Start
    $lines = @(Get-Content $j.Log) + @(Get-Content $j.Err)
    $ok = $p.ExitCode -eq 0
    $code = $p.ExitCode
    if ($j.Tracked) {
      $lines = @($lines | Where-Object { $_ })
      $depPath = [IO.Path]::Combine($root, $j.DepFile)
      if ($ok -and [IO.File]::Exists($depPath)) {
        $deps = @(Read-DepFile ([IO.File]::ReadAllText($depPath)) | Sort-Object -Unique)
        [IO.File]::WriteAllLines([IO.Path]::Combine($root, $j.Deps), [string[]]$deps)
      } elseif ($ok) {
        $lines += "error: $($j.DepFile) missing after the compile"
        $ok = $false; $code = 1
      }
      if (-not $ok) { Remove-Item -ErrorAction SilentlyContinue $j.Obj }
    }
    if ($ok -and $j.Check) {
      $lines += @(& $env:ComSpec /c "$($j.Check) 2>&1")
      $code = $LASTEXITCODE
      $ok = $code -eq 0
    }
    if (-not $ok) {
      $j.State = 'failed'
      $failed.Add($name)
      Write-Host "error: job $name failed (exit $code); its log ($($j.Log), $($j.Err)):"
      $lines | Write-Host
      continue
    }
    $j.State = 'done'
    if ($lines.Count) { $lines | Write-Host }
    if ($j.Output) { [IO.File]::WriteAllText([IO.Path]::Combine($root, $j.CmdFile), $j.CmdLine) }
    if ($j.Peak) {
      Set-Content (Join-Path $jobDir "$name.mem") ("{0} {1}" -f [int]($j.Peak / 1MB), [Math]::Round($secs, 1).ToString([Globalization.CultureInfo]::InvariantCulture))
    }
    Write-Host ("  {0,-16} {1,6:N1} s {2,6:N0} MB" -f $name, $secs, ($j.Peak / 1MB))
  }
}
if ($failed.Count) {
  Write-Host "error: failed: $($failed -join ', ')"
  exit 1
}
Write-Host ("{0} jobs run, {1} up to date, in {2:N1} s (at most {3} at a time)" -f $ran, $skipped, $sw.Elapsed.TotalSeconds, $maxJobs)
exit 0
