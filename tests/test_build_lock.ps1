# Test of build.bat's lock: a build waits while another build of the configuration still runs what it built.
# Build A runs tests.exe (build.bat <config> tests <filter>); build B, started meanwhile, builds a tiny private
# program as the custom app (build.bat <config> <dir>\tiny.cpp, a forced recompile and relink). B must link
# only after A's tests.exe has exited. So must the job runner started directly on the configuration
# (tools\build_jobs.ps1 -Out build\<config>, a job writing a file in the test's directory) meanwhile.
# First, a directory at the lock's path (build\<config>\build.lock, put there while no build holds the lock
# and removed after): a build fails at once, naming it, instead of waiting.
#   powershell -File tests\test_build_lock.ps1 [-Config debug] [-Filter 'text layout'] [-Out build\locktest] [-Script build.bat]
#     [-Runner tools\build_jobs.ps1]
# Needs a built build\<config>\tests.exe; replaces build\<config>\consumer.exe (the custom app's program).
# Works in a new directory of its own in -Out (run-<id>) and removes only that one. -Script runs another
# build script in the repository's root, for example the one before a fix (-Runner: another runner beside
# tools\build_jobs_lib.ps1). -Filter picks the tests A runs (about 30 s in debug): enough for tests.exe to
# outlast B's start (vcvars, a compile and a link).
param([string]$Config = 'debug', [string]$Filter = 'text layout', [string]$Out = 'build\locktest',
  [string]$Script = 'build.bat', [string]$Runner = 'tools\build_jobs.ps1')
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root
[Environment]::CurrentDirectory = $root
. (Join-Path $root 'tools\build_jobs_lib.ps1')
$tests = Join-Path $root "build\$Config\tests.exe"
$consumer = Join-Path $root "build\$Config\consumer.exe"
if (-not (Test-Path $tests)) { Write-Host "error: no $tests (build.bat $Config tests)"; exit 1 }
New-Item -ItemType Directory -Force $Out | Out-Null
do { $dir = Join-Path $Out ('run-' + [Guid]::NewGuid().ToString('N').Substring(0, 12)) } while (Test-Path $dir)
New-Item -ItemType Directory $dir | Out-Null
$dir = (Resolve-Path $dir).Path
$tiny = Join-Path $dir 'tiny.cpp'
$script = Join-Path $root $Script
$failures = 0
function Check([bool]$ok, [string]$what) {
  if ($ok) { return }
  Write-Host "  FAIL $what"
  $script:failures++
}
function Start-Build([string]$name, [string]$arguments) {
  $p = Start-Process $env:ComSpec -ArgumentList "/c `"call `"$script`" $arguments > `"$dir\$name.log`" 2>&1`"" -NoNewWindow -PassThru
  $null = $p.Handle  # keeps the process handle, so ExitCode is there after it exits
  $p
}
function Get-TestsRunning {
  @(Get-Process tests -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $tests })
}

# A directory at the lock's path. The lock file goes once no build holds it.
$lockFile = Join-Path $root "build\$Config\build.lock"
(Open-BuildLock $lockFile "waiting for another build in build\$Config").Dispose()
Remove-Item -LiteralPath $lockFile
New-Item -ItemType Directory $lockFile | Out-Null
$c = Start-Build 'dir' "$Config tests $Filter"
if (-not $c.WaitForExit(120000)) { & taskkill /T /F /PID $c.Id | Out-Null; $c.WaitForExit() }
Remove-Item $lockFile
$text = Get-Content -Raw "$dir\dir.log"
Check ($c.ExitCode -ne 0 -and $text.Contains("build\$Config\build.lock") -and $text -notmatch 'waiting') "a directory at the lock's path: exit code $($c.ExitCode): $text"

[IO.File]::WriteAllText($tiny, "int main() { return 0; }`n")
$first = Start-Build 'first' "$Config `"$tiny`""
$first.WaitForExit()
Check ($first.ExitCode -eq 0) "the first build of tiny.cpp: $(Get-Content -Raw "$dir\first.log")"

if (Get-TestsRunning) { Write-Host "error: $tests is already running"; exit 1 }
$a = Start-Build 'a' "$Config tests $Filter"
$deadline = (Get-Date).AddMinutes(10)
while (-not (Get-TestsRunning) -and -not $a.HasExited -and (Get-Date) -lt $deadline) { Start-Sleep -Milliseconds 50 }
Check ([bool](Get-TestsRunning)) "build A never ran tests.exe: $(Get-Content -Raw "$dir\a.log")"

[IO.File]::WriteAllText($tiny, "int main() { return 1; }`n")
$b = Start-Build 'b' "$Config `"$tiny`""
$stamp = Join-Path $dir 'stamp.txt'
$list = Join-Path $dir 'jobs.txt'
[IO.File]::WriteAllLines($list, @("lock_test_stamp||`"$env:ComSpec`" /c `"echo x>`"$stamp`"`""))
$direct = Start-Process powershell -NoNewWindow -PassThru -RedirectStandardOutput "$dir\direct.log" `
  -RedirectStandardError "$dir\direct.err" -ArgumentList `
  "-NoProfile -ExecutionPolicy Bypass -File `"$(Join-Path $root $Runner)`" -Out build\$Config -Jobs `"$list`""
$null = $direct.Handle
$testsEnd = $null
while (-not ($a.HasExited -and $b.HasExited -and $direct.HasExited)) {
  if (-not $testsEnd -and -not (Get-TestsRunning)) { $testsEnd = (Get-Date).ToUniversalTime() }
  Start-Sleep -Milliseconds 50
}
if (-not $testsEnd) { $testsEnd = (Get-Date).ToUniversalTime() }
$linked = (Get-Item $consumer).LastWriteTimeUtc
Check ($a.ExitCode -eq 0) "build A: $(Get-Content -Raw "$dir\a.log")"
Check ($b.ExitCode -eq 0) "build B: $(Get-Content -Raw "$dir\b.log")"
Check ($linked -ge $testsEnd.AddMilliseconds(-100)) "build B linked at $($linked.ToString('HH:mm:ss.fff')), before A's tests.exe exited at $($testsEnd.ToString('HH:mm:ss.fff'))"
Check ((Get-Content -Raw "$dir\b.log") -match 'waiting for another build') "build B did not wait: $(Get-Content -Raw "$dir\b.log")"
$text = (Get-Content -Raw "$dir\direct.log") + (Get-Content -Raw "$dir\direct.err")
Check ($direct.ExitCode -eq 0 -and (Test-Path $stamp)) "the direct runner: $text"
if (Test-Path $stamp) {
  $at = (Get-Item $stamp).LastWriteTimeUtc
  Check ($at -ge $testsEnd.AddMilliseconds(-100)) "the direct runner ran its job at $($at.ToString('HH:mm:ss.fff')), before A's tests.exe exited at $($testsEnd.ToString('HH:mm:ss.fff'))"
}
Check ($text -match 'waiting for another build') "the direct runner did not wait: $text"
$run = Start-Process $consumer -Wait -PassThru -NoNewWindow
Check ($run.ExitCode -eq 1) "consumer.exe is not the relinked tiny program (exit code $($run.ExitCode))"

Remove-Item -Recurse -Force $dir
if ($failures) { Write-Host "test_build_lock: $failures failed"; exit 1 }
Write-Host 'test_build_lock: all passed'
exit 0
