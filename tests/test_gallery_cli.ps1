# Exercise the actual Windows process entry point, not the in-memory screenshot command. Starts only
# the gallery image build.bat just linked (tests\capture_cli.ps1).
param([ValidateSet('debug','release')][string]$Config = 'debug')
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
. (Join-Path $PSScriptRoot 'capture_cli.ps1')
$case = Join-Path $root ("build\gallery-cli-" + [guid]::NewGuid())
$null = New-Item $case -ItemType Directory
try {
    Use-CaptureImage $root $Config gallery
    function Invoke-Gallery([string]$arguments, [int]$expected) { Invoke-Capture gallery $arguments $expected $case }
    Test-CaptureGuard gallery $case

    # Regression: closing the window early or mid-run during --bench / --mem-report must exit cleanly
    # (2 for --bench, 1 for --mem-report) with no null-window/surface crash and no partial outputs.
    # Launches the verified, read-locked gallery image with SW_SHOWNOACTIVATE so it does not steal focus.
    if (-not ('IwGalleryWindowClose' -as [type])) {
        Add-Type -TypeDefinition @'
using System;
using System.Collections;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;

public static class IwGalleryWindowClose {
    [StructLayout(LayoutKind.Sequential)]
    struct SecurityAttributes {
        public int nLength;
        public IntPtr lpSecurityDescriptor;
        public int bInheritHandle;
    }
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
    delegate bool EnumProc(IntPtr hwnd, IntPtr lp);

    const uint STARTF_USESHOWWINDOW = 0x00000001;
    const uint STARTF_USESTDHANDLES = 0x00000100;
    const uint CREATE_NO_WINDOW = 0x08000000;
    const uint CREATE_UNICODE_ENVIRONMENT = 0x00000400;
    const short SW_SHOWNOACTIVATE = 4;
    const uint WM_CLOSE = 0x0010;
    const uint SMTO_ABORTIFHUNG = 0x0002;
    const uint WAIT_TIMEOUT = 258;
    const uint GENERIC_WRITE = 0x40000000;
    const uint FILE_SHARE_READ = 0x00000001;
    const uint FILE_SHARE_WRITE = 0x00000002;
    const uint CREATE_ALWAYS = 2;
    const uint FILE_ATTRIBUTE_NORMAL = 0x80;

    [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    static extern IntPtr CreateFileW(string name, uint access, uint share, ref SecurityAttributes sa,
                                     uint disp, uint attrs, IntPtr tmpl);
    [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    static extern bool CreateProcessW(string app, StringBuilder cmd, IntPtr pa, IntPtr ta, bool inherit, uint flags,
                                      IntPtr env, string cwd, ref StartupInfo si, out ProcessInformation pi);
    [DllImport("kernel32.dll")] static extern uint WaitForSingleObject(IntPtr h, uint ms);
    [DllImport("kernel32.dll")] static extern bool GetExitCodeProcess(IntPtr h, out uint code);
    [DllImport("kernel32.dll")] static extern bool TerminateProcess(IntPtr h, uint code);
    [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr h);
    [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc cb, IntPtr lp);
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr hwnd, out uint pid);
    [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr hwnd);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetClassNameW(IntPtr hwnd, StringBuilder sb, int max);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetWindowTextW(IntPtr hwnd, StringBuilder sb, int max);
    [DllImport("user32.dll")] static extern bool PostMessageW(IntPtr hwnd, uint msg, IntPtr wp, IntPtr lp);
    [DllImport("user32.dll")] static extern IntPtr SendMessageTimeoutW(IntPtr hwnd, uint msg, IntPtr wp, IntPtr lp,
                                                                       uint flags, uint timeout, out IntPtr result);

    static string QuoteArg(string a) {
        if (a.Length == 0) return "\"\"";
        bool needQuote = false;
        for (int i = 0; i < a.Length; i++) {
            char c = a[i];
            if (c == ' ' || c == '\t' || c == '"') { needQuote = true; break; }
        }
        if (!needQuote) return a;
        var sb = new StringBuilder();
        sb.Append('"');
        int slashes = 0;
        for (int i = 0; i < a.Length; i++) {
            char c = a[i];
            if (c == '\\') {
                slashes++;
            } else if (c == '"') {
                sb.Append('\\', slashes * 2 + 1).Append('"');
                slashes = 0;
            } else {
                if (slashes > 0) { sb.Append('\\', slashes); slashes = 0; }
                sb.Append(c);
            }
        }
        if (slashes > 0) sb.Append('\\', slashes * 2);
        sb.Append('"');
        return sb.ToString();
    }

    static IntPtr FindGalleryWindow(int targetPid, bool requireVisible) {
        IntPtr found = IntPtr.Zero;
        var cls = new StringBuilder(32);
        var title = new StringBuilder(64);
        EnumWindows((h, l) => {
            uint pid;
            GetWindowThreadProcessId(h, out pid);
            if ((int)pid != targetPid) return true;
            if (requireVisible && !IsWindowVisible(h)) return true;
            cls.Length = 0;
            GetClassNameW(h, cls, cls.Capacity);
            if (cls.ToString() != "iw.window") return true;
            title.Length = 0;
            GetWindowTextW(h, title, title.Capacity);
            if (title.ToString() == "inkwell gallery") {
                found = h;
                return false;
            }
            return true;
        }, IntPtr.Zero);
        return found;
    }

    static string BuildEnvBlock(string profilePath, string guardVar) {
        var vars = new SortedDictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        foreach (DictionaryEntry e in Environment.GetEnvironmentVariables()) {
            string k = e.Key as string;
            string v = e.Value as string;
            if (string.IsNullOrEmpty(k) || string.Equals(k, guardVar, StringComparison.OrdinalIgnoreCase)) continue;
            vars[k] = v ?? "";
        }
        vars["USERPROFILE"] = profilePath;
        vars["HOME"] = profilePath;
        vars["APPDATA"] = profilePath;
        vars["LOCALAPPDATA"] = profilePath;
        var sb = new StringBuilder();
        foreach (var kv in vars) sb.Append(kv.Key).Append('=').Append(kv.Value).Append('\0');
        sb.Append('\0');
        return sb.ToString();
    }

    public static int RunAndClose(string exe, string[] args, string cwd, string profilePath, string guardVar,
                                  string stderrPath, bool sendSync, bool requireVisible, int delayMs, int timeoutMs) {
        var sa = new SecurityAttributes();
        sa.nLength = Marshal.SizeOf(typeof(SecurityAttributes));
        sa.bInheritHandle = 1;
        IntPtr errHandle = CreateFileW(stderrPath, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                       ref sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, IntPtr.Zero);
        if (errHandle == new IntPtr(-1)) throw new Win32Exception();
        IntPtr envPtr = Marshal.StringToHGlobalUni(BuildEnvBlock(profilePath, guardVar));
        ProcessInformation pi = new ProcessInformation();
        bool started = false;
        try {
            var si = new StartupInfo();
            si.cb = Marshal.SizeOf(typeof(StartupInfo));
            si.flags = (int)(STARTF_USESHOWWINDOW | STARTF_USESTDHANDLES);
            si.showWindow = SW_SHOWNOACTIVATE;
            si.stdInput = IntPtr.Zero;
            si.stdOutput = errHandle;
            si.stdError = errHandle;
            var cmd = new StringBuilder(QuoteArg(exe));
            for (int i = 0; i < args.Length; i++) cmd.Append(' ').Append(QuoteArg(args[i]));
            if (!CreateProcessW(exe, cmd, IntPtr.Zero, IntPtr.Zero, true,
                                CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT, envPtr, cwd, ref si, out pi))
                throw new Win32Exception();
            started = true;
            CloseHandle(errHandle);
            errHandle = IntPtr.Zero;

            var sw = Stopwatch.StartNew();
            bool closeSent = false;
            while (WaitForSingleObject(pi.process, 0) == WAIT_TIMEOUT && sw.ElapsedMilliseconds < timeoutMs) {
                IntPtr h = FindGalleryWindow(pi.processId, requireVisible);
                if (h != IntPtr.Zero) {
                    if (!closeSent && delayMs > 0) Thread.Sleep(delayMs);
                    if (WaitForSingleObject(pi.process, 0) == WAIT_TIMEOUT) {
                        if (sendSync && !closeSent) {
                            IntPtr res;
                            SendMessageTimeoutW(h, WM_CLOSE, IntPtr.Zero, IntPtr.Zero, SMTO_ABORTIFHUNG, 5000, out res);
                        } else {
                            PostMessageW(h, WM_CLOSE, IntPtr.Zero, IntPtr.Zero);
                        }
                        closeSent = true;
                    }
                    if (WaitForSingleObject(pi.process, 50) != WAIT_TIMEOUT) break;
                    continue;
                }
                Thread.Sleep(sendSync ? 1 : 10);
            }
            uint rem = (uint)Math.Max(1000, timeoutMs - (int)sw.ElapsedMilliseconds);
            if (WaitForSingleObject(pi.process, rem) == WAIT_TIMEOUT) {
                TerminateProcess(pi.process, 99);
                WaitForSingleObject(pi.process, 5000);
                throw new Exception("gallery did not exit after WM_CLOSE (" + (closeSent ? "sent" : "window never appeared") + ")");
            }
            uint code;
            GetExitCodeProcess(pi.process, out code);
            if (!closeSent) {
                throw new Exception("gallery exited before WM_CLOSE could be sent (exit " + unchecked((int)code) + ")");
            }
            return unchecked((int)code);
        } finally {
            if (errHandle != IntPtr.Zero && errHandle != new IntPtr(-1)) CloseHandle(errHandle);
            Marshal.FreeHGlobal(envPtr);
            if (started) {
                CloseHandle(pi.thread);
                CloseHandle(pi.process);
            }
        }
    }
}
'@
    }
    $closeFailures = [Collections.Generic.List[string]]::new()
    function Test-GalleryWindowClose([string]$label, [string[]]$argv, [int]$expected,
                                     [bool]$sendSync, [bool]$requireVisible, [int]$delayMs) {
        $runDir = Join-Path $case "close-$label"
        $null = New-Item $runDir -ItemType Directory
        $errFile = Join-Path $case "close-$label-stderr.txt"
        $profilePath = Join-Path $case 'unused-profile'
        try {
            $rc = [IwGalleryWindowClose]::RunAndClose(
                $images['gallery'].Name, $argv, $runDir, $profilePath, (Get-CaptureGuard gallery),
                $errFile, $sendSync, $requireVisible, $delayMs, 30000)
            $errText = if (Test-Path -LiteralPath $errFile) { [IO.File]::ReadAllText($errFile).Trim() } else { '' }
            if ($errText -match 'AddressSanitizer|UndefinedBehaviorSanitizer|runtime error:|SUMMARY:|Assertion failed|panic:') {
                $closeFailures.Add("${label}: sanitizer/crash diagnostic (exit $rc): $errText")
            } elseif ($rc -ne $expected) {
                $closeFailures.Add("${label}: returned $rc, expected ${expected}: $errText")
            }
            $leftovers = @(Get-ChildItem -LiteralPath $runDir -Force | ForEach-Object { $_.Name })
            if ($leftovers.Count -gt 0) {
                $closeFailures.Add("${label}: left partial output(s): $($leftovers -join ', ')")
            }
            if (Test-Path -LiteralPath $profilePath) {
                $closeFailures.Add("${label}: created profile directory")
            }
        } catch {
            $errText = if (Test-Path -LiteralPath $errFile) { [IO.File]::ReadAllText($errFile).Trim() } else { '' }
            $closeFailures.Add("${label}: $($_.Exception.Message) $errText".Trim())
        }
    }
    $earlyDir = Join-Path $case 'close-bench-early'
    Test-GalleryWindowClose 'bench-early' @(
        '--bench', (Join-Path $earlyDir 'bench.json'),
        '--profile', (Join-Path $earlyDir 'trace.json'),
        '--sample', (Join-Path $earlyDir 'sample'),
        '--warp') 2 $true $false 0
    $midDir = Join-Path $case 'close-bench-mid'
    Test-GalleryWindowClose 'bench-mid' @(
        '--bench', (Join-Path $midDir 'bench.json'),
        '--profile', (Join-Path $midDir 'trace.json'),
        '--sample', (Join-Path $midDir 'sample'),
        '--cpu') 2 $false $true 150
    $memDir = Join-Path $case 'close-mem-report'
    Test-GalleryWindowClose 'mem-report' @(
        '--mem-report', (Join-Path $memDir 'mem.txt'),
        '--cpu') 1 $false $true 0
    if ($closeFailures.Count -gt 0) {
        throw ("Gallery window-close regression failed:`n" + ($closeFailures -join "`n"))
    }
    foreach ($argsText in @('--hz', '--hz --no-stats', '--hz 0', '--hz -1', '--hz abc', '--hz 100x', '--hz 1000001',
                            '--trace-frames', '--trace-frames --no-stats', '--trace-frames 0', '--trace-frames -5',
                            '--trace-frames abc', '--trace-frames 4294967296',
                            '--size', '--size --no-stats', '--size 0x600', '--size 800x0', '--size -800x600',
                            '--size 800x600x', '--size 800x', '--size x600', '--size 9000x600', '--size abc')) {
        $errorText = Invoke-Gallery $argsText 2
        if ($errorText -notmatch '^gallery: --(hz|trace-frames|size)') {
            throw "Expected a gallery CLI validation error for '$argsText': $errorText"
        }
    }
    $errorText = Invoke-Gallery '--hz 2000 --trace-frames 1000000 --size 1280x820' 3
    if ($errorText -notmatch 'capture-only mode refused interactive startup') {
        throw "Valid gallery options were rejected: $errorText"
    }
    $name = -join [char[]](0x627, 0x644, 0x627, 0x633, 0x645)
    $png = Join-Path $case "$name sample.png"
    if ($Config -eq 'release') {
        foreach ($prefix in '', '--size 800x600 ', '--scale ') {
            $errorText = Invoke-Gallery "${prefix}--screenshot input `"$png`"" 2
            if ($errorText.TrimEnd([char[]]"`r`n") -cne '--screenshot is only in debug builds: use build\debug\gallery.exe') {
                throw "Unexpected release diagnostic: $errorText"
            }
            if (Test-Path -LiteralPath $png) { throw 'Release gallery wrote a screenshot.' }
        }
        'Gallery executable: guarded startup exits 3; window close during --bench/--mem-report passed; release rejects screenshot requests.'
        return
    }
    $null = Invoke-Gallery "--screenshot input `"$png`" --element `"role=textbox:$name`"" 0
    Add-Type -AssemblyName System.Drawing
    $image = [Drawing.Bitmap]::new($png)
    try { $null = $image.GetPixel(0, 0) } finally { $image.Dispose() }
    $errorText = Invoke-Gallery "--size 800x600 --screenshot button `"$png`"" 2
    if ($errorText -notmatch '--screenshot must come first') { throw "Missing option-order diagnostic: $errorText" }
    'Gallery executable: guarded startup exits 3; window close during --bench/--mem-report passed; Unicode selector/path and option ordering passed.'
} finally {
    Close-CaptureImages
    Remove-Item -LiteralPath $case -Recurse -Force
}
