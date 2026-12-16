# Renders the browser references of tests\test_gpu.cpp with Edge (or Chrome) headless: each page in
# tests\data (shadows.html, borders.html, gradients.html, gradient_classes.html) into the PNG beside it, at the viewport
# size its test expects.
#
#   tools\edge_reference.ps1                 every page, Edge, else Chrome
#   tools\edge_reference.ps1 -Page borders   one page
#   tools\edge_reference.ps1 -Browser "C:\...\chrome.exe"
#
# Software rasterization (Skia on the CPU), device scale 1, sRGB output, no scrollbars. A fresh
# profile under build\ keeps the user's profile out.
param([string]$Page = '', [string]$Browser = '')
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$pages = [ordered]@{ shadows = '480,400'; borders = '480,530'; gradients = '480,430'; gradient_classes = '480,430' }  # page: viewport width,height
if (-not $Browser) {
  $Browser = @("${env:ProgramFiles(x86)}\Microsoft\Edge\Application\msedge.exe",
               "$env:ProgramFiles\Microsoft\Edge\Application\msedge.exe",
               "$env:ProgramFiles\Google\Chrome\Application\chrome.exe") | Where-Object { Test-Path $_ } | Select-Object -First 1
  if (-not $Browser) { throw 'Edge or Chrome not found: pass -Browser' }
}
function Quote-Arg([string]$a) {
  if ($a.Length -gt 0 -and $a -notmatch '[\s"]') { return $a }
  '"' + ($a -replace '(\\*)"', '$1$1\"' -replace '(\\+)$', '$1$1') + '"'
}
$profile = Join-Path $root 'build\edge-profile'
New-Item -ItemType Directory -Force $profile | Out-Null
$version = (Get-Item $Browser).VersionInfo.ProductVersion
foreach ($name in $pages.Keys) {
  if ($Page -and $name -ne $Page) { continue }
  $html = Join-Path $root "tests\data\$name.html"
  $png = Join-Path $root "tests\data\$name.png"
  if (Test-Path $png) { Remove-Item $png }
  $url = ([uri]$html).AbsoluteUri
  $flags = @('--headless=new', '--disable-gpu', '--force-device-scale-factor=1', '--hide-scrollbars',
            '--force-color-profile=srgb', '--no-first-run', '--disable-extensions', "--user-data-dir=$profile",
            "--window-size=$($pages[$name])", "--screenshot=$png", $url)
  $qFlags = @($flags | ForEach-Object { Quote-Arg $_ })
  $p = Start-Process -FilePath $Browser -ArgumentList $qFlags -Wait -PassThru -NoNewWindow -RedirectStandardError (Join-Path $profile 'stderr.txt')
  if (-not (Test-Path $png)) { throw "$name`: no screenshot (exit code $($p.ExitCode))" }
  Write-Host "$png from $(Split-Path $Browser -Leaf) $version"
}
