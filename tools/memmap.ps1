# Process memory from the outside, and the memory scenarios of the gallery.
#
#   tools\memmap.ps1 -ProcessId 1234            where a running process's memory is: the address space
#                                               walked (VirtualQueryEx) with the pages the kernel says
#                                               are resident and private (QueryWorkingSetEx). Private
#                                               resident summed over everything is Task Manager's
#                                               "Memory" column.
#   tools\memmap.ps1 -Launch build\release\spike.exe [-Arguments a,b] [-Wait 6] [-Maximized]
#                                               starts the program, waits, walks it, closes it
#   tools\memmap.ps1 -Scenarios                 the gallery (release) in each scenario: default window,
#                                               maximized, 4K client area, after the scripted interactions
#                                               (--bench), CPU rasterizer, Direct3D 11 without the driver's
#                                               threads; and the spike. Each gallery run writes its own
#                                               report (gallery --mem-report: what each startup step
#                                               added, ours against the driver's, the UI footprint) into
#                                               build\perf\mem\, the table sums them up.
#   tools\memmap.ps1 -Scenarios -Record "label" also appends them to bench\history.jsonl (tool memmap)
#
# Measure release builds: debug builds carry the sanitizer's shadow memory and quarantine.
param([int]$ProcessId = 0, [string]$Launch = '', [string[]]$Arguments = @(), [double]$Wait = 6, [switch]$Maximized,
      [switch]$Scenarios, [string]$Record = '', [int]$Top = 20, [string]$History = '')
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'benchlog.ps1')
if ($History) { $script:BenchHistory = [IO.Path]::GetFullPath($History) }
$root = $BenchRoot

$src = @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;
public static class IwMemMap {
  [StructLayout(LayoutKind.Sequential)]
  public struct MBI { public IntPtr BaseAddress; public IntPtr AllocationBase; public uint AllocationProtect; public ushort PartitionId; public IntPtr RegionSize; public uint State; public uint Protect; public uint Type; }
  [StructLayout(LayoutKind.Sequential)]
  public struct WSEX { public IntPtr VirtualAddress; public UIntPtr VirtualAttributes; }
  [DllImport("kernel32.dll", SetLastError=true)] public static extern IntPtr OpenProcess(uint access, bool inherit, int pid);
  [DllImport("kernel32.dll", SetLastError=true)] public static extern UIntPtr VirtualQueryEx(IntPtr h, IntPtr addr, out MBI mbi, UIntPtr len);
  [DllImport("kernel32.dll", SetLastError=true)] public static extern bool K32QueryWorkingSetEx(IntPtr h, [In, Out] WSEX[] pv, uint cb);
  [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)] public static extern uint K32GetMappedFileNameW(IntPtr h, IntPtr addr, StringBuilder name, uint size);
  [DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr h);
  public class Row { public string Kind; public string Name; public long Base; public long Committed; public long Priv; public long Shared; public uint Protect; }
  public static List<Row> Scan(int pid) {
    var rows = new List<Row>();
    IntPtr h = OpenProcess(0x0400 | 0x0010, false, pid);
    if (h == IntPtr.Zero) throw new Exception("OpenProcess failed " + Marshal.GetLastWin32Error());
    var byBase = new Dictionary<long, Row>();
    long addr = 0; MBI m; int mbiSize = Marshal.SizeOf(typeof(MBI)); int wsSize = Marshal.SizeOf(typeof(WSEX));
    while (VirtualQueryEx(h, new IntPtr(addr), out m, new UIntPtr((uint)mbiSize)) != UIntPtr.Zero) {
      long b = m.BaseAddress.ToInt64(), size = m.RegionSize.ToInt64();
      if (m.State == 0x1000) {
        long ab = m.AllocationBase.ToInt64(); Row r;
        if (!byBase.TryGetValue(ab, out r)) {
          r = new Row { Base = ab, Protect = m.Protect, Name = "" };
          r.Kind = m.Type == 0x1000000 ? "image" : m.Type == 0x40000 ? "mapped" : "private";
          if (m.Type != 0x20000) { var sb = new StringBuilder(1024); if (K32GetMappedFileNameW(h, m.AllocationBase, sb, 1024) > 0) r.Name = sb.ToString(); }
          byBase[ab] = r; rows.Add(r);
        }
        if (m.Type == 0x20000) r.Committed += size;
        long pages = size / 4096;
        for (long p = 0; p < pages; p += 8192) {
          int n = (int)Math.Min(8192, pages - p); var arr = new WSEX[n];
          for (int i = 0; i < n; i++) arr[i].VirtualAddress = new IntPtr(b + (p + i) * 4096);
          if (!K32QueryWorkingSetEx(h, arr, (uint)(n * wsSize))) continue;
          for (int i = 0; i < n; i++) { ulong a = arr[i].VirtualAttributes.ToUInt64(); if ((a & 1) == 0) continue; if (((a >> 15) & 1) != 0) r.Shared += 4096; else r.Priv += 4096; }
        }
      }
      addr = b + size; if (addr <= 0) break;
    }
    CloseHandle(h);
    return rows;
  }
}
'@
if (-not ('IwMemMap' -as [type])) { Add-Type -TypeDefinition $src }
function MB($v) { [math]::Round([double]$v / 1MB, 2) }

# The walk of one process: totals, kinds and the largest allocations.
function Show-Process([int]$id) {
  $p = Get-Process -Id $id
  $rows = [IwMemMap]::Scan($id)
  $p.Refresh()
  $priv = ($rows | Measure-Object Priv -Sum).Sum
  "{0} (pid {1}): {2} MB private resident (Task Manager's Memory), {3} MB commit, {4} MB shared resident" -f $p.ProcessName, $id,
    (MB $priv), (MB $p.PrivateMemorySize64), (MB ($rows | Measure-Object Shared -Sum).Sum)
  $rows | Group-Object Kind | ForEach-Object {
    "  {0,-8} private {1,8} MB  committed (private pages) {2,8} MB  regions {3}" -f $_.Name, (MB ($_.Group | Measure-Object Priv -Sum).Sum),
      (MB ($_.Group | Measure-Object Committed -Sum).Sum), $_.Count
  }
  "  largest allocations by private resident:"
  $rows | Sort-Object Priv -Descending | Select-Object -First $Top | ForEach-Object {
    "    {0,-8} {1,8} MB priv {2,8} MB committed  0x{3:x12}  {4}" -f $_.Kind, (MB $_.Priv), (MB $_.Committed), $_.Base,
      $(if ($_.Name) { Split-Path $_.Name -Leaf } else { '' })
  }
  return [ordered]@{ private_ws_mb = MB $priv; commit_mb = MB $p.PrivateMemorySize64 }
}

function Quote-Arg([string]$a) {
  if ($a.Length -gt 0 -and $a -notmatch '[\s"]') { return $a }
  '"' + ($a -replace '(\\*)"', '$1$1\"' -replace '(\\+)$', '$1$1') + '"'
}

# Starts a program, waits, walks it, closes it.
function Measure-Launch([string]$exe, [string[]]$argv, [double]$seconds, [bool]$max) {
  $style = if ($max) { 'Maximized' } else { 'Normal' }
  $qArgv = if ($null -ne $argv -and $argv.Count) { @($argv | ForEach-Object { Quote-Arg $_ }) } else { @() }
  $p = if ($qArgv.Count) { Start-Process -FilePath $exe -ArgumentList $qArgv -WindowStyle $style -PassThru } else { Start-Process -FilePath $exe -WindowStyle $style -PassThru }
  Start-Sleep -Milliseconds ([int]($seconds * 1000))
  try { $r = Show-Process $p.Id } finally { if (-not $p.HasExited) { $p.CloseMainWindow() | Out-Null; if (-not $p.WaitForExit(3000)) { Stop-Process -Id $p.Id } } }
  return $r
}

if ($ProcessId) { Show-Process $ProcessId | Where-Object { $_ -is [string] }; return }
if ($Launch) { Measure-Launch $Launch $Arguments $Wait $Maximized | Where-Object { $_ -is [string] }; return }
if (-not $Scenarios) { throw 'give -ProcessId, -Launch or -Scenarios' }

# ---- Scenarios
$bin = Join-Path $root 'build\release'
$gallery = Join-Path $bin 'gallery.exe'
if (-not (Test-Path $gallery)) { throw "no $gallery (build.bat release)" }
$out = Join-Path $root 'build\perf\mem'
New-Item -ItemType Directory -Force $out | Out-Null
$ctx = Get-BenchContext
$scale = if ($ctx.machine.scale) { [double]$ctx.machine.scale } else { 1.0 }
$k4 = '{0}x{1}' -f [int](3840 / $scale), [int](2160 / $scale)  # logical px for a 3840x2160 px client area
$list = @(
  @{ name = 'default'; args = @() },
  @{ name = 'maximized'; args = @(); max = $true },
  @{ name = '4k'; args = @('--size', $k4) },
  @{ name = 'after_script'; args = @('--bench', (Join-Path $out 'bench.json')) },
  @{ name = 'cpu'; args = @('--cpu') },
  @{ name = 'no_driver_threads'; args = @('--no-driver-threads') }
)
$results = [ordered]@{}
foreach ($s in $list) {
  $report = Join-Path $out "$($s.name).txt"
  Remove-Item $report -ErrorAction SilentlyContinue
  $argv = @('--mem-report', $report) + $s.args
  $qArgv = @($argv | ForEach-Object { Quote-Arg $_ })
  $style = if ($s.max) { 'Maximized' } else { 'Normal' }
  $p = Start-Process -FilePath $gallery -ArgumentList $qArgv -WindowStyle $style -PassThru
  $null = $p.Handle
  if (-not $p.WaitForExit(180000)) { Stop-Process -Id $p.Id; throw "gallery $($s.name) did not finish" }
  if ($p.ExitCode -ne 0) { throw "gallery $($s.name) exited $($p.ExitCode); refusing to read or record its report" }
  $text = Get-Content $report
  $m = [ordered]@{}
  if (($text | Select-String 'at the last checkpoint: ([\d.]+) MB private resident, ([\d.]+) MB commit, ([\d.]+) MB ours').Matches) {
    $g = ($text | Select-String 'at the last checkpoint: ([\d.]+) MB private resident, ([\d.]+) MB commit, ([\d.]+) MB ours').Matches[0].Groups
    $m.private_ws_mb = [double]$g[1].Value; $m.commit_mb = [double]$g[2].Value; $m.ours_mb = [double]$g[3].Value
  }
  foreach ($kind in @('our heap', 'process heap', 'images', 'other private')) {
    $line = $text | Select-String ("^\s+" + [regex]::Escape($kind) + ".*?([\d.]+) MB resident\s+([\d.]+) MB committed") | Select-Object -First 1
    if ($line) { $m[($kind -replace ' ', '_') + '_mb'] = [double]$line.Matches[0].Groups[1].Value }
  }
  $gpu = $text | Select-String 'GPU \(.*\): ([\d.]+) MB local' | Select-Object -First 1
  if ($gpu) { $m.gpu_local_mb = [double]$gpu.Matches[0].Groups[1].Value }
  $fp = $text | Select-String 'UI footprint: (\d+) elements .* ([\d.]+) KB in all \((\d+) bytes per element\)' | Select-Object -First 1
  if ($fp) { $m.elements = [int]$fp.Matches[0].Groups[1].Value; $m.ui_kb = [double]$fp.Matches[0].Groups[2].Value; $m.ui_bytes_per_element = [int]$fp.Matches[0].Groups[3].Value }
  $win = $text | Select-Object -First 1
  if ($win -match 'window (\d+x\d+) px') { $m.window = $Matches[1] }
  $results[$s.name] = $m
}
# The spike (D3D11, almost no UI): from the outside.
$spike = Join-Path $bin 'spike.exe'
if (Test-Path $spike) {
  $r = Measure-Launch $spike @() $Wait $false
  $results['spike'] = [ordered]@{ private_ws_mb = $r.private_ws_mb; commit_mb = $r.commit_mb }
}

"Memory scenarios ($($ctx.commit)$(if ($ctx.dirty) { ' dirty' }), $($ctx.machine.cpu), $($ctx.machine.gpus -join ' + '), scale $scale); MB"
$results.GetEnumerator() | ForEach-Object {
  $m = $_.Value
  [pscustomobject][ordered]@{
    scenario = $_.Key; window = $m.window; private_ws = $m.private_ws_mb; commit = $m.commit_mb; ours = $m.ours_mb
    our_heap = $m.our_heap_mb; process_heap = $m.process_heap_mb; images = $m.images_mb; other = $m.other_private_mb
    gpu = $m.gpu_local_mb; elements = $m.elements; ui_kb = $m.ui_kb; b_per_el = $m.ui_bytes_per_element
  }
} | Format-Table -AutoSize | Out-String -Width 300
"Reports: $out"
if ($Record) {
  foreach ($e in $results.GetEnumerator()) {
    $app = if ($e.Key -eq 'spike') { 'spike' } else { 'gallery' }
    Add-BenchRecord $ctx $Record 'memmap' $app $e.Key 1 $e.Value | Out-Null
  }
  "recorded $($results.Count) scenarios -> $BenchHistory ($Record)"
}
