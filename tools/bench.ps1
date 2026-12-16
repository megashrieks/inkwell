# Phase 0 spike benchmark: start runs, frame costs, idle CPU, memory and binary size.
#
#   tools\bench.ps1                 release build, 5 start runs, idle check, summary
#   tools\bench.ps1 -Runs 10 -NoBuild
#
# Start runs launch spike.exe --bench through CreateProcessW with the QueryPerformanceCounter
# reading taken immediately before the call, so launch_to_* includes process creation and the OS
# loader but not the launcher. The first run after a build includes antivirus scanning of the new
# binary and is reported but not in medians. Idle CPU is counted in CPU cycles
# (QueryProcessCycleTime), which sees even a single wakeup.
# -Record "label" appends the medians to bench\history.jsonl (see tools\benchlog.ps1).
param([int]$Runs = 5, [switch]$NoBuild, [ValidateRange(1, 3600)][int]$IdleSeconds = 5, [string]$Record = '')
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'benchlog.ps1')
$root = Split-Path $PSScriptRoot -Parent
$exe = Join-Path $root 'build\release\spike.exe'

if (-not $NoBuild) {
  & $env:ComSpec /c "`"$root\build.bat`" release 2>&1" | Out-Host
  if ($LASTEXITCODE) { throw 'release build failed' }
}
if (-not (Test-Path $exe)) { throw "$exe not found (run without -NoBuild)" }

if (-not ('IwBench' -as [type])) {
  Add-Type -TypeDefinition @"
using System;
using System.ComponentModel;
using System.Runtime.InteropServices;
using System.Text;

public static class IwBench {
  [StructLayout(LayoutKind.Sequential)]
  struct StartupInfo {
    public int cb;
    public IntPtr reserved, desktop, title;
    public int x, y, xSize, ySize, xCountChars, yCountChars, fillAttribute, flags;
    public short showWindow, reserved2Size;
    public IntPtr reserved2, stdInput, stdOutput, stdError;
  }
  [StructLayout(LayoutKind.Sequential)]
  struct ProcessInformation {
    public IntPtr process, thread;
    public int processId, threadId;
  }
  [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
  static extern bool CreateProcessW(string app, StringBuilder cmd, IntPtr pa, IntPtr ta, bool inherit, uint flags,
                                    IntPtr env, string cwd, ref StartupInfo si, out ProcessInformation pi);
  [DllImport("kernel32.dll")] static extern bool QueryPerformanceCounter(out long t);
  [DllImport("kernel32.dll")] static extern uint WaitForSingleObject(IntPtr h, uint ms);
  [DllImport("kernel32.dll")] static extern bool GetExitCodeProcess(IntPtr h, out uint code);
  [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr h);
  [DllImport("kernel32.dll")] public static extern bool QueryProcessCycleTime(IntPtr h, out ulong cycles);

  // Runs exe and waits for it. {qpc} in args becomes the QueryPerformanceCounter reading taken
  // immediately before CreateProcessW.
  public static int Run(string exe, string args) {
    var si = new StartupInfo();
    si.cb = Marshal.SizeOf(typeof(StartupInfo));
    ProcessInformation pi;
    string dir = System.IO.Path.GetDirectoryName(exe), prefix = "\"" + exe + "\" ";
    long t;
    QueryPerformanceCounter(out t);
    var cmd = new StringBuilder(prefix + args.Replace("{qpc}", t.ToString()));
    if (!CreateProcessW(exe, cmd, IntPtr.Zero, IntPtr.Zero, false, 0, IntPtr.Zero, dir, ref si, out pi))
      throw new Win32Exception();
    WaitForSingleObject(pi.process, 0xFFFFFFFF);
    uint code;
    GetExitCodeProcess(pi.process, out code);
    CloseHandle(pi.thread);
    CloseHandle(pi.process);
    return (int)code;
  }
}
"@
}
[Runtime.InteropServices.Marshal]::PrelinkAll([IwBench])  # P/Invoke stubs now, not between QPC and CreateProcessW

function Median([double[]]$v) {
  if (-not $v.Count) { return [double]::NaN }
  $s = @($v | Sort-Object)
  if ($s.Count % 2) { return $s[[int][math]::Floor($s.Count / 2)] }
  return ($s[$s.Count / 2 - 1] + $s[$s.Count / 2]) / 2
}
function R1($v) { if ($null -eq $v) { return $null }; return [math]::Round([double]$v, 1) }
function Show($rows) { $rows | Format-Table -AutoSize | Out-String -Width 400 }

# Start runs.
$results = @()
for ($i = 0; $i -le $Runs; $i++) {
  $json = Join-Path $env:TEMP "iw-spike-bench-$i.json"
  Remove-Item $json -ErrorAction SilentlyContinue
  $code = [IwBench]::Run($exe, "--bench `"$json`" --launch-qpc {qpc}")
  if ($code) { throw "spike --bench exited with $code" }
  $results += Get-Content $json -Raw | ConvertFrom-Json
  Remove-Item $json
}
$warm = $results | Select-Object -Skip 1

# Table rows for every run plus a median row over runs 1..N.
function Runs-Table($cols, $get) {
  $rows = for ($i = 0; $i -lt $results.Count; $i++) {
    $row = [ordered]@{ run = $i }
    foreach ($c in $cols) { $row[$c] = R1 (& $get $results[$i] $c) }
    [pscustomobject]$row
  }
  $median = [ordered]@{ run = 'median' }
  foreach ($c in $cols) { $median[$c] = R1 (Median ($rows | Select-Object -Skip 1 | ForEach-Object { $_.$c })) }
  @($rows) + [pscustomobject]$median
}

$r0 = $results[0]
"`nGPU: $($r0.gpu.device) ($($r0.gpu.name)), window $($r0.window.width)x$($r0.window.height) at scale $($r0.window.scale)"
"`nStartup, ms (run 0 is the first launch of this binary; medians use runs 1..$Runs)"
"  shown: the first frame (CPU rasterizer) is on the window, uncloaked; gpu_ready: the worker created"
"  the GPU device; gpu_frame: the GPU backend finished its first frame. Phases run on the main thread."
# Every key the spike reports, so new phases show up without changes here.
$keys = @($r0.startup_ms.PSObject.Properties.Name)
Show (Runs-Table @($keys | Where-Object { $_ -match '_to_' }) { param($r, $c) $r.startup_ms.$c })
Show (Runs-Table @($keys | Where-Object { $_ -notmatch '_to_' }) { param($r, $c) $r.startup_ms.$c })

"GPU init steps (device on the worker, swap chain on the main thread) and the first frame (CPU), ms"
Show (Runs-Table @($r0.gpu_init_ms.PSObject.Properties.Name) { param($r, $c) $r.gpu_init_ms.$c })
Show (Runs-Table @($r0.first_frame_ms.PSObject.Properties.Name) { param($r, $c) $r.first_frame_ms.$c })

"Memory after each startup phase, MB (median of runs 1..$Runs; private_ws is what Task Manager shows)"
$phases = $r0.startup_mb.PSObject.Properties.Name
Show ($phases | ForEach-Object {
  $ph = $_
  [pscustomobject]@{
    phase = $ph
    private = R1 (Median ($warm | ForEach-Object { $_.startup_mb.$ph.private }))
    private_ws = R1 (Median ($warm | ForEach-Object { $_.startup_mb.$ph.private_ws }))
    working_set = R1 (Median ($warm | ForEach-Object { $_.startup_mb.$ph.working_set }))
  }
})
"After the benchmark: private {0} MB, private working set {1} MB, working set {2} MB, peak working set {3} MB" -f `
  (R1 (Median ($warm | ForEach-Object { $_.end_mb.private }))), (R1 (Median ($warm | ForEach-Object { $_.end_mb.private_ws }))),
  (R1 (Median ($warm | ForEach-Object { $_.end_mb.working_set }))), (R1 (Median ($warm | ForEach-Object { $_.end_mb.peak_working_set })))
# Frame costs: median over runs of each run's median. total: the frame and the wait for the GPU; ui:
# the frame's time on the UI thread (with a render thread, without drawing).
"`nFrame costs, ms (median of per-run medians, runs 1..$Runs)"
function M($f) { '{0:N3}' -f (Median ($warm | ForEach-Object $f)) }
$frames = foreach ($case in @(@('100k rects, full redraw', 'rects_full'), @('hover (damage rects)', 'rects_hover'), @('text, full redraw', 'text_full'))) {
  $k = $case[1]
  [pscustomobject]@{ case = $case[0]; total = M { $_.$k.total_ms.median }; ui = M { $_.$k.ui_ms.median }; build = M { $_.$k.build_ms.median };
    render_cpu = M { $_.$k.render_cpu_ms.median }; gpu = M { $_.$k.gpu_ms.median }; swap = M { $_.$k.swap_ms.median };
    p95_total = M { $_.$k.total_ms.p95 } }
}
Show $frames
"Text: first frame {0} ms ({1} glyphs rasterized in {2} ms), glyph raster {3} us/glyph, layout {4} ns/char ASCII, {5} ns/char intl" -f `
  (M { $_.text_first_frame.total_ms }), $r0.text_first_frame.glyphs, (M { $_.text_first_frame.raster_ms }),
  (M { $_.glyph_raster.us_per_glyph }), (M { $_.layout_ns_per_char.ascii }), (M { $_.layout_ns_per_char.intl })

# Idle: an interactive spike with no input should draw nothing and use no CPU.
$si = New-Object Diagnostics.ProcessStartInfo $exe
$si.UseShellExecute = $false
$si.WorkingDirectory = Split-Path $exe
$p = [Diagnostics.Process]::Start($si)
$idle = $null
try {
  Start-Sleep -Milliseconds 1500  # startup and the first frames
  $c0 = [uint64]0
  $c1 = [uint64]0
  [void][IwBench]::QueryProcessCycleTime($p.Handle, [ref]$c0)
  Start-Sleep -Seconds $IdleSeconds
  [void][IwBench]::QueryProcessCycleTime($p.Handle, [ref]$c1)
  $p.Refresh()
  # Nominal clock, the rate cycle counts advance at. (Get-ItemProperty fails on this key's binary values.)
  $mhzRaw = [Microsoft.Win32.Registry]::GetValue('HKEY_LOCAL_MACHINE\HARDWARE\DESCRIPTION\System\CentralProcessor\0', '~MHz', 0)
  $mhz = if ($null -ne $mhzRaw) { [double]$mhzRaw } else { 0.0 }
  $idle = [ordered]@{ seconds = $IdleSeconds; cycles = $c1 - $c0; mcycles_per_s = Round-Metric (($c1 - $c0) / $IdleSeconds / 1e6) 3
    working_set_mb = Round-Metric ($p.WorkingSet64 / 1MB) 1; private_mb = Round-Metric ($p.PrivateMemorySize64 / 1MB) 1 }
  $clockNote = if ($mhz -gt 0) { 'about {0:N3} ms at {1:0} MHz' -f (($c1 - $c0) / ($mhz * 1000.0)), $mhz } else { 'nominal clock unavailable' }
  "`nIdle {0} s: {1:N0} CPU cycles ({2}), working set {3:N1} MB, private {4:N1} MB" -f `
    $IdleSeconds, ($c1 - $c0), $clockNote, ($p.WorkingSet64 / 1MB), ($p.PrivateMemorySize64 / 1MB)
} finally {
  if (-not $p.HasExited) {
    [void]$p.CloseMainWindow()
    if (-not $p.WaitForExit(3000)) { $p.Kill() }
  }
}
$binary = (Get-Item $exe).Length
"Binary: spike.exe {0:N0} bytes" -f $binary

if ($Record) {
  # Every key the spike reports is recorded, so new startup phases need no change here.
  function Medians($get) {
    $o = [ordered]@{}
    $obj = & $get $r0
    if ($obj) { foreach ($k in $obj.PSObject.Properties.Name) { $o[$k] = Round-Metric (Median ($warm | ForEach-Object { (& $get $_).$k })) 3 } }
    $o
  }
  $frameMetrics = [ordered]@{}
  foreach ($k in 'rects_full', 'rects_hover', 'text_full') {
    $frameMetrics[$k] = [ordered]@{}
    foreach ($s in 'total_ms', 'ui_ms', 'build_ms', 'render_cpu_ms', 'gpu_ms', 'swap_ms') {
      $frameMetrics[$k][$s] = Round-Metric (Median ($warm | ForEach-Object { $_.$k.$s.median })) 3
    }
    $frameMetrics[$k].p95_total_ms = Round-Metric (Median ($warm | ForEach-Object { $_.$k.total_ms.p95 })) 3
  }
  $metrics = [ordered]@{
    backend = $r0.gpu.name
    device = $r0.gpu.device
    window = '{0}x{1}@{2}' -f $r0.window.width, $r0.window.height, $r0.window.scale
    startup_ms = Medians { param($r) $r.startup_ms }
    gpu_init_ms = Medians { param($r) $r.gpu_init_ms }
    first_frame_ms = Medians { param($r) $r.first_frame_ms }
    end_mb = Medians { param($r) $r.end_mb }
    frames_ms = $frameMetrics
    text = [ordered]@{
      first_frame_ms = Round-Metric (Median ($warm | ForEach-Object { $_.text_first_frame.total_ms })) 3
      glyphs = $r0.text_first_frame.glyphs
      raster_ms = Round-Metric (Median ($warm | ForEach-Object { $_.text_first_frame.raster_ms })) 3
      us_per_glyph = Round-Metric (Median ($warm | ForEach-Object { $_.glyph_raster.us_per_glyph })) 3
      layout_ns_per_char_ascii = Round-Metric (Median ($warm | ForEach-Object { $_.layout_ns_per_char.ascii })) 2
      layout_ns_per_char_intl = Round-Metric (Median ($warm | ForEach-Object { $_.layout_ns_per_char.intl })) 2
    }
    idle = $idle
    binary_bytes = $binary
  }
  Add-BenchRecord (Get-BenchContext) $Record 'bench' 'spike' 'default' $Runs $metrics
}