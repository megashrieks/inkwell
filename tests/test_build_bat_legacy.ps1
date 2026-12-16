# Run build.bat tests on tiny sources with a user model at the old Windows object path.
# -From selects the checkout whose build scripts to test. No build runs in that checkout.
param([string]$From = (Split-Path -Parent $PSScriptRoot))
$ErrorActionPreference = 'Stop'
$out = Join-Path (Split-Path -Parent $PSScriptRoot) 'build'
$fixture = Join-Path $out ('bat-legacy-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $fixture | Out-Null
try {
  foreach ($dir in 'tools', 'tests', 'src\gpu\shaders', 'build\debug\gen\shaders', 'build\debug\tests') {
    New-Item -ItemType Directory -Path (Join-Path $fixture $dir) -Force | Out-Null
  }
  Copy-Item -LiteralPath (Join-Path $From 'build.bat') -Destination $fixture
  Copy-Item (Join-Path $From 'tools\build_*.ps1') -Destination (Join-Path $fixture 'tools')
  # Seed the incremental shader cache; this test does not compile shaders.
  $shader = Join-Path $fixture 'src\gpu\shaders\quad.hlsl'
  Set-Content -LiteralPath $shader -Value '// fixture'
  Copy-Item -LiteralPath $shader -Destination (Join-Path $fixture 'build\debug\gen\shaders')
  Set-Content (Join-Path $fixture 'tests\tests.cpp') 'int unit(); int main() { return unit(); }'
  Set-Content (Join-Path $fixture 'tests\tests_a.cpp') 'int unit() { return 0; }'
  Set-Content (Join-Path $fixture 'tools\launch.cpp') 'int wmain() { return 0; }'
  Set-Content -LiteralPath (Join-Path $fixture 'tests\test_consumer_reference.py') -Value 'import sys; assert sys.argv[1:] == ["--gallery-only"]'
  $model = Join-Path $fixture 'build\debug\tests\tests_notes.obj'
  Set-Content -LiteralPath $model -Value 'v 1 2 3', 'v 4 5 6', 'v 7 8 9', 'f 1 2 3'
  $before = (Get-FileHash -LiteralPath $model).Hash
  & (Join-Path $fixture 'build.bat') tests
  if ($LASTEXITCODE -ne 0) { throw "synthetic build.bat tests failed: $LASTEXITCODE" }
  if (-not (Test-Path -LiteralPath $model -PathType Leaf) -or
      (Get-FileHash -LiteralPath $model).Hash -ne $before) { throw 'legacy user model removed or changed' }
  Write-Host 'test_build_bat_legacy: tests.exe passed; user model unchanged'
} finally {
  Remove-Item -LiteralPath $fixture -Recurse -Force
}
