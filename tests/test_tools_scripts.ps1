# Automated regression tests for PowerShell and Python tooling scripts in tools\.
# All temporary fixtures stay under the ignored build\ directory and are removed on exit.
# Never touches the desktop clipboard or launches a real browser.
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File tests\test_tools_scripts.ps1
#   pwsh -NoProfile -File tests\test_tools_scripts.ps1
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$case = Join-Path $root ('build\tools-scripts-test-' + [guid]::NewGuid().ToString('N').Substring(0, 12))
New-Item -ItemType Directory -Force $case | Out-Null
try {
$tmpDir = Join-Path $case 'tmp'
New-Item -ItemType Directory -Force $tmpDir | Out-Null

$script:passed = 0
$script:failed = 0
$script:caseName = ''

function Check([bool]$ok, [string]$detail = '') {
  if ($ok) {
    $script:passed++
    Write-Host "  ok   $script:caseName"
  } else {
    $script:failed++
    Write-Host "  FAIL $script:caseName`: $detail"
  }
}

# Build one tiny C# helper executable (built-in Windows csc.exe) used as fake binaries by the tests.
$csc = Join-Path $env:SystemRoot 'Microsoft.NET\Framework64\v4.0.30319\csc.exe'
if (-not (Test-Path $csc)) { throw "csc.exe not found at $csc" }
$helperCs = Join-Path $case 'helper.cs'
$helperExe = Join-Path $case 'helper.exe'
$helperSrc = @'
using System;
using System.Diagnostics;
using System.IO;
using System.Net;
using System.Net.Sockets;
using System.Text;
using System.Threading;

public static class Helper {
  static string Env(string k) { return Environment.GetEnvironmentVariable(k) ?? ""; }

  static int Main(string[] args) {
    string role = Env("IW_TEST_ROLE");
    if (string.IsNullOrEmpty(role)) {
      role = Path.GetFileNameWithoutExtension(Process.GetCurrentProcess().MainModule.FileName).ToLowerInvariant();
    }
    switch (role) {
      case "child_sleep":
        Thread.Sleep(60000);
        return 0;

      case "spike":
        return RunSpike(args);

      case "bench_fake":
        return RunBenchFake(args);

      case "flame":
        return RunFlame(args);

      case "edge_ref_browser":
        return RunEdgeRefBrowser(args);

      case "layout_browser":
        return RunLayoutBrowser(args);

      case "gallery":
        return RunGallery(args);

      case "icons_browser":
        return RunIconsBrowser(args);

      case "deco_browser":
        return RunDecoBrowser(args);

      case "d3d11_layer_probe":
        return RunLayerProbe(args);

      case "platform_demo":
        return RunPlatformDemo(args);

      case "powershell":
      case "fake_powershell":
        return RunFakePowershell(args);

      case "launch_check": {
        string outFile = Env("IW_LAUNCH_OUT");
        if (!string.IsNullOrEmpty(outFile)) File.WriteAllLines(outFile, args, Encoding.UTF8);
        Thread.Sleep(60000);
        return 0;
      }

      default:
        Console.Error.WriteLine("unknown role: " + role);
        return 99;
    }
  }

  static int RunSpike(string[] args) {
    for (int i = 0; i < args.Length; i++) {
      if (args[i] == "--bench" && i + 1 < args.Length) {
        string json =
          "{\"gpu\":{\"device\":\"FakeGPU\",\"name\":\"D3D11\"}," +
          "\"window\":{\"width\":1280,\"height\":720,\"scale\":1.0}," +
          "\"startup_ms\":{\"launch_to_shown\":10.5,\"total\":15.2}," +
          "\"gpu_init_ms\":{\"device\":2.1}," +
          "\"first_frame_ms\":{\"raster\":1.4}," +
          "\"startup_mb\":{\"shown\":{\"private\":5.0,\"private_ws\":6.0,\"working_set\":8.0}}," +
          "\"end_mb\":{\"private\":5.5,\"private_ws\":6.5,\"working_set\":8.5,\"peak_working_set\":9.0}," +
          "\"rects_full\":{\"total_ms\":{\"median\":1.0,\"p95\":1.2},\"ui_ms\":{\"median\":0.2},\"build_ms\":{\"median\":0.2},\"render_cpu_ms\":{\"median\":0.2},\"gpu_ms\":{\"median\":0.2},\"swap_ms\":{\"median\":0.2}}," +
          "\"rects_hover\":{\"total_ms\":{\"median\":0.5,\"p95\":0.6},\"ui_ms\":{\"median\":0.1},\"build_ms\":{\"median\":0.1},\"render_cpu_ms\":{\"median\":0.1},\"gpu_ms\":{\"median\":0.1},\"swap_ms\":{\"median\":0.1}}," +
          "\"text_full\":{\"total_ms\":{\"median\":1.1,\"p95\":1.3},\"ui_ms\":{\"median\":0.2},\"build_ms\":{\"median\":0.2},\"render_cpu_ms\":{\"median\":0.2},\"gpu_ms\":{\"median\":0.3},\"swap_ms\":{\"median\":0.2}}," +
          "\"text_first_frame\":{\"total_ms\":3.0,\"glyphs\":100,\"raster_ms\":1.5}," +
          "\"glyph_raster\":{\"us_per_glyph\":15.0}," +
          "\"layout_ns_per_char\":{\"ascii\":12.0,\"intl\":24.0}}";
        File.WriteAllText(args[i + 1], json, Encoding.UTF8);
        return 0;
      }
    }
    // Idle mode: stay alive briefly until killed by bench.ps1.
    Thread.Sleep(60000);
    return 0;
  }

  static int RunBenchFake(string[] args) {
    foreach (string a in args) {
      if (a == "--list") { Console.WriteLine("fake_case"); return 0; }
      if (a == "--smoke") return 0;
    }
    string jsonOut = null, sampleBase = null;
    for (int i = 0; i < args.Length; i++) {
      if (args[i] == "--json" && i + 1 < args.Length) jsonOut = args[i + 1];
      if (args[i] == "--sample" && i + 1 < args.Length) sampleBase = args[i + 1];
    }
    if (!string.IsNullOrEmpty(sampleBase)) {
      File.WriteAllText(sampleBase + ".folded", "fn_a 10\n", Encoding.UTF8);
    }
    string exePath = Process.GetCurrentProcess().MainModule.FileName;
    bool isBase = exePath.IndexOf("base-", StringComparison.OrdinalIgnoreCase) >= 0;
    string counters = isBase
      ? "{\"existing\":10,\"zero_to_five\":0}"
      : "{\"existing\":10,\"new_counter\":42,\"zero_to_five\":5}";
    string rec =
      "{\"bench\":\"bench_fake\",\"case\":\"fake_case\",\"host\":\"test-host\",\"cpu\":\"test-cpu\",\"power\":\"ac\"," +
      "\"ns\":{\"p10\":100.0,\"median\":110.0,\"mean\":112.0},\"noise\":0.01,\"allocs\":0," +
      "\"mem\":{\"heap\":1024,\"private_ws\":2048},\"counters\":" + counters +
      ",\"metrics\":{},\"top_self\":[[\"fn_a\",50.0]]}\n";
    if (!string.IsNullOrEmpty(jsonOut)) File.AppendAllText(jsonOut, rec, Encoding.UTF8);
    return 0;
  }

  static int RunFlame(string[] args) {
    string mode = args.Length > 0 ? args[0] : "";
    string failMode = Env("IW_FLAME_FAIL");
    if (mode == "diff") {
      if (failMode == "diff") { Console.Error.WriteLine("simulated flame diff error"); return 2; }
      if (args.Length > 3) File.WriteAllText(args[3], "<html>diff</html>", Encoding.UTF8);
      return 0;
    }
    if (mode == "topdiff") {
      if (failMode == "topdiff") { Console.Error.WriteLine("simulated flame topdiff error"); return 3; }
      Console.WriteLine("  +0.1% fn_a");
      return 0;
    }
    return 1;
  }

  static int RunEdgeRefBrowser(string[] args) {
    string ud = null, shot = null, url = null;
    foreach (string a in args) {
      if (a.StartsWith("--user-data-dir=")) ud = a.Substring("--user-data-dir=".Length);
      else if (a.StartsWith("--screenshot=")) shot = a.Substring("--screenshot=".Length);
      else if (a.StartsWith("file:///")) url = a;
      else if (!a.StartsWith("--")) { Console.Error.WriteLine("unexpected split arg: " + a); return 11; }
    }
    if (ud == null || shot == null || url == null) { Console.Error.WriteLine("missing expected args"); return 12; }
    if (!ud.Contains("dir with spaces") || !shot.Contains("dir with spaces")) {
      Console.Error.WriteLine("path truncated: ud=" + ud + " shot=" + shot);
      return 13;
    }
    File.WriteAllBytes(shot, new byte[] { 0x89, 0x50, 0x4E, 0x47 });
    return 0;
  }

  static int RunLayoutBrowser(string[] args) {
    string ud = null, url = null;
    foreach (string a in args) {
      if (a.StartsWith("--user-data-dir=")) ud = a.Substring("--user-data-dir=".Length);
      else if (a.StartsWith("file:///")) url = a;
      else if (!a.StartsWith("--")) { Console.Error.WriteLine("unexpected split arg: " + a); return 21; }
    }
    if (ud == null || url == null || !ud.Contains("dir with spaces")) {
      Console.Error.WriteLine("bad layout args: ud=" + ud + " url=" + url);
      return 22;
    }
    Console.WriteLine("<html><body><pre id=\"out\">[]</pre></body></html>");
    return 0;
  }

  static int RunGallery(string[] args) {
    string report = null, bench = null;
    for (int i = 0; i < args.Length; i++) {
      if (args[i] == "--mem-report" && i + 1 < args.Length) report = args[++i];
      else if (args[i] == "--bench" && i + 1 < args.Length) bench = args[++i];
      else if (args[i] == "--size" && i + 1 < args.Length) i++;
      else if (args[i] == "--cpu" || args[i] == "--no-driver-threads") { }
      else { Console.Error.WriteLine("unexpected split arg: " + args[i]); return 9; }
    }
    if (report == null || !report.Contains("dir with spaces")) {
      Console.Error.WriteLine("truncated report path: " + report);
      return 10;
    }
    if (bench != null && !bench.Contains("dir with spaces")) {
      Console.Error.WriteLine("truncated bench path: " + bench);
      return 11;
    }
    string txt =
      "window 1280x720 px\n" +
      "at the last checkpoint: 12.5 MB private resident, 24.0 MB commit, 4.0 MB ours\n" +
      "  our heap: 2.0 MB resident  3.0 MB committed\n" +
      "  process heap: 1.0 MB resident  1.5 MB committed\n" +
      "  images: 0.5 MB resident  0.5 MB committed\n" +
      "  other private: 1.0 MB resident  1.0 MB committed\n" +
      "GPU (Fake): 8.0 MB local\n" +
      "UI footprint: 100 elements 10.0 KB in all (100 bytes per element)\n";
    File.WriteAllText(report, txt, Encoding.UTF8);
    return 0;
  }

  static Process SpawnChildSleeper() {
    var psi = new ProcessStartInfo(Process.GetCurrentProcess().MainModule.FileName);
    psi.UseShellExecute = false;
    psi.CreateNoWindow = true;
    psi.EnvironmentVariables["IW_TEST_ROLE"] = "child_sleep";
    return Process.Start(psi);
  }

  static int RunIconsBrowser(string[] args) {
    string ud = null;
    foreach (string a in args) {
      if (a.StartsWith("--user-data-dir=")) ud = a.Substring("--user-data-dir=".Length);
      else if (a != "about:blank" && !a.StartsWith("--")) { Console.Error.WriteLine("split arg: " + a); return 31; }
    }
    if (ud == null || !ud.Contains("dir with spaces")) { Console.Error.WriteLine("bad ud: " + ud); return 32; }
    Directory.CreateDirectory(ud);
    Process child = SpawnChildSleeper();
    string pidsFile = Env("IW_PIDS_FILE");
    if (!string.IsNullOrEmpty(pidsFile)) {
      File.WriteAllText(pidsFile, Process.GetCurrentProcess().Id + "," + child.Id, Encoding.ASCII);
    }
    string okFile = Env("IW_ARGS_OK_FILE");
    if (!string.IsNullOrEmpty(okFile)) File.WriteAllText(okFile, ud, Encoding.UTF8);
    // Reserve an unused ephemeral port and immediately close it so Invoke-RestMethod gets fast ECONNREFUSED.
    TcpListener tl = new TcpListener(IPAddress.Loopback, 0);
    tl.Start();
    int port = ((IPEndPoint)tl.LocalEndpoint).Port;
    tl.Stop();
    File.WriteAllText(Path.Combine(ud, "DevToolsActivePort"), port + "\n/devtools/browser/test\n", Encoding.ASCII);
    Thread.Sleep(60000);
    return 0;
  }

  static int RunDecoBrowser(string[] args) {
    Process child = SpawnChildSleeper();
    string pidsFile = Env("IW_PIDS_FILE");
    if (!string.IsNullOrEmpty(pidsFile)) {
      File.WriteAllText(pidsFile, Process.GetCurrentProcess().Id + "," + child.Id, Encoding.ASCII);
    }
    Thread.Sleep(60000);
    return 0;
  }

  static int RunLayerProbe(string[] args) {
    if (args.Length >= 2 && args[1] == "time") {
      Console.WriteLine("cold 2.0 1.0");
      for (int i = 0; i < 64; i++) Console.WriteLine("frame 1.0 0.5");
      for (int i = 0; i < 8; i++) Console.WriteLine("batch 1.5");
      return 0;
    }
    return 0;
  }

  static int RunPlatformDemo(string[] args) {
    if (args.Length > 0 && args[0] == "--paste") {
      string clipRoot = Env("IW_CLIP_ROOT");
      Console.WriteLine("html: <p>caf&eacute; <b>bold</b></p>");
      Console.WriteLine("png: 123 bytes, 33 x 21");
      Console.WriteLine("file: " + clipRoot + "\\build.bat");
      Console.WriteLine("file: " + clipRoot + "\\tools");
    }
    return 0;
  }

  static int RunFakePowershell(string[] args) {
    string enc = null;
    for (int i = 0; i < args.Length; i++) {
      if (string.Equals(args[i], "-EncodedCommand", StringComparison.OrdinalIgnoreCase) && i + 1 < args.Length) {
        enc = args[i + 1];
      }
    }
    if (enc == null) { Console.Error.WriteLine("missing -EncodedCommand"); return 41; }
    string script = Encoding.Unicode.GetString(Convert.FromBase64String(enc));
    // Parse-only check using real Windows PowerShell 5.1 parser (never executes, never touches clipboard).
    string realPs = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.System),
                                 @"WindowsPowerShell\v1.0\powershell.exe");
    string checkCode =
      "$s = [Text.Encoding]::Unicode.GetString([Convert]::FromBase64String('" + enc + "')); " +
      "$t = $null; $e = $null; " +
      "[void][System.Management.Automation.Language.Parser]::ParseInput($s, [ref]$t, [ref]$e); " +
      "if ($e.Count -gt 0) { $e | ForEach-Object { [Console]::Error.WriteLine($_.Message) }; exit 2 }";
    string checkEnc = Convert.ToBase64String(Encoding.Unicode.GetBytes(checkCode));
    var psi = new ProcessStartInfo(realPs, "-NoProfile -EncodedCommand " + checkEnc);
    psi.UseShellExecute = false;
    psi.CreateNoWindow = true;
    psi.RedirectStandardError = true;
    using (Process pp = Process.Start(psi)) {
      string err = pp.StandardError.ReadToEnd();
      pp.WaitForExit();
      if (pp.ExitCode != 0) {
        Console.Error.WriteLine("PS parse error: " + err);
        return 42;
      }
    }
    string resp = "";
    if (script.Contains("GetText()")) {
      resp = "inkwell platform demo: caf\u00e9 \u65e5\u672c \U0001f600\r\nsecond line";
    } else if (script.Contains("RawClip")) {
      resp = "<p><b>inkwell</b> platform demo: <i>caf\u00e9</i> \u65e5\u672c \U0001f600</p><ul><li>second line</li></ul>";
    } else if (script.Contains("application/x-inkwell-demo")) {
      resp = "{\"demo\": \"custom data\"}";
    } else if (script.Contains("GetData(\"PNG\")")) {
      resp = "64x48";
    }
    Console.WriteLine(Convert.ToBase64String(Encoding.UTF8.GetBytes(resp)));
    return 0;
  }
}
'@
[IO.File]::WriteAllText($helperCs, $helperSrc)
$cscOut = & $csc /nologo /optimize /out:$helperExe $helperCs 2>&1
if ($LASTEXITCODE) { throw "csc failed:`n$($cscOut -join "`n")" }

function Run-PS([string]$exe, [string[]]$arguments, [hashtable]$envOverrides = @{}, [string]$cwd = $root) {
  $psi = New-Object Diagnostics.ProcessStartInfo $exe
  $psi.UseShellExecute = $false
  $psi.CreateNoWindow = $true
  $psi.WorkingDirectory = $cwd
  $psi.RedirectStandardOutput = $true
  $psi.RedirectStandardError = $true
  $q = @($arguments | ForEach-Object {
    if ($_.Length -gt 0 -and $_ -notmatch '[\s"]') { $_ }
    else { '"' + ($_ -replace '(\\*)"', '$1$1\"' -replace '(\\+)$', '$1$1') + '"' }
  })
  $psi.Arguments = $q -join ' '
  foreach ($k in $envOverrides.Keys) {
    if ($null -eq $envOverrides[$k]) { [void]$psi.EnvironmentVariables.Remove($k) }
    else { $psi.EnvironmentVariables[$k] = [string]$envOverrides[$k] }
  }
  $p = [Diagnostics.Process]::Start($psi)
  try {
    $outTask = $p.StandardOutput.ReadToEndAsync()
    $errTask = $p.StandardError.ReadToEndAsync()
    if (-not $p.WaitForExit(60000)) {
      & taskkill.exe /T /F /PID $p.Id 2>$null | Out-Null
      $p.WaitForExit()
      return [pscustomobject]@{ Code = -1; StdOut = ''; StdErr = 'TIMEOUT' }
    }
    return [pscustomobject]@{ Code = $p.ExitCode; StdOut = $outTask.Result; StdErr = $errTask.Result }
  } finally {
    $p.Dispose()
  }
}

function Is-Alive([int]$pid_) {
  $null -ne (Get-Process -Id $pid_ -ErrorAction SilentlyContinue)
}

function Kill-IfAlive([int[]]$pids) {
  foreach ($id in $pids) {
    if (Is-Alive $id) { Stop-Process -Id $id -Force -ErrorAction SilentlyContinue }
  }
}

  $ps51 = Join-Path $env:SystemRoot 'System32\WindowsPowerShell\v1.0\powershell.exe'
  $pwshCmd = Get-Command pwsh.exe -ErrorAction SilentlyContinue
  $pyCmd = Get-Command python.exe -ErrorAction SilentlyContinue
  if (-not $pyCmd) { throw 'python.exe not found' }
  $pyExe = $pyCmd.Source

  $psScripts = @(
    'tools\bench.ps1', 'tools\perf.ps1', 'tools\edge_reference.ps1', 'tools\layout_fixtures.ps1',
    'tools\memmap.ps1', 'tools\icons_reference.ps1', 'tools\d3d11_layer_probe.ps1',
    'tools\clipboard_interop.ps1', 'tools\startup.ps1'
  )
  $pyScripts = @('tools\edge_text_measure.py', 'tools\gen_bidi_tests.py')

  # 1. Parse check under Windows PowerShell 5.1, PowerShell 7+ (if installed), and python py_compile.
  $script:caseName = 'parse_ps51_all_scripts'
  $parseCmd = '$errs = @(); foreach ($f in ' + (($psScripts | ForEach-Object { "'" + (Join-Path $root $_).Replace("'", "''") + "'" }) -join ',') + ') { ' +
              '$t = $null; $e = $null; [void][System.Management.Automation.Language.Parser]::ParseFile($f, [ref]$t, [ref]$e); ' +
              'if ($e.Count) { $errs += ($f + ": " + (($e | ForEach-Object { $_.Message }) -join "; ")) } }; ' +
              'if ($errs.Count) { $errs -join "`n"; exit 1 }'
  $r = Run-PS $ps51 @('-NoProfile', '-Command', $parseCmd)
  Check ($r.Code -eq 0) ($r.StdOut + $r.StdErr)

  if ($pwshCmd) {
    $script:caseName = 'parse_ps7_all_scripts'
    $r = Run-PS $pwshCmd.Source @('-NoProfile', '-Command', $parseCmd)
    Check ($r.Code -eq 0) ($r.StdOut + $r.StdErr)
  }

  $script:caseName = 'py_compile_all_scripts'
  $pycDir = Join-Path $case 'pyc'
  New-Item -ItemType Directory -Force $pycDir | Out-Null
  $pyCompileCode = 'import os, py_compile, sys; out=sys.argv[1]; ' +
                   '[py_compile.compile(p, cfile=os.path.join(out, os.path.basename(p)+"c"), doraise=True) for p in sys.argv[2:]]'
  $r = Run-PS $pyExe (@('-c', $pyCompileCode, $pycDir) + @($pyScripts | ForEach-Object { Join-Path $root $_ }))
  Check ($r.Code -eq 0) ($r.StdOut + $r.StdErr)

  # 2. Finding #3: bench.ps1 Median single-element unwrapping on -Runs 1.
  $benchCase = Join-Path $case 'bench_case'
  New-Item -ItemType Directory -Force (Join-Path $benchCase 'tools'), (Join-Path $benchCase 'build\release') | Out-Null
  Copy-Item (Join-Path $root 'tools\bench.ps1') (Join-Path $benchCase 'tools\')
  Copy-Item (Join-Path $root 'tools\benchlog.ps1') (Join-Path $benchCase 'tools\')
  Copy-Item $helperExe (Join-Path $benchCase 'build\release\spike.exe')

  $script:caseName = 'bench_runs_1_median'
  $medianProbe = @'
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$t = $null; $e = $null
$ast = [System.Management.Automation.Language.Parser]::ParseFile($args[0], [ref]$t, [ref]$e)
$fn = $ast.Find({ param($n) $n -is [System.Management.Automation.Language.FunctionDefinitionAst] -and $n.Name -eq 'Median' }, $true)
if (-not $fn) { throw 'Median function not found' }
Invoke-Expression $fn.Extent.Text
$m1 = Median @(42.0)
$m2 = Median @(10.0, 20.0)
if ($m1 -ne 42.0 -or $m2 -ne 15.0) { throw "unexpected medians: $m1, $m2" }
Write-Output 'MEDIAN_OK'
'@
  $medianProbePath = Join-Path $case 'median_probe.ps1'
  [IO.File]::WriteAllText($medianProbePath, $medianProbe)
  $rm = Run-PS $ps51 @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', $medianProbePath, (Join-Path $root 'tools\bench.ps1'))
  $r = Run-PS $ps51 @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', (Join-Path $benchCase 'tools\bench.ps1'),
                      '-NoBuild', '-Runs', '1', '-IdleSeconds', '1') @{ TEMP = $tmpDir; TMP = $tmpDir; IW_TEST_ROLE = 'spike' } $benchCase
  Check ($rm.Code -eq 0 -and $rm.StdOut -match 'MEDIAN_OK' -and $r.Code -eq 0 -and $r.StdOut -match 'Startup, ms' -and $r.StdOut -match 'Idle 1 s:') `
        ("strict=($($rm.Code)) $($rm.StdErr.Trim()) | run1=($($r.Code)) $($r.StdErr.Trim())")

  # 3. Finding #7a: bench.ps1 -IdleSeconds validation rejects 0 and negative values at parameter binding.
  $script:caseName = 'bench_idle_seconds_validation'
  $r0 = Run-PS $ps51 @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', (Join-Path $root 'tools\bench.ps1'),
                       '-NoBuild', '-IdleSeconds', '0')
  $rNeg = Run-PS $ps51 @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', (Join-Path $root 'tools\bench.ps1'),
                         '-NoBuild', '-IdleSeconds', '-5')
  Check ($r0.Code -ne 0 -and ($r0.StdErr + $r0.StdOut) -match 'IdleSeconds' -and
         $rNeg.Code -ne 0 -and ($rNeg.StdErr + $rNeg.StdOut) -match 'IdleSeconds') `
        ("r0=($($r0.Code)) $($r0.StdErr.Trim()) | rNeg=($($rNeg.Code)) $($rNeg.StdErr.Trim())")

  # 4. Finding #7b: bench.ps1 guards $mhz -gt 0 against null / 0 registry values (no Infinity / NaN).
  $script:caseName = 'bench_null_and_zero_mhz'
  $benchSrc = [IO.File]::ReadAllText((Join-Path $root 'tools\bench.ps1'))
  $nullMhzScript = Join-Path $benchCase 'tools\bench_null_mhz.ps1'
  $zeroMhzScript = Join-Path $benchCase 'tools\bench_zero_mhz.ps1'
  [IO.File]::WriteAllText($nullMhzScript, $benchSrc.Replace(
    'HKEY_LOCAL_MACHINE\HARDWARE\DESCRIPTION\System\CentralProcessor\0',
    'HKEY_CURRENT_USER\Software\IwBenchMissingKey_9f2a'))
  [IO.File]::WriteAllText($zeroMhzScript, $benchSrc.Replace(
    "'HKEY_LOCAL_MACHINE\HARDWARE\DESCRIPTION\System\CentralProcessor\0', '~MHz', 0",
    "'HKEY_CURRENT_USER\Software', 'IwBenchMissingVal_9f2a', 0"))
  $rNull = Run-PS $ps51 @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', $nullMhzScript,
                          '-NoBuild', '-Runs', '2', '-IdleSeconds', '1') @{ TEMP = $tmpDir; TMP = $tmpDir; IW_TEST_ROLE = 'spike' } $benchCase
  $rZero = Run-PS $ps51 @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', $zeroMhzScript,
                          '-NoBuild', '-Runs', '2', '-IdleSeconds', '1') @{ TEMP = $tmpDir; TMP = $tmpDir; IW_TEST_ROLE = 'spike' } $benchCase
  $badPat = "($([char]0x221E)|$([char]0xFFFD)|\bInfinity\b|\bNaN\b|at 0 MHz|at  MHz)"
  $badNull = ($rNull.StdOut + $rNull.StdErr) -match $badPat
  $badZero = ($rZero.StdOut + $rZero.StdErr) -match $badPat
  Check ($rNull.Code -eq 0 -and -not $badNull -and $rNull.StdOut -match 'Idle 1 s:' -and
         $rZero.Code -eq 0 -and -not $badZero -and $rZero.StdOut -match 'Idle 1 s:') `
        ("null=($($rNull.Code)) $(($rNull.StdOut -split "`n" | Select-String 'Idle') -join '') $($rNull.StdErr.Trim()) | " +
         "zero=($($rZero.Code)) $(($rZero.StdOut -split "`n" | Select-String 'Idle') -join '') $($rZero.StdErr.Trim())")

  # 5. Finding #5: perf.ps1 -Against skips missing ($null) baseline counters instead of emitting 0->X.
  $perfCase = Join-Path $case 'perf_case'
  New-Item -ItemType Directory -Force (Join-Path $perfCase 'tools'), (Join-Path $perfCase 'build\release\bench') | Out-Null
  Copy-Item (Join-Path $root 'tools\perf.ps1') (Join-Path $perfCase 'tools\')
  Copy-Item (Join-Path $root 'tools\benchlog.ps1') (Join-Path $perfCase 'tools\')
  Copy-Item $helperExe (Join-Path $perfCase 'build\release\bench\bench_fake.exe')
  Copy-Item $helperExe (Join-Path $perfCase 'build\release\bench\flame.exe')
  & git -C $perfCase init -q
  & git -C $perfCase config user.email 'test@example.invalid'
  & git -C $perfCase config user.name 'test'
  & git -C $perfCase commit --allow-empty -q -m 'init'
  $sha = (& git -C $perfCase rev-parse --short HEAD).Trim()
  $baseBenchDir = Join-Path $perfCase "build\perf\base-$sha\src\build\release\bench"
  New-Item -ItemType Directory -Force $baseBenchDir | Out-Null
  Copy-Item $helperExe (Join-Path $baseBenchDir 'bench_fake.exe')
  Set-Content (Join-Path $perfCase "build\perf\base-$sha\built") $sha

  $script:caseName = 'perf_null_baseline_counter'
  $r = Run-PS $ps51 @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', (Join-Path $perfCase 'tools\perf.ps1'),
                      '-NoBuild', '-Against', 'HEAD', '-Runs', '1', '-Seconds', '0.01') @{ IW_TEST_ROLE = '' } $perfCase
  Check ($r.Code -eq 0 -and $r.StdOut -notmatch 'new_counter' -and $r.StdOut -match 'zero_to_five 0->5') `
        ("code=$($r.Code) out=$($r.StdOut.Trim()) err=$($r.StdErr.Trim())")

  # 6. Finding #6: perf.ps1 checks $LASTEXITCODE after flame.exe diff and flame.exe topdiff.
  $baseFlame = Join-Path $perfCase 'baseline_flame'
  New-Item -ItemType Directory -Force $baseFlame | Out-Null
  Set-Content (Join-Path $baseFlame 'bench_fake.folded') 'fn_a 10'

  $script:caseName = 'perf_flame_diff_exitcode'
  $rDiff = Run-PS $ps51 @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', (Join-Path $perfCase 'tools\perf.ps1'),
                          '-NoBuild', '-Runs', '1', '-Seconds', '0.01', '-Flame', '-Baseline', $baseFlame) `
                          @{ IW_FLAME_FAIL = 'diff'; IW_TEST_ROLE = '' } $perfCase
  Check ($rDiff.Code -ne 0) ("expected non-zero exit when flame diff fails, got code=$($rDiff.Code)")

  $script:caseName = 'perf_flame_topdiff_exitcode'
  $rTop = Run-PS $ps51 @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', (Join-Path $perfCase 'tools\perf.ps1'),
                         '-NoBuild', '-Runs', '1', '-Seconds', '0.01', '-Flame', '-Baseline', $baseFlame) `
                         @{ IW_FLAME_FAIL = 'topdiff'; IW_TEST_ROLE = '' } $perfCase
  Check ($rTop.Code -ne 0) ("expected non-zero exit when flame topdiff fails, got code=$($rTop.Code)")

  $script:caseName = 'perf_flame_success'
  $rOk = Run-PS $ps51 @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', (Join-Path $perfCase 'tools\perf.ps1'),
                        '-NoBuild', '-Runs', '1', '-Seconds', '0.01', '-Flame', '-Baseline', $baseFlame) `
                        @{ IW_FLAME_FAIL = ''; IW_TEST_ROLE = '' } $perfCase
  Check ($rOk.Code -eq 0 -and $rOk.StdOut -match 'Self time changes') ("code=$($rOk.Code) err=$($rOk.StdErr.Trim())")

  # 7. Finding #2a: edge_reference.ps1 quotes paths with spaces in Start-Process -ArgumentList.
  $spaceRoot = Join-Path $case 'dir with spaces'
  New-Item -ItemType Directory -Force (Join-Path $spaceRoot 'tools'), (Join-Path $spaceRoot 'tests\data'),
                                      (Join-Path $spaceRoot 'tests\layout'), (Join-Path $spaceRoot 'build\release') | Out-Null
  Copy-Item (Join-Path $root 'tools\edge_reference.ps1') (Join-Path $spaceRoot 'tools\')
  Set-Content (Join-Path $spaceRoot 'tests\data\shadows.html') '<html></html>'
  $edgeFake = Join-Path $case 'fake_edge_ref.exe'
  Copy-Item $helperExe $edgeFake

  $script:caseName = 'edge_reference_spaces'
  $r = Run-PS $ps51 @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', (Join-Path $spaceRoot 'tools\edge_reference.ps1'),
                      '-Page', 'shadows', '-Browser', $edgeFake) @{ IW_TEST_ROLE = 'edge_ref_browser' } $spaceRoot
  Check ($r.Code -eq 0 -and (Test-Path (Join-Path $spaceRoot 'tests\data\shadows.png'))) `
        ("code=$($r.Code) out=$($r.StdOut.Trim()) err=$($r.StdErr.Trim())")

  # 8. Finding #2b: layout_fixtures.ps1 quotes paths with spaces in Start-Process -ArgumentList.
  Copy-Item (Join-Path $root 'tools\layout_fixtures.ps1') (Join-Path $spaceRoot 'tools\')
  Set-Content (Join-Path $spaceRoot 'tests\layout\flex_basic.html') '<div data-fixture="f"></div>'
  $fakePf = Join-Path $case 'fake pf'
  $fakeEdgeDir = Join-Path $fakePf 'Microsoft\Edge\Application'
  New-Item -ItemType Directory -Force $fakeEdgeDir | Out-Null
  Copy-Item $helperExe (Join-Path $fakeEdgeDir 'msedge.exe')

  $script:caseName = 'layout_fixtures_spaces'
  $r = Run-PS $ps51 @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', (Join-Path $spaceRoot 'tools\layout_fixtures.ps1'),
                      '-Filter', 'flex') @{ 'ProgramFiles(x86)' = $fakePf; ProgramFiles = $fakePf; IW_TEST_ROLE = 'layout_browser' } $spaceRoot
  Check ($r.Code -eq 0 -and $r.StdOut -match 'Generated by tools/layout_fixtures.ps1') `
        ("code=$($r.Code) out=$($r.StdOut.Trim()) err=$($r.StdErr.Trim())")

  # 9. Finding #2c: memmap.ps1 quotes paths with spaces in Start-Process -ArgumentList.
  Copy-Item (Join-Path $root 'tools\memmap.ps1') (Join-Path $spaceRoot 'tools\')
  Copy-Item (Join-Path $root 'tools\benchlog.ps1') (Join-Path $spaceRoot 'tools\')
  Copy-Item $helperExe (Join-Path $spaceRoot 'build\release\gallery.exe')

  $script:caseName = 'memmap_scenarios_spaces'
  $r = Run-PS $ps51 @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', (Join-Path $spaceRoot 'tools\memmap.ps1'),
                      '-Scenarios') @{ IW_TEST_ROLE = '' } $spaceRoot
  Check ($r.Code -eq 0 -and $r.StdOut -match 'after_script') `
        ("code=$($r.Code) out=$($r.StdOut.Trim()) err=$($r.StdErr.Trim())")

  $script:caseName = 'memmap_launch_spaces'
  $launchOut = Join-Path $case 'launch_args.txt'
  $spacedArg = Join-Path $spaceRoot 'some file.txt'
  $r = Run-PS $ps51 @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', (Join-Path $spaceRoot 'tools\memmap.ps1'),
                      '-Launch', $helperExe, '-Arguments', $spacedArg, '-Wait', '0.5') `
                    @{ IW_TEST_ROLE = 'launch_check'; IW_LAUNCH_OUT = $launchOut } $spaceRoot
  $gotArgs = @(if (Test-Path $launchOut) { Get-Content $launchOut })
  Check ($r.Code -eq 0 -and $gotArgs.Count -eq 1 -and $gotArgs[0] -eq $spacedArg) `
        ("code=$($r.Code) gotArgs=[$($gotArgs -join ' | ')] err=$($r.StdErr.Trim())")

  $script:caseName = 'memmap_launch_null_args'
  $nullOut = Join-Path $case 'launch_null_args.txt'
  $nullCmd = "& '" + (Join-Path $spaceRoot 'tools\memmap.ps1').Replace("'", "''") + "' -Launch '" + $helperExe.Replace("'", "''") + "' -Arguments `$null -Wait 0.5"
  $r = Run-PS $ps51 @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-Command', $nullCmd) `
                    @{ IW_TEST_ROLE = 'launch_check'; IW_LAUNCH_OUT = $nullOut } $spaceRoot
  $gotNullArgs = @(if (Test-Path $nullOut) { Get-Content $nullOut })
  Check ($r.Code -eq 0 -and $gotNullArgs.Count -eq 0) `
        ("code=$($r.Code) gotNullArgs=[$($gotNullArgs -join ' | ')] (count=$($gotNullArgs.Count)) err=$($r.StdErr.Trim())")

  # 10. Finding #8: icons_reference.ps1 works on PS 5.1 and PS 7+ without leaking browser/child processes.
  $shells = @([pscustomobject]@{ Name = 'ps51'; Exe = $ps51 })
  if ($pwshCmd) { $shells += [pscustomobject]@{ Name = 'ps7'; Exe = $pwshCmd.Source } }
  foreach ($sh in $shells) {
    $shName = $sh.Name; $shExe = $sh.Exe
    $script:caseName = "icons_reference_${shName}_no_leak"
    $iconsCache = Join-Path $spaceRoot ("icons-cache-$shName")
    New-Item -ItemType Directory -Force $iconsCache | Out-Null
    $pidsFile = Join-Path $case "icons-pids-$shName.txt"
    $argsOkFile = Join-Path $case "icons-args-$shName.txt"
    Remove-Item $pidsFile, $argsOkFile -ErrorAction SilentlyContinue
    $driver = @'
$ErrorActionPreference = 'Stop'
$Icons = [Collections.Generic.List[string]]::new()
$Icons.Add('check')
foreach ($n in 'chevron-down','chevrons-up-down','x','plus','menu','search','ellipsis','grip-vertical',
  'loader-circle','circle-check','circle-exclamation-point','calendar','copy','trash','pencil','settings',
  'user','sun','moon','house','bell','star','heart','eye','link-horizontal','image','letter-b','italic',
  'external-link','triangle-exclamation-point','vault','audio-waveform','circle','bookmark','square') { $Icons.Add($n) }
$Svg = @{}
foreach ($n in $Icons) { $Svg[$n] = '<svg xmlns="http://www.w3.org/2000/svg" width="24" height="24"></svg>' }
$Root = $env:IW_ICONS_ROOT
$Cache = $env:IW_ICONS_CACHE
. $env:IW_ICONS_SCRIPT
'@
    $driverPath = Join-Path $case "icons_driver_$shName.ps1"
    [IO.File]::WriteAllText($driverPath, $driver)
    $r = Run-PS $shExe @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', $driverPath) @{
      'ProgramFiles(x86)' = $fakePf
      ProgramFiles = $fakePf
      IW_TEST_ROLE = 'icons_browser'
      IW_PIDS_FILE = $pidsFile
      IW_ARGS_OK_FILE = $argsOkFile
      IW_ICONS_ROOT = $spaceRoot
      IW_ICONS_CACHE = $iconsCache
      IW_ICONS_SCRIPT = (Join-Path $root 'tools\icons_reference.ps1')
    } $spaceRoot
    $leaked = @()
    if (Test-Path $pidsFile) {
      $pids = @((Get-Content $pidsFile -Raw).Trim().Split(',') | ForEach-Object { [int]$_ })
      Start-Sleep -Milliseconds 150
      foreach ($id in $pids) { if (Is-Alive $id) { $leaked += $id } }
      Kill-IfAlive $pids
    }
    $errText = $r.StdErr + $r.StdOut
    $noPs51Error = ($errText -notmatch 'null-valued expression') -and ($errText -notmatch 'overload for "Kill"')
    $profileLeft = @(Get-ChildItem $iconsCache -Directory -Filter 'profile-*' -ErrorAction SilentlyContinue)
    Check ((Test-Path $argsOkFile) -and $noPs51Error -and $leaked.Count -eq 0 -and $profileLeft.Count -eq 0) `
          ("argsOk=$(Test-Path $argsOkFile) noPs51Err=$noPs51Error leaked=$($leaked -join ',') profileLeft=$($profileLeft.Count) err=$($errText.Trim())")
  }

  # 11a. Finding #9a: edge_text_measure.py checks returncode in run_page.
  $script:caseName = 'edge_text_measure_run_page_returncode'
  $pyTest1 = Join-Path $case 'test_etm_rc.py'
  $pyTest1Src = @'
import os, subprocess, sys
from unittest.mock import patch

root, tmp = sys.argv[1:3]
sys.path.insert(0, os.path.join(root, "tools"))
import edge_text_measure as etm

fake_done = subprocess.CompletedProcess(args=["browser"], returncode=2, stdout='<pre id="out">{"ok":1}</pre>', stderr="boom")
with patch.object(etm.subprocess, "run", return_value=fake_done):
    try:
        etm.run_page({"widths": []}, tmp, "1")
        sys.exit("run_page ignored non-zero exit code")
    except (RuntimeError, subprocess.CalledProcessError) as exc:
        if "2" not in str(exc) and getattr(exc, "returncode", None) != 2:
            sys.exit("unexpected error message: %s" % exc)
print("ETM_RC_OK")
'@
  [IO.File]::WriteAllText($pyTest1, $pyTest1Src)
  $etmTmp = Join-Path $case 'etm_tmp'
  New-Item -ItemType Directory -Force $etmTmp | Out-Null
  $r = Run-PS $pyExe @($pyTest1, $root, $etmTmp) @{ PYTHONDONTWRITEBYTECODE = '1' }
  Check ($r.Code -eq 0 -and $r.StdOut -match 'ETM_RC_OK') `
        ("code=$($r.Code) out=$($r.StdOut.Trim()) err=$($r.StdErr.Trim())")

  # 11b. Finding #9b: edge_text_measure.py kills browser process tree in finally on KeyboardInterrupt.
  $script:caseName = 'edge_text_measure_cleanup_on_interrupt'
  $pyTest2 = Join-Path $case 'test_etm_kill.py'
  $pyTest2Src = @'
import os, sys, time
from unittest.mock import patch

root, tmp, fake_exe, pids_file = sys.argv[1:5]
sys.path.insert(0, os.path.join(root, "tools"))
import edge_text_measure as etm

real_sleep = time.sleep
def interrupt_once(_sec):
    deadline = time.time() + 5.0
    while not os.path.exists(pids_file) and time.time() < deadline:
        real_sleep(0.05)
    raise KeyboardInterrupt("simulated ctrl-c")

env_prev = os.environ.get("IW_TEST_ROLE")
pids_prev = os.environ.get("IW_PIDS_FILE")
os.environ["IW_TEST_ROLE"] = "deco_browser"
os.environ["IW_PIDS_FILE"] = pids_file
try:
    with patch.object(etm, "EDGE", fake_exe), patch.object(etm.time, "sleep", interrupt_once):
        try:
            etm.measure_decorations([{"dsf": 1, "family": 0, "size": 12, "line": 1, "thickness": 0, "offset": 0}], tmp)
            sys.exit("measure_decorations did not propagate KeyboardInterrupt")
        except KeyboardInterrupt:
            pass
finally:
    if env_prev is None: os.environ.pop("IW_TEST_ROLE", None)
    else: os.environ["IW_TEST_ROLE"] = env_prev
    if pids_prev is None: os.environ.pop("IW_PIDS_FILE", None)
    else: os.environ["IW_PIDS_FILE"] = pids_prev

print("ETM_KILL_OK")
'@
  [IO.File]::WriteAllText($pyTest2, $pyTest2Src)
  $etmPids = Join-Path $case 'etm_pids.txt'
  $r = Run-PS $pyExe @($pyTest2, $root, $etmTmp, $helperExe, $etmPids) @{ PYTHONDONTWRITEBYTECODE = '1' }
  $etmLeaked = @()
  if (Test-Path $etmPids) {
    $pids = @((Get-Content $etmPids -Raw).Trim().Split(',') | ForEach-Object { [int]$_ })
    Start-Sleep -Milliseconds 150
    foreach ($id in $pids) { if (Is-Alive $id) { $etmLeaked += $id } }
    Kill-IfAlive $pids
  }
  Check ($r.Code -eq 0 -and $r.StdOut -match 'ETM_KILL_OK' -and (Test-Path $etmPids) -and $etmLeaked.Count -eq 0) `
        ("code=$($r.Code) leaked=$($etmLeaked -join ',') out=$($r.StdOut.Trim()) err=$($r.StdErr.Trim())")

  # 12. Finding #10: d3d11_layer_probe.ps1 has no hardcoded user path and honors optional IW_BENCH_WINDOW.
  $script:caseName = 'd3d11_layer_probe_no_hardcoded_path'
  $probeSrc = [IO.File]::ReadAllText((Join-Path $root 'tools\d3d11_layer_probe.ps1'))
  $probeCase = Join-Path $case 'probe_case'
  New-Item -ItemType Directory -Force (Join-Path $probeCase 'tools'), (Join-Path $probeCase 'build\release') | Out-Null
  Copy-Item (Join-Path $root 'tools\d3d11_layer_probe.ps1') (Join-Path $probeCase 'tools\')
  Copy-Item $helperExe (Join-Path $probeCase 'build\release\d3d11_layer_probe.exe')
  $probeOut1 = Join-Path $probeCase 'out1'
  $probeOut2 = Join-Path $probeCase 'out2'
  $probeOut3 = Join-Path $probeCase 'out3'
  $rUnset = Run-PS $ps51 @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', (Join-Path $probeCase 'tools\d3d11_layer_probe.ps1'),
                           '-Mode', 'time', '-Rounds', '1', '-Variants', 'none', '-Out', $probeOut1) `
                           @{ IW_BENCH_WINDOW = $null; IW_TEST_ROLE = '' } $probeCase
  $rMissing = Run-PS $ps51 @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', (Join-Path $probeCase 'tools\d3d11_layer_probe.ps1'),
                             '-Mode', 'time', '-Rounds', '1', '-Variants', 'none', '-Out', $probeOut2) `
                             @{ IW_BENCH_WINDOW = (Join-Path $probeCase 'does_not_exist'); IW_TEST_ROLE = '' } $probeCase
  $rSpace = Run-PS $ps51 @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', (Join-Path $probeCase 'tools\d3d11_layer_probe.ps1'),
                           '-Mode', 'time', '-Rounds', '1', '-Variants', 'none', '-Out', $probeOut3) `
                           @{ IW_BENCH_WINDOW = '   '; IW_TEST_ROLE = '' } $probeCase
  $noHardcoded = ($probeSrc -notmatch 'C:\\Users\\') -and ($probeSrc -match 'IW_BENCH_WINDOW')
  Check ($noHardcoded -and $rUnset.Code -eq 0 -and (Test-Path (Join-Path $probeOut1 'time-simple.csv')) -and
         $rMissing.Code -eq 0 -and (Test-Path (Join-Path $probeOut2 'time-simple.csv')) -and
         $rSpace.Code -eq 0 -and (Test-Path (Join-Path $probeOut3 'time-simple.csv'))) `
        ("noHardcoded=$noHardcoded unset=$($rUnset.Code) missing=$($rMissing.Code) space=$($rSpace.Code) err=$($rUnset.StdErr.Trim()) $($rMissing.StdErr.Trim()) $($rSpace.StdErr.Trim())")

  # 13. Finding #11: clipboard_interop.ps1 escapes single quotes in $root (without touching real clipboard).
  $script:caseName = 'clipboard_interop_single_quote_escaping'
  $quoteRoot = Join-Path $case "o'brien"
  $fakeBin = Join-Path $case 'fakebin'
  New-Item -ItemType Directory -Force (Join-Path $quoteRoot 'tools'), (Join-Path $quoteRoot 'build\debug'), $fakeBin | Out-Null
  Copy-Item (Join-Path $root 'tools\clipboard_interop.ps1') (Join-Path $quoteRoot 'tools\')
  Copy-Item $helperExe (Join-Path $quoteRoot 'build\debug\platform_demo.exe')
  Copy-Item $helperExe (Join-Path $fakeBin 'powershell.exe')
  $r = Run-PS $ps51 @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', (Join-Path $quoteRoot 'tools\clipboard_interop.ps1')) `
                    @{ PATH = "$fakeBin;$env:PATH"; IW_TEST_ROLE = ''; IW_CLIP_ROOT = $quoteRoot } $quoteRoot
  Check ($r.Code -eq 0 -and $r.StdOut -match 'all checks passed') `
        ("code=$($r.Code) out=$($r.StdOut.Trim()) err=$($r.StdErr.Trim())")

  # 14. Finding #12: startup.ps1 rejects -Runs 0 and negative values via ValidateRange.
  $script:caseName = 'startup_runs_validation'
  $r0 = Run-PS $ps51 @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', (Join-Path $root 'tools\startup.ps1'),
                       '-NoBuild', '-Runs', '0')
  $rNeg = Run-PS $ps51 @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', (Join-Path $root 'tools\startup.ps1'),
                         '-NoBuild', '-Runs', '-2')
  Check ($r0.Code -ne 0 -and ($r0.StdErr + $r0.StdOut) -match 'Runs' -and ($r0.StdErr + $r0.StdOut) -notmatch 'not found' -and
         $rNeg.Code -ne 0 -and ($rNeg.StdErr + $rNeg.StdOut) -match 'Runs') `
        ("r0=($($r0.Code)) $($r0.StdErr.Trim()) | rNeg=($($rNeg.Code)) $($rNeg.StdErr.Trim())")

  # 15. Finding #13: gen_bidi_tests.py prints usage and exits cleanly when len(sys.argv) != 2.
  $script:caseName = 'gen_bidi_tests_arg_validation'
  $r0 = Run-PS $pyExe @((Join-Path $root 'tools\gen_bidi_tests.py'))
  $r2 = Run-PS $pyExe @((Join-Path $root 'tools\gen_bidi_tests.py'), 'arg1', 'arg2')
  $ok0 = ($r0.Code -ne 0) -and (($r0.StdErr + $r0.StdOut) -match '(?i)usage') -and (($r0.StdErr + $r0.StdOut) -notmatch 'Traceback|IndexError')
  $ok2 = ($r2.Code -ne 0) -and (($r2.StdErr + $r2.StdOut) -match '(?i)usage') -and (($r2.StdErr + $r2.StdOut) -notmatch 'Traceback|FileNotFoundError')
  Check ($ok0 -and $ok2) ("r0=($($r0.Code)) $($r0.StdErr.Trim()) | r2=($($r2.Code)) $($r2.StdErr.Trim())")
} finally {
  Remove-Item -LiteralPath $case -Recurse -Force -ErrorAction SilentlyContinue
}

Write-Host "test_tools_scripts: $script:passed passed, $script:failed failed"
if ($script:failed) { exit 1 }
exit 0
