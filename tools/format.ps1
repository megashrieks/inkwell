# Report formatting drift without modifying files. Paths are relative to the repository root.
param(
  [switch]$Check,
  [Parameter(Position=0, ValueFromRemainingArguments=$true)][string[]]$Path
)
$ErrorActionPreference = 'Stop'
Push-Location (Split-Path $PSScriptRoot -Parent)
try {
  if ($env:IW_LLVM) {
    $bin = $env:IW_LLVM
  } else {
    $bin = "$env:LOCALAPPDATA\Programs\clang+llvm-23.1.7-x86_64-pc-windows-msvc\bin"
    if (!(Test-Path -LiteralPath "$bin\clang-cl.exe")) {
      $compiler = Get-Command clang-cl.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
      if ($compiler) { $bin = Split-Path $compiler.Source }
    }
  }
  $format = Join-Path $bin 'clang-format.exe'
  if (!(Test-Path -LiteralPath $format -PathType Leaf) -or !(Test-Path -LiteralPath "$bin\clang-cl.exe" -PathType Leaf)) {
    throw 'Set IW_LLVM to the bin folder of the LLVM 23.1.7 toolchain containing clang-cl and clang-format.'
  }
  $version = & $format --version
  if ($LASTEXITCODE -ne 0 -or $version -notmatch '^clang-format version 23\.1\.7(?:\s|$)') {
    throw "Expected clang-format 23.1.7, got '$version' from $format."
  }
  if (!$Path) { $Path = Get-Content -LiteralPath "$PSScriptRoot\format-sample.txt" }
  $files = foreach ($p in $Path) { (Get-Item -LiteralPath $p).FullName }
  & $format --dry-run --Werror --ferror-limit=1 --style=file:.clang-format $files
  exit $LASTEXITCODE
} finally {
  Pop-Location
}
