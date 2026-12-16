# Functions of the build's job runner (tools\build_jobs.ps1), dot-sourced by it and by tests\test_build_jobs.ps1.

# The name of an output's records in <Out>\jobs (its command, .cmd, and the files it read, .deps): the
# output's path under <Out>, separators as '_'. Two jobs writing one output then share its records, so
# whichever wrote it last decides whether the other is up to date.
function Get-OutputKey([string]$out, [string]$path) {
  $o = ($out -replace '/', '\').TrimEnd('\') + '\'
  $p = $path -replace '/', '\'
  if ($p.StartsWith($o, [StringComparison]::OrdinalIgnoreCase)) { $p = $p.Substring($o.Length) }
  $p -replace '[\\:]', '_'
}

# The files a make-style dependency file (clang's -MMD -MF) lists after its target, decoded: continuation
# lines joined, 2n+1 backslashes before a space as n backslashes and the space (2n: n backslashes, then a
# separator), "\#" as "#" and "$$" as "$". Other backslashes are path separators.
function Read-DepFile([string]$text) {
  $text = $text -replace '\\\r?\n', ' '
  $m = [regex]::Match($text, ':(?=\s|$)')
  $files = [Collections.Generic.List[string]]::new()
  if (-not $m.Success) { return }
  $s = $text.Substring($m.Index + 1)
  $cur = [Text.StringBuilder]::new()
  $i = 0
  while ($i -lt $s.Length) {
    $c = $s[$i]
    if ($c -eq '\') {
      $n = 0
      while ($i + $n -lt $s.Length -and $s[$i + $n] -eq '\') { $n++ }
      $next = if ($i + $n -lt $s.Length) { $s[$i + $n] } else { [char]0 }
      if ($next -eq ' ') {
        [void]$cur.Append('\', [int][Math]::Floor($n / 2))
        $i += $n
        if ($n % 2) { [void]$cur.Append(' '); $i++ }
      } elseif ($next -eq '#') {
        [void]$cur.Append('\', $n - 1).Append('#')
        $i += $n + 1
      } else {
        [void]$cur.Append('\', $n)
        $i += $n
      }
      continue
    }
    if ($c -eq '$' -and $i + 1 -lt $s.Length -and $s[$i + 1] -eq '$') { [void]$cur.Append('$'); $i += 2; continue }
    if ([char]::IsWhiteSpace($c)) {
      if ($cur.Length) { $files.Add($cur.ToString()); [void]$cur.Clear() }
      $i++
      continue
    }
    [void]$cur.Append($c)
    $i++
  }
  if ($cur.Length) { $files.Add($cur.ToString()) }
  $files
}

# The working set in bytes of each process tree: $roots maps a key to the tree's root process id, $procs
# lists every process (ProcessId, ParentProcessId, WorkingSetSize, as from Win32_Process). Byte counts
# are Int64; a process or tree that fails to read is left out without affecting the others.
function Measure-Trees($procs, [hashtable]$roots) {
  $children = @{}
  $ws = @{}
  foreach ($p in $procs) {
    try {
      $id = [int]$p.ProcessId
      $parent = [int]$p.ParentProcessId
      $ws[$id] = [long]$p.WorkingSetSize
      if (-not $children.ContainsKey($parent)) { $children[$parent] = [Collections.Generic.List[int]]::new() }
      $children[$parent].Add($id)
    } catch {}
  }
  $sums = @{}
  foreach ($key in @($roots.Keys)) {
    try {
      [long]$sum = 0
      $seen = @{}
      $todo = [Collections.Generic.Stack[int]]::new()
      $todo.Push([int]$roots[$key])
      while ($todo.Count) {
        $id = $todo.Pop()
        if ($seen.ContainsKey($id)) { continue }
        $seen[$id] = $true
        if ($ws.ContainsKey($id)) { $sum += $ws[$id] }
        if ($children.ContainsKey($id)) { foreach ($c in $children[$id]) { $todo.Push($c) } }
      }
      $sums[$key] = $sum
    } catch {}
  }
  $sums
}

# Whether a job expecting a peak of $expectMB may start beside $running (each with Expect, its expected
# peak in MB, and Current, its tree's last sampled working set in bytes): free memory, less what each
# running job may still grow (its expected peak less its current working set, at least 0), less the new
# job's peak, must stay at least $reserveMB. With nothing running, a job always starts.
function Test-Admit([long]$freeMB, $running, [long]$expectMB, [long]$reserveMB) {
  $running = @($running)
  if (-not $running.Count) { return $true }
  [long]$coming = 0
  foreach ($r in $running) { $coming += [Math]::Max([long]0, [long]$r.Expect - [long][Math]::Floor([long]$r.Current / 1MB)) }
  return ($freeMB - $coming - $expectMB) -ge $reserveMB
}

# Removes the test units that are gone: each object in $unitDir whose name is not in $names, with its
# records in $jobDir (by output key: .cmd, .deps and .d; by job name: .log, .err and .mem).
function Remove-StaleUnits([string]$out, [string]$unitDir, [string]$jobDir, [string[]]$names) {
  $keep = @{}
  foreach ($n in $names) { $keep[$n.ToLowerInvariant()] = $true }
  $gone = [Collections.Generic.List[string]]::new()
  if (Test-Path -LiteralPath $unitDir -PathType Container) {
    foreach ($f in @(Get-ChildItem -LiteralPath $unitDir -Filter '*.obj' -File)) {
      if ($keep.ContainsKey($f.BaseName.ToLowerInvariant())) { continue }
      $key = Get-OutputKey $out (Join-Path $unitDir $f.Name)
      foreach ($e in '.cmd', '.deps', '.d') { $gone.Add((Join-Path $jobDir "$key$e")) }
      foreach ($e in '.log', '.err', '.mem') { $gone.Add((Join-Path $jobDir "$($f.BaseName)$e")) }
      $gone.Add($f.FullName)
    }
  }
  foreach ($p in $gone) {
    if (Test-Path -LiteralPath $p -PathType Leaf) { Remove-Item -LiteralPath $p -Force }
  }
}

# A configuration's build lock, <Out>\build.lock: opened for writing with no sharing by build.bat (through
# cmd's redirection) and by this runner, so one build of the configuration runs at a time. Opens it and
# returns the open file. While another process has it open (a sharing or lock violation), prints $waiting
# once and retries every second; any other failure (a directory at the path, no access) throws, naming it.
function Open-BuildLock([string]$path, [string]$waiting) {
  $said = $false
  while ($true) {
    try { return [IO.File]::Open($path, 'OpenOrCreate', 'ReadWrite', 'None') }
    catch [IO.IOException] {
      $code = $_.Exception.HResult -band 0xFFFF
      if ($code -ne 32 -and $code -ne 33) { throw "cannot open the build lock $path`: $($_.Exception.Message)" }
      if (-not $said) { Write-Host $waiting; $said = $true }
      Start-Sleep -Seconds 1
    }
    catch { throw "cannot open the build lock $path`: $($_.Exception.Message)" }
  }
}
