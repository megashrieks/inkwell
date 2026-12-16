# Compile our sketches offline. -Reference also refreshes the browser coverage fixtures.
param([switch]$Reference)
$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $PSScriptRoot
$Cache = Join-Path $Root 'build/icons'
$Icons = [Collections.Generic.List[string]]::new()
$Svg = @{}
$lines = [Collections.Generic.List[string]]::new()
$lines.Add('// Original inkwell icons. Edit tools/icon-sketches.txt and run tools/icons.ps1.')
foreach ($line in Get-Content (Join-Path $PSScriptRoot 'icon-sketches.txt')) {
  if (!$line -or $line.StartsWith('#')) { continue }
  $name, $geometry = $line.Split(' ', 2)
  if ($Icons.Contains($name) -or $name -notmatch '^[a-z0-9-]+$') { throw "Invalid or duplicate name: $name" }
  $Icons.Add($name)
  $id = (($name.Split('-') | ForEach-Object { $_.Substring(0,1).ToUpperInvariant() + $_.Substring(1) }) -join '')
  $lines.Add(('IW_ICON({0}, "{1}", "{2}")' -f $id, $name, $geometry))
  if (!$Reference) { continue }
  $xml = '<svg xmlns="http://www.w3.org/2000/svg" width="24" height="24" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.75" stroke-linecap="round" stroke-linejoin="round">'
  foreach ($el in [regex]::Matches($geometry, '(~?)([PORI])([^PORI]+)')) {
    $argsText = $el.Groups[3].Value
    $n = $argsText.Split(' ')
    $attrs = switch ($el.Groups[2].Value) {
      P { 'path d="{0}"' -f $argsText }
      O { 'circle cx="{0}" cy="{1}" r="{2}"' -f $n }
      R { 'rect x="{0}" y="{1}" width="{2}" height="{3}" rx="{4}"' -f $n }
      I { 'line x1="{0}" y1="{1}" x2="{2}" y2="{3}"' -f $n }
    }
    if ($el.Groups[1].Value) { $attrs += ' fill="currentColor" fill-opacity=".18"' }
    $xml += "<$attrs/>"
  }
  $Svg[$name] = $xml + '</svg>'
}
$lines.AddRange([string[]](Get-Content (Join-Path $PSScriptRoot 'icon-aliases.inc')))
[IO.File]::WriteAllText((Join-Path $Root 'src/ui/icons_data.inc'), ($lines -join "`n") + "`n")
if ($Reference) {
  New-Item -ItemType Directory -Force $Cache | Out-Null
  . (Join-Path $PSScriptRoot 'icons_reference.ps1')
}
