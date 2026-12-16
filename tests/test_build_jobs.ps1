# Tests of the build's job runner (tools\build_jobs.ps1) on tiny sources: clang-cl compiles and links
# them with no libraries (/NODEFAULTLIB, the entry point's return value is the exit code).
#   powershell -File tests\test_build_jobs.ps1 [-Out build\jobtest] [-Runner tools\other_runner.ps1]
# Also tests the configuration's build lock (Open-BuildLock): build.bat's wait (tools\build_lock.ps1) and
# the runner's, against a lock held as build.bat holds it (cmd's redirection).
# Each run works in a new directory of its own in -Out (run-<id>) and removes only that one, so -Out
# itself and everything else in it stay.
# clang-cl: %CC% (set by build.bat), else the lookup of build.bat without Visual Studio. -Runner runs
# another version of the runner (beside tools\build_jobs_lib.ps1), for example the one before a fix.
param([string]$Out = 'build\jobtest', [string]$Runner = 'tools\build_jobs.ps1')
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root
[Environment]::CurrentDirectory = $root
$cc = $env:CC
if (-not $cc -and $env:IW_LLVM -and (Test-Path "$env:IW_LLVM\clang-cl.exe")) { $cc = "$env:IW_LLVM\clang-cl.exe" }
if (-not $cc) { $c = Get-Command clang-cl -ErrorAction SilentlyContinue; if ($c) { $cc = $c.Source } }
if (-not $cc) {
  $cc = Get-ChildItem "$env:LOCALAPPDATA\Programs\clang+llvm-*\bin\clang-cl.exe" -ErrorAction SilentlyContinue |
    Select-Object -First 1 -ExpandProperty FullName
}
if (-not $cc) { Write-Host 'error: clang-cl not found (set CC or IW_LLVM)'; exit 1 }
$runner = Join-Path $root $Runner
. (Join-Path $root 'tools\build_jobs_lib.ps1')
$parent = $Out
New-Item -ItemType Directory -Force $parent | Out-Null
do { $Out = Join-Path $parent ('run-' + [Guid]::NewGuid().ToString('N').Substring(0, 12)) } while (Test-Path $Out)
New-Item -ItemType Directory $Out | Out-Null
# A file of the caller's, beside this run's directory, which the run must leave alone.
$sentinel = Join-Path $parent "sentinel-$(Split-Path -Leaf $Out).txt"
[IO.File]::WriteAllText((Join-Path $root $sentinel), 'not the test''s')
New-Item -ItemType Directory -Force "$Out\o" | Out-Null
$script:failures = 0
$script:case = ''

function Check([bool]$ok, [string]$what) {
  if ($ok) { return }
  Write-Host "  FAIL $script:case`: $what"
  $script:failures++
}
function Write-Src([string]$name, [string]$text) {
  $p = Join-Path $root "$Out\$name"
  New-Item -ItemType Directory -Force (Split-Path -Parent $p) | Out-Null
  [IO.File]::WriteAllText($p, $text)
}
# A source whose program exits with $code (plus the first byte of $embed's file when given).
function Write-Main([string]$name, [int]$code, [string]$embed) {
  $data = if ($embed) { "static const unsigned char kData[] = {`n#embed `"$embed`"`n};`n" } else { "static const unsigned char kData[] = {0};`n" }
  Write-Src $name "$data`nint __stdcall start() { return $code + kData[0]; }`n"
}
function Compile([string]$name, [string]$src, [string]$obj) {
  "$name||`"$cc`" /nologo -Wno-c23-extensions /c `"$Out\$src`" /Fo$Out\o\$obj"
}
function Link([string]$name, [string]$after, [string[]]$objs, [string]$exe) {
  $in = ($objs | ForEach-Object { "$Out\o\$_" }) -join ' '
  "$name|$after|`"$cc`" /nologo -fuse-ld=lld $in /Fe$Out\o\$exe /link /NODEFAULTLIB /ENTRY:start /SUBSYSTEM:CONSOLE"
}
# Runs the runner on these job lines; returns its exit code, the jobs run and skipped, and its output.
function Invoke-Jobs([string]$list, [string[]]$lines, [string]$jobOut = "$Out\o") {
  $file = Join-Path $root "$Out\$list.txt"
  [IO.File]::WriteAllLines($file, $lines)
  $text = & powershell -NoProfile -ExecutionPolicy Bypass -File $runner -Out $jobOut -Jobs $file 2>&1 | Out-String
  $r = [pscustomobject]@{ Code = $LASTEXITCODE; Ran = -1; Skipped = -1; Text = $text }
  if ($text -match '(\d+) jobs run, (\d+) up to date') { $r.Ran = [int]$Matches[1]; $r.Skipped = [int]$Matches[2] }
  $r
}
function Get-ExitCode([string]$exe) {
  & (Join-Path $root "$Out\o\$exe")
  $LASTEXITCODE
}

# Two job lists linking the same executable (a custom app and the full build's smoke test): each
# relinks it when the other wrote it last.
$script:case = 'one stamp per output'
Write-Main 'a.cpp' 11 ''
Write-Main 'b.cpp' 22 ''
$a = @((Compile 'a' 'a.cpp' 'a.obj'), (Link 'a-link' 'a' 'a.obj' 'same.exe'))
$b = @((Compile 'b' 'b.cpp' 'b.obj'), (Link 'b-link' 'b' 'b.obj' 'same.exe'))
$r = Invoke-Jobs 'a' $a; Check ($r.Code -eq 0 -and (Get-ExitCode 'same.exe') -eq 11) "first a: $($r.Text)"
$r = Invoke-Jobs 'b' $b; Check ($r.Code -eq 0 -and (Get-ExitCode 'same.exe') -eq 22) "then b: $($r.Text)"
$r = Invoke-Jobs 'a' $a; Check ($r.Code -eq 0 -and (Get-ExitCode 'same.exe') -eq 11) "a again runs a's program: $($r.Text)"
$r = Invoke-Jobs 'a' $a; Check ($r.Ran -eq 0) "a unchanged is up to date: $($r.Text)"

# Prune stale current-layout units only. Keep the legacy directory and its records, or the shell program.
$script:case = 'Remove-StaleUnits'
$p = "$Out\prune"
foreach ($f in 'units\tests.obj', 'units\tests_a.obj', 'units\tests_gone.obj', 'tests\tests_a.obj', 'tests\flags.txt',
    'jobs\units_tests_a.obj.cmd', 'jobs\units_tests_a.obj.deps', 'jobs\tests_a.log', 'jobs\tests_a.mem',
    'jobs\units_tests_gone.obj.cmd', 'jobs\units_tests_gone.obj.deps', 'jobs\units_tests_gone.obj.d',
    'jobs\tests_gone.log', 'jobs\tests_gone.err', 'jobs\tests_gone.mem', 'jobs\tests_tests_a.obj.cmd',
    'jobs\tests_tests_a.obj.deps', 'jobs\gallery.log') {
  Write-Src "prune\$f" 'x'
}
Remove-StaleUnits $p "$p\units" "$p\jobs" @('tests', 'tests_a')
$left = @(Get-ChildItem -Recurse -File $p | ForEach-Object { $_.FullName.Substring((Resolve-Path $p).Path.Length + 1) } | Sort-Object)
$want = @('jobs\gallery.log', 'jobs\tests_a.log', 'jobs\tests_a.mem', 'jobs\units_tests_a.obj.cmd',
  'jobs\units_tests_a.obj.deps', 'jobs\tests_tests_a.obj.cmd', 'jobs\tests_tests_a.obj.deps',
  'tests\flags.txt', 'tests\tests_a.obj', 'units\tests.obj', 'units\tests_a.obj')
Check (($left -join '|') -eq (($want | Sort-Object) -join '|')) "left $($left -join '|')"
Remove-Item -Recurse -Force $p
Write-Src 'prune\tests' 'a program'
Remove-StaleUnits $p "$p\units" "$p\jobs" @('tests')
Check (Test-Path "$p\tests" -PathType Leaf) 'the tests program was removed'

# Reads a file another process may still have open for writing (e.g. a child's redirected stdout).
function Read-SharedText([string]$path) {
  if (-not (Test-Path -LiteralPath $path -PathType Leaf)) { return '' }
  try {
    $fs = [IO.File]::Open($path, [IO.FileMode]::Open, [IO.FileAccess]::Read,
      [IO.FileShare]::ReadWrite -bor [IO.FileShare]::Delete)
    try {
      $sr = [IO.StreamReader]::new($fs)
      try { return $sr.ReadToEnd() } finally { $sr.Dispose() }
    } finally { $fs.Dispose() }
  } catch { return '' }
}
# Terminates a process and its descendant tree so child cmd/ping processes cannot hold open handles to
# redirected logs or temp directories after a timeout or abort.
function Stop-ProcessTree($p) {
  if (-not $p) { return }
  $ErrorActionPreference = 'SilentlyContinue'
  try {
    if (-not $p.HasExited) {
      & taskkill /PID $p.Id /T /F 2>$null | Out-Null
    }
  } catch {}
  try {
    if (-not $p.HasExited) { $p.Kill() }
  } catch {}
  try { $p.WaitForExit() } catch {}
}
function Wait-Bounded($p, [int]$timeoutMs = 30000) {
  if (-not $p) { return -1 }
  if ($p.WaitForExit($timeoutMs)) { return $p.ExitCode }
  Stop-ProcessTree $p
  return -1
}
function Get-Order([string]$log) {
  if (-not (Test-Path -LiteralPath $log -PathType Leaf)) { return '' }
  (@(Get-Content $log | ForEach-Object Trim) -join ' ')
}

# Two runners on one output directory (builds in two terminals) run one at a time: the first holds the
# lock inside its job until the second has written that it is waiting (or exited early without waiting),
# then writes its end so the second runs after it.
$script:case = 'one runner at a time'
$log = Join-Path $root "$Out\order.txt"
$go = Join-Path $root "$Out\go1.txt"
$file1 = Join-Path $root "$Out\lock1.txt"
$file2 = Join-Path $root "$Out\lock2.txt"
[IO.File]::WriteAllLines($file1, @("sleep1||`"$env:ComSpec`" /c `"echo s1>>`"$log`"& (for /l %i in (1,1,60) do @if not exist `"$go`" ping -n 2 127.0.0.1 >nul)& echo e1>>`"$log`"`""))
[IO.File]::WriteAllLines($file2, @("sleep2||`"$env:ComSpec`" /c `"echo s2>>`"$log`"& echo e2>>`"$log`"`""))
$log1 = Join-Path $root "$Out\lock1.log"
$log2 = Join-Path $root "$Out\lock2.log"
$p1 = $null; $p2 = $null; $c1 = -1; $c2 = -1
try {
  $p1 = Start-Process powershell -ArgumentList "-NoProfile -ExecutionPolicy Bypass -File `"$runner`" -Out $Out\lock -Jobs `"$file1`"" `
    -NoNewWindow -PassThru -RedirectStandardOutput $log1 -RedirectStandardError "$log1.err"
  $null = $p1.Handle
  $sw = [Diagnostics.Stopwatch]::StartNew()
  while (-not $p1.HasExited -and $sw.ElapsedMilliseconds -lt 30000 -and (Read-SharedText $log) -notmatch '\bs1\b') {
    Start-Sleep -Milliseconds 25
  }
  $p2 = Start-Process powershell -ArgumentList "-NoProfile -ExecutionPolicy Bypass -File `"$runner`" -Out $Out\lock -Jobs `"$file2`"" `
    -NoNewWindow -PassThru -RedirectStandardOutput $log2 -RedirectStandardError "$log2.err"
  $null = $p2.Handle
  $sw.Restart()
  while (-not $p1.HasExited -and -not $p2.HasExited -and $sw.ElapsedMilliseconds -lt 30000) {
    if (((Read-SharedText $log2) + (Read-SharedText "$log2.err")) -match 'waiting for another build') { break }
    Start-Sleep -Milliseconds 25
  }
} finally {
  [IO.File]::WriteAllText($go, 'go')
  $c1 = Wait-Bounded $p1 30000
  $c2 = Wait-Bounded $p2 30000
}
$order = Get-Order $log
$text2 = (Read-SharedText $log2) + (Read-SharedText "$log2.err")
Check ($c1 -eq 0 -and $c2 -eq 0 -and $text2 -match 'waiting for another build') "runners: $c1 $c2 $text2"
Check ($order -eq 's1 e1 s2 e2' -or $order -eq 's2 e2 s1 e1') "order $order"

# Runs powershell -File $file $arguments, killed after $TimeoutMs (default 30 s); returns its exit code
# (-1 when killed) and output. When -ReleaseOnOutput is set, runs -OnMatch once that pattern appears in
# the child's output while it is still running, then gives it another $AfterMatchTimeoutMs (default
# $TimeoutMs) to finish.
function Invoke-Bounded(
    [string]$file,
    [string]$arguments,
    [string]$ReleaseOnOutput = '',
    [scriptblock]$OnMatch = $null,
    [int]$TimeoutMs = 30000,
    [int]$AfterMatchTimeoutMs = -1) {
  $o = Join-Path $root "$Out\bounded.log"
  Remove-Item -ErrorAction SilentlyContinue $o, "$o.err"
  $p = Start-Process powershell -ArgumentList "-NoProfile -ExecutionPolicy Bypass -File `"$file`" $arguments" `
    -NoNewWindow -PassThru -RedirectStandardOutput $o -RedirectStandardError "$o.err"
  $code = -1
  try {
    $null = $p.Handle
    $sw = [Diagnostics.Stopwatch]::StartNew()
    $matched = $false
    $limit = $TimeoutMs
    while (-not $p.HasExited -and $sw.ElapsedMilliseconds -lt $limit) {
      if ($ReleaseOnOutput -and -not $matched) {
        $cur = (Read-SharedText $o) + (Read-SharedText "$o.err")
        if ($cur -match $ReleaseOnOutput -and -not $p.HasExited) {
          $matched = $true
          if ($OnMatch) { & $OnMatch }
          $sw.Restart()
          if ($AfterMatchTimeoutMs -ge 0) { $limit = $AfterMatchTimeoutMs }
        }
      }
      Start-Sleep -Milliseconds 25
    }
    if ($p.HasExited) { $p.WaitForExit(); $code = $p.ExitCode }
    else { Stop-ProcessTree $p }
  } finally {
    if ($p -and -not $p.HasExited) { Stop-ProcessTree $p }
  }
  [pscustomobject]@{ Code = $code; Text = (Read-SharedText $o) + (Read-SharedText "$o.err") }
}
# Holds the lock $dir\build.lock as build.bat does (cmd's redirection) until Release-Holder signals its
# stdin, then writes "released" to $log just before it lets go. Returns once the lock is held.
function Start-Holder([string]$dir, [string]$log) {
  $flag = Join-Path $dir 'held.txt'
  $lock = Join-Path $dir 'build.lock'
  $psi = [Diagnostics.ProcessStartInfo]::new($env:ComSpec)
  $psi.Arguments = "/c `"9>`"$lock`" (echo held>`"$flag`"& set /p _=& echo released>>`"$log`")`""
  $psi.UseShellExecute = $false
  $psi.RedirectStandardInput = $true
  $psi.CreateNoWindow = $true
  $p = [Diagnostics.Process]::Start($psi)
  $deadline = (Get-Date).AddSeconds(30)
  while (-not (Test-Path $flag) -and -not $p.HasExited -and (Get-Date) -lt $deadline) { Start-Sleep -Milliseconds 20 }
  if (-not (Test-Path $flag) -or $p.HasExited) {
    if (-not $p.HasExited) { Stop-ProcessTree $p }
    throw "Start-Holder: failed to hold $lock"
  }
  $p
}
function Release-Holder($h) {
  if (-not $h) { return }
  try {
    if (-not $h.HasExited) {
      $h.StandardInput.WriteLine('')
      $h.StandardInput.Close()
    }
  } catch {}
  $null = Wait-Bounded $h 30000
}

# build.bat's wait for the lock: it waits while a build holds the lock and fails at once, naming the
# path, when something else is in the way (a directory at the lock's path).
$script:case = 'build lock wait'
$waiter = Join-Path $root 'tools\build_lock.ps1'
$d = Join-Path $root "$Out\held"
New-Item -ItemType Directory -Force $d | Out-Null
$log = Join-Path $d 'order.txt'
$h = Start-Holder $d $log
try {
  $r = Invoke-Bounded $waiter "-Path `"$d\build.lock`"" -ReleaseOnOutput 'waiting for another build' -OnMatch { Release-Holder $h }
  Add-Content $log 'waited'
} finally {
  Release-Holder $h
}
Check ($r.Code -eq 0 -and $r.Text -match 'waiting for another build') "held: $($r.Code) $($r.Text)"
Check ((Get-Order $log) -eq 'released waited') "held: order $(Get-Order $log)"
$d = Join-Path $root "$Out\dirlock"
New-Item -ItemType Directory -Force "$d\build.lock" | Out-Null
$r = Invoke-Bounded $waiter "-Path `"$d\build.lock`""
Check ($r.Code -eq 1 -and $r.Text.Contains("$d\build.lock") -and $r.Text -notmatch 'waiting') "a directory: $($r.Code) $($r.Text)"

# The runner takes the same lock: it waits while a build holds it, runs at once under it when its caller
# holds it (-LockHeld, as build.bat passes), and fails at once, naming it, at a directory.
$script:case = 'runner build lock'
$d = Join-Path $root "$Out\rheld"
New-Item -ItemType Directory -Force $d | Out-Null
$log = Join-Path $d 'order.txt'
$file = Join-Path $d 'jobs.txt'
[IO.File]::WriteAllLines($file, @("stamp||`"$env:ComSpec`" /c `"echo job>>$log`""))
$h = Start-Holder $d $log
try {
  $r = Invoke-Bounded $runner "-Out `"$d`" -Jobs `"$file`"" -ReleaseOnOutput 'waiting for another build' -OnMatch { Release-Holder $h }
} finally {
  Release-Holder $h
}
Check ($r.Code -eq 0 -and $r.Text -match 'waiting for another build') "held: $($r.Code) $($r.Text)"
Check ((Get-Order $log) -eq 'released job') "held: order $(Get-Order $log)"
Remove-Item -ErrorAction SilentlyContinue $log, "$d\held.txt"
$h = Start-Holder $d $log
try {
  $r = Invoke-Bounded $runner "-LockHeld -Out `"$d`" -Jobs `"$file`""
} finally {
  Release-Holder $h
}
Check ($r.Code -eq 0 -and $r.Text -notmatch 'waiting') "held by the caller: $($r.Code) $($r.Text)"
Check ((Get-Order $log) -eq 'job released') "held by the caller: order $(Get-Order $log)"
$d = Join-Path $root "$Out\dirlock"
$log = Join-Path $d 'order.txt'
[IO.File]::WriteAllLines($file, @("stamp||`"$env:ComSpec`" /c `"echo job>>$log`""))
$r = Invoke-Bounded $runner "-Out `"$d`" -Jobs `"$file`""
Check ($r.Code -eq 1 -and $r.Text.Contains("$d\build.lock") -and -not (Test-Path $log)) "a directory: $($r.Code) $($r.Text)"

function Get-TaggedTree([string]$tag) {
  $all = @(Get-CimInstance Win32_Process -Property ProcessId, ParentProcessId, Name, CommandLine)
  $roots = @($all | Where-Object { $_.ProcessId -ne $PID -and $_.CommandLine -and $_.CommandLine.Contains($tag) })
  $seen = @{}
  $queue = [Collections.Generic.Queue[int]]::new()
  foreach ($item in $roots) {
    $seen[[int]$item.ProcessId] = $item
    $queue.Enqueue([int]$item.ProcessId)
  }
  while ($queue.Count -gt 0) {
    $cur = $queue.Dequeue()
    foreach ($proc in $all) {
      $id = [int]$proc.ProcessId
      if ([int]$proc.ParentProcessId -eq $cur -and -not $seen.ContainsKey($id)) {
        $seen[$id] = $proc
        $queue.Enqueue($id)
      }
    }
  }
  @($seen.Values)
}
function Wait-TaggedPing([string]$tag, [int]$timeoutMs = 10000) {
  $sw = [Diagnostics.Stopwatch]::StartNew()
  while ($sw.ElapsedMilliseconds -lt $timeoutMs) {
    $tree = @(Get-TaggedTree $tag)
    if (@($tree | Where-Object { $_.Name -match '^ping' }).Count -gt 0) { return $tree }
    Start-Sleep -Milliseconds 50
  }
  @(Get-TaggedTree $tag)
}
function Get-AliveProcs([object[]]$procs) {
  $alive = @()
  foreach ($pr in $procs) {
    $live = Get-Process -Id ([int]$pr.ProcessId) -ErrorAction SilentlyContinue
    if ($live -and $live.ProcessName -ieq ([IO.Path]::GetFileNameWithoutExtension($pr.Name))) {
      $alive += "$($pr.Name)($($pr.ProcessId))"
    }
  }
  $alive
}

# Timed-out and aborted bounded runs kill their whole process tree so no cmd/ping descendants or open
# log handles survive to fail ReadAllText or Remove-Item cleanup.
$script:case = 'bounded process-tree cleanup'
# 1. Wait-Bounded on a runner job spawning cmd /c ping.
$d = Join-Path $root "$Out\wait_tree"
New-Item -ItemType Directory -Force $d | Out-Null
$tag1 = 'iw_wt_' + [Guid]::NewGuid().ToString('N').Substring(0, 12)
$flag1 = Join-Path $d 'started.txt'
$jobs1 = Join-Path $d 'jobs.txt'
[IO.File]::WriteAllLines($jobs1, @("hang||`"$env:ComSpec`" /c `"set IW_TAG=$tag1& echo go>`"$flag1`"& ping -n 60 127.0.0.1 >nul`""))
$wlog = Join-Path $d 'wait.log'
$wp = $null
$tree1 = @()
$wc = -1
try {
  $wp = Start-Process powershell -ArgumentList "-NoProfile -ExecutionPolicy Bypass -File `"$runner`" -Out `"$d`" -Jobs `"$jobs1`"" `
    -NoNewWindow -PassThru -RedirectStandardOutput $wlog -RedirectStandardError "$wlog.err"
  $null = $wp.Handle
  $wsw = [Diagnostics.Stopwatch]::StartNew()
  while (-not $wp.HasExited -and -not (Test-Path $flag1) -and $wsw.ElapsedMilliseconds -lt 30000) { Start-Sleep -Milliseconds 25 }
  $tree1 = @(Wait-TaggedPing $tag1 10000)
  $wc = Wait-Bounded $wp 250
} finally {
  if ($wp -and -not $wp.HasExited) { Stop-ProcessTree $wp }
}
$alive1 = @(Get-AliveProcs $tree1)
$rmErr1 = ''
try { Remove-Item -Recurse -Force $d -ErrorAction Stop } catch { $rmErr1 = $_.Exception.Message }
Check ($tree1.Count -ge 2) "Wait-Bounded observed descendants: $($tree1.Count)"
Check ($wc -eq -1 -and $alive1.Count -eq 0 -and -not $rmErr1 -and -not (Test-Path $d)) `
  "Wait-Bounded: code=$wc alive=$($alive1 -join ',') rm=$rmErr1"

# 2. Invoke-Bounded timeout on a script spawning cmd /c ping.
$d2 = Join-Path $root "$Out\bounded_timeout"
New-Item -ItemType Directory -Force $d2 | Out-Null
$tag2 = 'iw_bt_' + [Guid]::NewGuid().ToString('N').Substring(0, 12)
$hang2 = Join-Path $d2 'hang.ps1'
$d2Lit = $d2.Replace("'", "''")
[IO.File]::WriteAllText($hang2, "Set-Location -LiteralPath '$d2Lit'`n& `$env:ComSpec /c `"9>held.tmp (set IW_TAG=$tag2& echo tree-ready& ping -n 60 127.0.0.1 >nul)`"`n")
$script:tree2 = @()
$invErr2 = ''
$r2 = $null
try {
  $r2 = Invoke-Bounded $hang2 '' -ReleaseOnOutput 'tree-ready' -OnMatch { $script:tree2 = @(Wait-TaggedPing $tag2 10000) } -AfterMatchTimeoutMs 500
} catch {
  $invErr2 = $_.Exception.Message
}
$alive2 = @(Get-AliveProcs $script:tree2)
$rmErr2 = ''
try {
  Remove-Item -Recurse -Force $d2 -ErrorAction Stop
  Remove-Item -Force (Join-Path $root "$Out\bounded.log"), (Join-Path $root "$Out\bounded.log.err") -ErrorAction Stop
} catch { $rmErr2 = $_.Exception.Message }
Check ($script:tree2.Count -ge 2) "Invoke-Bounded timeout observed descendants: $($script:tree2.Count)"
Check (-not $invErr2 -and $r2 -and $r2.Code -eq -1 -and $r2.Text -match 'tree-ready' -and $alive2.Count -eq 0 -and -not $rmErr2 -and -not (Test-Path $d2)) `
  "Invoke-Bounded timeout: err=$invErr2 code=$($r2.Code) alive=$($alive2 -join ',') rm=$rmErr2"

# 3. Invoke-Bounded exception inside -OnMatch must still stop the child process tree.
$d3 = Join-Path $root "$Out\bounded_throw"
New-Item -ItemType Directory -Force $d3 | Out-Null
$tag3 = 'iw_be_' + [Guid]::NewGuid().ToString('N').Substring(0, 12)
$hang3 = Join-Path $d3 'hang.ps1'
$d3Lit = $d3.Replace("'", "''")
[IO.File]::WriteAllText($hang3, "Set-Location -LiteralPath '$d3Lit'`n& `$env:ComSpec /c `"9>held.tmp (set IW_TAG=$tag3& echo tree-ready& ping -n 60 127.0.0.1 >nul)`"`n")
$script:tree3 = @()
$caught3 = ''
try {
  $null = Invoke-Bounded $hang3 '' -ReleaseOnOutput 'tree-ready' -OnMatch {
    $t = @(Wait-TaggedPing $tag3 10000)
    $parentIds = @($t | Where-Object { $_.CommandLine -and $_.CommandLine.Contains($tag3) } | ForEach-Object { [int]$_.ParentProcessId })
    $parents = @(foreach ($pidVal in $parentIds) {
      $pp = Get-Process -Id $pidVal -ErrorAction SilentlyContinue
      if ($pp) { [pscustomobject]@{ ProcessId = $pp.Id; Name = "$($pp.ProcessName).exe" } }
    })
    $script:tree3 = @($parents + $t)
    throw 'onmatch abort'
  }
} catch {
  $caught3 = $_.Exception.Message
}
$alive3 = @(Get-AliveProcs $script:tree3)
$rmErr3 = ''
try {
  Remove-Item -Recurse -Force $d3 -ErrorAction Stop
  Remove-Item -Force (Join-Path $root "$Out\bounded.log"), (Join-Path $root "$Out\bounded.log.err") -ErrorAction Stop
} catch { $rmErr3 = $_.Exception.Message }
Check ($script:tree3.Count -ge 3) "Invoke-Bounded throw observed tree: $($script:tree3.Count)"
Check ($caught3 -eq 'onmatch abort' -and $alive3.Count -eq 0 -and -not $rmErr3 -and -not (Test-Path $d3)) `
  "Invoke-Bounded throw: caught=$caught3 alive=$($alive3 -join ',') rm=$rmErr3"

# The make-style dependency files of clang (-MMD -MF): escaped spaces, '#' and '$', continuations, and
# a drive letter's colon in the target.
$script:case = 'Read-DepFile'
$got = @(Read-DepFile ('C:\b\x.obj: a.cpp my\ app\m.h \\srv\x\#y.bin \' + "`r`n" + '  c\\\ d.h e$$.h f\\ g.h' + "`n"))
$want = @('a.cpp', 'my app\m.h', '\\srv\x#y.bin', 'c\ d.h', 'e$.h', 'f\', 'g.h')
Check (($got -join '|') -eq ($want -join '|')) "got $($got -join '|')"
Check (@(Read-DepFile 'x.obj:').Count -eq 0) 'no dependencies'

# Working sets past 2 GiB stay exact, and a process that fails to read does not hide other trees.
$script:case = 'Measure-Trees'
$procs = @(
  [pscustomobject]@{ ProcessId = 10; ParentProcessId = 1; WorkingSetSize = [uint64]3221225472 },
  [pscustomobject]@{ ProcessId = 11; ParentProcessId = 10; WorkingSetSize = [uint64]1073741824 },
  [pscustomobject]@{ ProcessId = 'bad'; ParentProcessId = 10; WorkingSetSize = 5 },
  [pscustomobject]@{ ProcessId = 20; ParentProcessId = 1; WorkingSetSize = [uint64]104857600 },
  [pscustomobject]@{ ProcessId = 30; ParentProcessId = 1; WorkingSetSize = [uint64]999 })
$sums = Measure-Trees $procs @{ big = 10; small = 20 }
Check ($sums['big'] -is [long] -and $sums['big'] -eq 4294967296) "big tree: $($sums['big'])"
Check ($sums['small'] -eq 104857600) "small tree: $($sums['small'])"

# A running job's headroom stays reserved while its working set dips: 3072 MB free, a job expecting
# 1536 MB now at 200 MB, a new 1536 MB job and a 1024 MB reserve leave 200 MB, so it waits.
$script:case = 'Test-Admit'
$dipped = @([pscustomobject]@{ Expect = 1536; Current = [long]200MB })
Check (-not (Test-Admit 3072 $dipped 1536 1024)) 'admitted beside a dipped job'
Check (Test-Admit 4400 $dipped 1536 1024) 'refused with room for both peaks'
Check (Test-Admit 3072 @([pscustomobject]@{ Expect = 1536; Current = [long]2000MB }) 1536 1024) 'refused beside a job past its peak'
Check (Test-Admit 100 @() 1536 1024) 'refused with nothing running'

# A compile is stale when a file it embeds (#embed) changed, in a directory with a space, '#' in its name.
$script:case = 'embedded file'
Write-Main 'sp ace\e.cpp' 5 'a#b.bin'
[IO.File]::WriteAllBytes((Join-Path $root "$Out\sp ace\a#b.bin"), [byte[]](7))
$e = @((Compile 'e' 'sp ace\e.cpp' 'e.obj'), (Link 'e-link' 'e' 'e.obj' 'e.exe'))
$r = Invoke-Jobs 'e' $e; Check ($r.Code -eq 0 -and (Get-ExitCode 'e.exe') -eq 12) "first: $($r.Text)"
$r = Invoke-Jobs 'e' $e; Check ($r.Ran -eq 0) "unchanged is up to date: $($r.Text)"
Start-Sleep -Milliseconds 20
[IO.File]::WriteAllBytes((Join-Path $root "$Out\sp ace\a#b.bin"), [byte[]](9))
$r = Invoke-Jobs 'e' $e; Check ($r.Ran -eq 2 -and (Get-ExitCode 'e.exe') -eq 14) "the asset changed: $($r.Text)"

# A link is stale when any object on its command line changed, also one no after job names (release
# links take x86_64_v2.obj through LFLAGS), and waits for the job making it.
$script:case = 'objects on the command line'
Write-Src 'g.cpp' "int g() { return 3; }`n"
Write-Src 'm.cpp' "int g();`nint __stdcall start() { return 30 + g(); }`n"
$l = @((Compile 'g' 'g.cpp' 'g.obj'), (Compile 'm' 'm.cpp' 'm.obj'), (Link 'l-link' 'm' @('m.obj', 'g.obj') 'l.exe'))
$r = Invoke-Jobs 'l' $l; Check ($r.Code -eq 0 -and (Get-ExitCode 'l.exe') -eq 33) "first: $($r.Text)"
$r = Invoke-Jobs 'l' $l; Check ($r.Ran -eq 0) "unchanged is up to date: $($r.Text)"
Start-Sleep -Milliseconds 20
Write-Src 'g.cpp' "int g() { return 4; }`n"
$r = Invoke-Jobs 'l' $l; Check ($r.Ran -eq 2 -and (Get-ExitCode 'l.exe') -eq 34) "g.cpp changed: $($r.Text)"

# A job that compiles and links a source runs every time, even with after jobs.
$script:case = 'compile and link'
Write-Main 's.cpp' 6 ''
$s = @((Compile 'm2' 'm.cpp' 'm2.obj'),
  "s|m2|`"$cc`" /nologo $Out\s.cpp /Fo$Out\o\ /Fe$Out\o\s.exe /link /NODEFAULTLIB /ENTRY:start /SUBSYSTEM:CONSOLE")
$r = Invoke-Jobs 's' $s; Check ($r.Code -eq 0 -and (Get-ExitCode 's.exe') -eq 6) "first: $($r.Text)"
$r = Invoke-Jobs 's' $s; Check ($r.Ran -eq 1) "again: $($r.Text)"

# A compile and link naming another job's object waits for that job, though its after list is empty (one
# job at a time, the compile and link expected to take longer).
$script:case = 'compile and link with an object'
Write-Src 'k.cpp' "int k() { return 3; }`n"
Write-Src 'u.cpp' "int k();`nint __stdcall start() { return k(); }`n"
New-Item -ItemType Directory -Force "$Out\o\jobs" | Out-Null
Set-Content "$Out\o\jobs\u.mem" '100 999'
$u = @("u||`"$cc`" /nologo $Out\u.cpp $Out\o\k.obj /Fo$Out\o\ /Fe$Out\o\u.exe /link /NODEFAULTLIB /ENTRY:start /SUBSYSTEM:CONSOLE",
  (Compile 'k' 'k.cpp' 'k.obj'))
$env:IW_JOBS = '1'
$r = Invoke-Jobs 'u' $u
Remove-Item Env:IW_JOBS
Check ($r.Code -eq 0 -and (Get-ExitCode 'u.exe') -eq 3) "u: $($r.Text)"

$script:case = 'cleanup'
Remove-Item -Recurse -Force $Out
Check (-not (Test-Path $Out)) "$Out left"
Check ((Test-Path $sentinel) -and [IO.File]::ReadAllText((Join-Path $root $sentinel)) -eq 'not the test''s') "$sentinel removed"
Remove-Item -Force $sentinel

if ($script:failures) { Write-Host "test_build_jobs: $script:failures failed"; exit 1 }
Write-Host 'test_build_jobs: all passed'
exit 0
