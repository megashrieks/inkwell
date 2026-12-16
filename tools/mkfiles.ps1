# Synthetic folders for file system benchmarks: inkwell's fs layer, the reference file manager, Explorer.
#
#   tools\mkfiles.ps1                       100,000 files in %TEMP%\iw-fs-bench\files-100000, and a tree
#   tools\mkfiles.ps1 -Count 20000 -Path D:\bench
#   tools\mkfiles.ps1 -Clean                removes everything under -Path
#
# The flat folder gets -Count files with varied names (words in several scripts, numbers, spaces,
# several dots), extensions and sizes: most are small and written for real; one in six gets a size
# up to 64 MB as a sparse file (no disk space used). A few are hidden or read-only. The tree
# (-Depth levels, -Fanout folders per level, 5 files in each folder) is for copy, move and delete
# runs. Everything is made under -Path only (default %TEMP%\iw-fs-bench); a folder already made
# with the same count is reused. The output ends with the folder to benchmark:
#
#   $env:IW_FS_BENCH_DIR = (tools\mkfiles.ps1 | Select-Object -Last 1); build\release\tests.exe -v fs_bench
param(
  [int]$Count = 100000,
  [string]$Path = '',
  [int]$Seed = 1,
  [int]$Depth = 4,
  [int]$Fanout = 5,
  [switch]$NoTree,
  [switch]$Clean
)
$ErrorActionPreference = 'Stop'
if (-not $Path) { $Path = Join-Path ([IO.Path]::GetTempPath()) 'iw-fs-bench' }
$Path = [IO.Path]::GetFullPath($Path)

if ($Clean) {
  if (Test-Path -LiteralPath $Path) {
    # Read-only files first, or Remove-Item stops at them.
    Get-ChildItem -LiteralPath $Path -Recurse -Force -File | Where-Object { $_.IsReadOnly } | ForEach-Object { $_.IsReadOnly = $false }
    Remove-Item -LiteralPath $Path -Recurse -Force
    "removed $Path"
  }
  return
}

if (-not ('IwMkFiles' -as [type])) {
  Add-Type -TypeDefinition @"
using System;
using System.IO;
using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;

public static class IwMkFiles {
  [DllImport("kernel32.dll", SetLastError = true)]
  static extern bool DeviceIoControl(SafeFileHandle h, uint code, IntPtr inBuf, uint inSize, IntPtr outBuf, uint outSize,
                                     out uint returned, IntPtr overlapped);
  const uint FSCTL_SET_SPARSE = 0x000900C4;

  static readonly string[] Words = {
    "report", "photo", "invoice", "notes", "draft", "IMG", "DSC", "backup", "project", "data", "meeting", "budget",
    "r\u00e9sum\u00e9", "na\u00efve caf\u00e9", "\u65e5\u672c\u8a9e", "\u041f\u0440\u0438\u0432\u0435\u0442",
    "\u03b5\u03bb\u03bb\u03b7\u03bd\u03b9\u03ba\u03ac", "final", "copy of", "Screenshot", "readme", "build", "test",
    "chapter", "track", "scan", "letter", "slides", "\U0001F600 smile", "Q3 numbers"
  };
  static readonly string[] Exts = {
    "txt", "jpg", "png", "pdf", "docx", "xlsx", "pptx", "mp3", "mp4", "zip", "cpp", "h", "json", "md", "log", "csv",
    "html", "exe", "dll", "psd", "mov", "", "tar.gz", "7z", "JPG", "heic"
  };

  // The same generator as base/base.h's Rng.
  sealed class Rng {
    ulong state;
    public Rng(int seed) { state = 0x853c49e6748fea9bUL ^ (ulong)seed * 0x9e3779b97f4a7c15UL; }
    public uint Next() {
      ulong s = state;
      state = s * 6364136223846793005UL + 1442695040888963407UL;
      uint x = (uint)(((s >> 18) ^ s) >> 27);
      int r = (int)(s >> 59);
      return (x >> r) | (x << ((32 - r) & 31));
    }
    public int Below(int n) { return (int)(((ulong)Next() * (ulong)n) >> 32); }
  }

  static string Name(Rng rng, int i) {
    string w = Words[rng.Below(Words.Length)];
    string stem;
    switch (rng.Below(5)) {
      case 0: stem = w + " " + i; break;
      case 1: stem = w + "_" + i.ToString("D6"); break;
      case 2: stem = i.ToString("D5") + " - " + w; break;
      case 3: stem = w + "." + i + ".v" + (1 + rng.Below(9)); break;
      default: stem = w + i; break;
    }
    string ext = Exts[rng.Below(Exts.Length)];
    return ext.Length > 0 ? stem + "." + ext : stem;
  }

  static long Size(Rng rng) {
    int k = rng.Below(6);
    if (k == 0) return 0;
    if (k < 5) return rng.Below(4096);
    return 4096L + (long)rng.Below(64) * rng.Below(1 << 20);  // sparse
  }

  static readonly byte[] Data = MakeData();
  static byte[] MakeData() {
    var b = new byte[4096];
    for (int i = 0; i < b.Length; i++) b[i] = (byte)('a' + i % 26);
    return b;
  }

  static void Make(string path, long size, Rng rng) {
    using (var f = new FileStream(path, FileMode.CreateNew, FileAccess.Write, FileShare.None, 1, FileOptions.None)) {
      if (size <= Data.Length) {
        f.Write(Data, 0, (int)size);
      } else {
        uint got;
        DeviceIoControl(f.SafeFileHandle, FSCTL_SET_SPARSE, IntPtr.Zero, 0, IntPtr.Zero, 0, out got, IntPtr.Zero);
        f.SetLength(size);
      }
    }
    int a = rng.Below(1000);
    if (a < 5) File.SetAttributes(path, FileAttributes.Hidden);
    else if (a < 8) File.SetAttributes(path, FileAttributes.ReadOnly);
  }

  // count files in dir; returns the bytes their sizes add up to.
  public static long Flat(string dir, int count, int seed) {
    var rng = new Rng(seed);
    long total = 0;
    for (int i = 0; i < count; i++) {
      long size = Size(rng);
      Make(Path.Combine(dir, Name(rng, i)), size, rng);
      total += size;
    }
    return total;
  }

  // Folders depth levels deep, fanout per level, 5 files in each; returns the files made.
  public static int Tree(string dir, int depth, int fanout, int seed) {
    return Level(dir, depth, fanout, new Rng(seed), 0);
  }
  static int Level(string dir, int depth, int fanout, Rng rng, int made) {
    for (int i = 0; i < 5; i++) Make(Path.Combine(dir, Name(rng, made + i)), Size(rng) % 65536, rng);
    made += 5;
    if (depth == 0) return made;
    for (int i = 0; i < fanout; i++) {
      string sub = Path.Combine(dir, Words[rng.Below(Words.Length)] + " folder " + i);
      Directory.CreateDirectory(sub);
      made = Level(sub, depth - 1, fanout, rng, made);
    }
    return made;
  }
}
"@
}

New-Item -ItemType Directory -Force -Path $Path | Out-Null
$flat = Join-Path $Path "files-$Count"
$existing = if (Test-Path -LiteralPath $flat) { [IO.Directory]::GetFiles($flat).Count } else { -1 }
if ($existing -eq $Count) {
  "reusing $flat ($Count files)"
} else {
  if ($existing -ge 0) { & $PSCommandPath -Path $flat -Clean | Out-Null }
  New-Item -ItemType Directory -Force -Path $flat | Out-Null
  $sw = [Diagnostics.Stopwatch]::StartNew()
  $bytes = [IwMkFiles]::Flat($flat, $Count, $Seed)
  "made {0:N0} files ({1:N1} GB as listed, sparse beyond 4 KB) in {2:N1} s: {3}" -f $Count, ($bytes / 1GB), $sw.Elapsed.TotalSeconds, $flat
}
if (-not $NoTree) {
  $tree = Join-Path $Path "tree-$Depth-$Fanout"
  if (-not (Test-Path -LiteralPath $tree)) {
    New-Item -ItemType Directory -Force -Path $tree | Out-Null
    $sw = [Diagnostics.Stopwatch]::StartNew()
    $files = [IwMkFiles]::Tree($tree, $Depth, $Fanout, $Seed)
    "made a tree of {0:N0} files in {1:N1} s: {2}" -f $files, $sw.Elapsed.TotalSeconds, $tree
  } else {
    "reusing $tree"
  }
}
$flat
