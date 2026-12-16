# Benchmark history, dot-sourced by bench.ps1 and startup.ps1.
#
# bench\history.jsonl gets one line per recorded result: when, which commit (and whether the tree
# had uncommitted changes), which machine and power source, the tool and configuration, and the
# metrics (medians unless the name says otherwise). Results are only comparable on the same machine
# and power source. Record deliberately (-Record "label"), not on every run, so the file stays a
# readable list of milestones to check for regressions.
$script:BenchRoot = Split-Path $PSScriptRoot -Parent
$script:BenchHistory = Join-Path $BenchRoot 'bench\history.jsonl'

function Get-BenchContext {
  $commit = (git -C $BenchRoot rev-parse --short HEAD 2>$null)
  # The history file itself does not count as a change to what is measured.
  $dirty = [bool](git -C $BenchRoot status --porcelain -- . ':!bench/history.jsonl' 2>$null)
  $cpu = ([string][Microsoft.Win32.Registry]::GetValue('HKEY_LOCAL_MACHINE\HARDWARE\DESCRIPTION\System\CentralProcessor\0', 'ProcessorNameString', '')).Trim()
  $video = @(Get-CimInstance Win32_VideoController)
  $active = $video | Where-Object { $_.CurrentHorizontalResolution } | Select-Object -First 1
  if (-not ('IwDpi' -as [type])) {
    Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
public static class IwDpi {
  [StructLayout(LayoutKind.Sequential)] public struct Point { public int x, y; }
  [DllImport("user32.dll")] static extern IntPtr SetThreadDpiAwarenessContext(IntPtr context);
  [DllImport("user32.dll")] static extern IntPtr MonitorFromPoint(Point pt, uint flags);
  [DllImport("shcore.dll")] static extern int GetDpiForMonitor(IntPtr monitor, int type, out uint x, out uint y);
  // Effective DPI of the primary monitor. The thread is per-monitor aware meanwhile, otherwise
  // Windows reports the logon (system) DPI instead.
  public static uint PrimaryDpi() {
    IntPtr old = SetThreadDpiAwarenessContext(new IntPtr(-4));
    uint x = 0, y = 0;
    GetDpiForMonitor(MonitorFromPoint(new Point(), 1), 0, out x, out y);
    SetThreadDpiAwarenessContext(old);
    return x;
  }
}
"@
  }
  $dpi = [IwDpi]::PrimaryDpi()
  $battery = Get-CimInstance Win32_Battery -ErrorAction SilentlyContinue | Select-Object -First 1
  [ordered]@{
    date = (Get-Date).ToString('yyyy-MM-ddTHH:mm:sszzz')
    commit = $commit
    dirty = $dirty
    machine = [ordered]@{
      host = $env:COMPUTERNAME
      cpu = $cpu
      gpus = @($video | ForEach-Object { $_.Name })
      display = if ($active) { '{0}x{1}' -f $active.CurrentHorizontalResolution, $active.CurrentVerticalResolution } else { $null }
      scale = if ($dpi) { [math]::Round($dpi / 96.0, 2) } else { $null }
      power = if (-not $battery) { 'ac' } elseif ($battery.BatteryStatus -eq 2) { 'ac' } else { 'battery' }
    }
  }
}

# Appends one result. $Metrics: an ordered dictionary (nesting allowed) of numbers.
function Add-BenchRecord($Context, [string]$Label, [string]$Tool, [string]$App, [string]$Config, [int]$Runs, $Metrics, $Executable = $null) {
  $rec = [ordered]@{}
  foreach ($k in $Context.Keys) { $rec[$k] = $Context[$k] }
  $rec.label = $Label
  $rec.tool = $Tool
  $rec.app = $App
  $rec.config = $Config
  if ($Executable) { $rec.executable = $Executable }
  $rec.runs = $Runs
  $rec.metrics = $Metrics
  $dir = Split-Path $BenchHistory
  if (-not (Test-Path $dir)) { New-Item -ItemType Directory $dir | Out-Null }
  $line = $rec | ConvertTo-Json -Compress -Depth 8
  [IO.File]::AppendAllText($BenchHistory, $line + "`r`n")
  "recorded: $Tool $App $Config ($Label) -> bench\history.jsonl"
}

function Get-Median([double[]]$v) {
  $s = @($v | Where-Object { $null -ne $_ -and -not [double]::IsNaN($_) } | Sort-Object)
  if (-not $s.Count) { return $null }
  if ($s.Count % 2) { return $s[[int][math]::Floor($s.Count / 2)] }
  return ($s[$s.Count / 2 - 1] + $s[$s.Count / 2]) / 2
}

function Round-Metric($v, [int]$Digits = 2) { if ($null -eq $v) { return $null }; return [math]::Round([double]$v, $Digits) }
