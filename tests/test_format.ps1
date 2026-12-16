# No build required. Check both exit status and source preservation on private fixtures.
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$fixture = Join-Path $root ("build\format-test-" + [guid]::NewGuid())
$null = New-Item $fixture -ItemType Directory -Force
try {
  $good = Join-Path $fixture 'clean sample.cpp'
  $bad = Join-Path $fixture 'needs space.cpp'
  [IO.File]::WriteAllText($good, "void f(int a, int b);`n")
  [IO.File]::WriteAllText($bad, "void f(int a,int b);`n")
  $check = Join-Path $root 'tools\format.ps1'
  & $check -Check -Path $good
  if ($LASTEXITCODE -ne 0) { throw 'Correctly formatted file failed the format check.' }
  $bytes = [Convert]::ToBase64String([IO.File]::ReadAllBytes($bad))
  & $check -Check -Path $good,$bad
  if ($LASTEXITCODE -eq 0) { throw 'Missing comma spacing went undetected.' }
  if ([Convert]::ToBase64String([IO.File]::ReadAllBytes($bad)) -cne $bytes) { throw 'Format check rewrote its input.' }
} finally {
  Remove-Item -LiteralPath $fixture -Recurse -Force
}
exit 0
