# Part of tools/icons.ps1 -Reference (dot-sourced: uses $Icons, $Svg, $Root, $Cache).
# Renders every listed icon in headless Edge (Chrome as a fallback) with the GPU disabled: a script
# draws each SVG, at 16, 20, 24 and 32 px, into a 2D canvas with drawImage and writes the alpha
# channel into the DOM as hex, retrieved from our private page. Each icon is drawn twice: at its size
# ("direct", what a page shows), and at 16 times its size, averaged over 16 x 16 blocks ("exact"):
# Chrome rasterizes small paths with 4 x 4 supersampling and flattens curves to about 1/8 px, so
# the direct images carry coverage steps of 1/16 and curve offsets, while the exact ones are the
# browser's geometry (strokes, caps, joins, arcs) with near-exact coverage. Writes
# build/icons/reference.txt (every icon and size, for the full report) and tests/icons_ref.inc
# (the subset below at 16 and 24 px, committed and tested everywhere).

# A representative subset: lines, arcs, circles, rounded rects, dots (zero-length lines and filled
# circles), polylines, joins at many angles, overlapping elements.
$Subset = @(
  'check', 'chevron-down', 'chevrons-up-down', 'x', 'plus', 'menu', 'search', 'ellipsis', 'grip-vertical',
  'loader-circle', 'circle-check', 'circle-exclamation-point', 'calendar', 'copy', 'trash', 'pencil', 'settings',
  'user', 'sun', 'moon', 'house', 'bell', 'star', 'heart', 'eye', 'link-horizontal', 'image', 'letter-b',
  'italic', 'external-link', 'triangle-exclamation-point', 'vault', 'audio-waveform'
)
# Also drawn filled (fill="currentColor" on the root, like the compiler's fill-current), as "<name>:fill":
# open paths close, each element fills on its own, and the fill unites with the stroke.
$FillSubset = @('circle', 'circle-check', 'star', 'heart', 'chevron-down', 'bookmark', 'square', 'triangle-exclamation-point')
$Sizes = @(16, 20, 24, 32)

$browsers = @(
  "${env:ProgramFiles(x86)}\Microsoft\Edge\Application\msedge.exe",
  "$env:ProgramFiles\Microsoft\Edge\Application\msedge.exe",
  "$env:ProgramFiles\Google\Chrome\Application\chrome.exe"
)
$Browser = $browsers | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $Browser) { throw 'reference: neither Edge nor Chrome is installed' }
$BrowserName = "$([IO.Path]::GetFileNameWithoutExtension($Browser)) $((Get-Item $Browser).VersionInfo.ProductVersion)"

$Variants = New-Object System.Collections.Generic.List[string]
foreach ($icon in $Icons) { $Variants.Add($icon) }
foreach ($icon in $FillSubset) {
  if (-not $Icons.Contains($icon)) { throw "reference: no sketch for fill subset icon $icon" }
  $Variants.Add("${icon}:fill")
}
$imgs = New-Object System.Text.StringBuilder
foreach ($variant in $Variants) {
  $icon = $variant -replace ':fill$', ''
  foreach ($size in $Sizes) {
    foreach ($scale in 1, 16) {
      $px = $size * $scale
      $svgText = ($Svg[$icon] -replace 'width="24"', "width=`"$px`"" -replace 'height="24"', "height=`"$px`"")
      if ($variant.EndsWith(':fill')) { $svgText = $svgText.Replace('fill="none"', 'fill="currentColor"').Replace(' fill-opacity=".18"', '') }
      $data = [Convert]::ToBase64String([Text.Encoding]::UTF8.GetBytes($svgText))
      [void]$imgs.Append("<img data-name=`"$variant`" data-size=`"$size`" data-scale=`"$scale`" src=`"data:image/svg+xml;base64,$data`">`n")
    }
  }
}
$html = @"
<!doctype html>
<html><head><meta charset="utf-8"></head><body>
$($imgs.ToString())
<pre id="out"></pre>
<script>
window.addEventListener('load', () => {
  const lines = [];
  for (const img of document.querySelectorAll('img')) {
    const size = +img.dataset.size, k = +img.dataset.scale, big = size * k;
    const canvas = document.createElement('canvas');
    canvas.width = big;
    canvas.height = big;
    const ctx = canvas.getContext('2d', {willReadFrequently: true});
    ctx.drawImage(img, 0, 0);
    const px = ctx.getImageData(0, 0, big, big).data;
    let hex = '';
    for (let y = 0; y < size; y++) {
      for (let x = 0; x < size; x++) {
        let sum = 0;
        for (let j = 0; j < k; j++)
          for (let i = 0; i < k; i++) sum += px[((y * k + j) * big + x * k + i) * 4 + 3];
        hex += Math.round(sum / (k * k)).toString(16).padStart(2, '0');
      }
    }
    lines.push(img.dataset.name + ' ' + size + ' ' + k + ' ' + hex);
    img.remove();
  }
  document.getElementById('out').textContent = lines.join('\n');
});
</script>
</body></html>
"@
$page = Join-Path $Cache 'reference.html'
[IO.File]::WriteAllText($page, $html)
$profileDir = Join-Path $Cache ('profile-' + [guid]::NewGuid())
$url = ([uri]$page).AbsoluteUri
function Quote-Arg([string]$a) {
  if ($a.Length -gt 0 -and $a -notmatch '[\s"]') { return $a }
  '"' + ($a -replace '(\\*)"', '$1$1\"' -replace '(\\+)$', '$1$1') + '"'
}
function Stop-ProcessTree([Diagnostics.Process]$proc) {
  if ($null -eq $proc -or $proc.HasExited) { return }
  if ($null -ne $proc.GetType().GetMethod('Kill', [type[]]@([bool]))) {
    try { $proc.Kill($true) } catch {}
  } else {
    try {
      $ki = [Diagnostics.ProcessStartInfo]::new('taskkill.exe', "/T /F /PID $($proc.Id)")
      $ki.UseShellExecute = $false
      $ki.CreateNoWindow = $true
      $ki.RedirectStandardOutput = $true
      $ki.RedirectStandardError = $true
      $kp = [Diagnostics.Process]::Start($ki)
      if ($null -ne $kp) {
        try {
          [void]$kp.StandardOutput.ReadToEndAsync()
          [void]$kp.StandardError.ReadToEndAsync()
          [void]$kp.WaitForExit(10000)
        } finally { $kp.Dispose() }
      }
    } catch {}
    if (-not $proc.HasExited) {
      try { $proc.Kill() } catch {}
    }
  }
  try { [void]$proc.WaitForExit(10000) } catch {}
}
$info = [Diagnostics.ProcessStartInfo]::new($Browser)
$info.UseShellExecute = $false
$browserArgs = @('--headless=new','--disable-gpu','--disable-extensions','--no-first-run','--no-default-browser-check',
                 '--remote-debugging-port=0',"--user-data-dir=$profileDir",'about:blank')
$info.Arguments = (@($browserArgs | ForEach-Object { Quote-Arg $_ })) -join ' '
$process = [Diagnostics.Process]::Start($info)
$ws = $null
$timeout = $null
try {
  $ws = [Net.WebSockets.ClientWebSocket]::new()
  $timeout = [Threading.CancellationTokenSource]::new([timespan]::FromMinutes(2))
  $portFile = Join-Path $profileDir 'DevToolsActivePort'
  while (!(Test-Path $portFile) -and !$process.HasExited) { $timeout.Token.ThrowIfCancellationRequested(); Start-Sleep -Milliseconds 100 }
  if (!(Test-Path $portFile)) { throw "browser exited ($($process.ExitCode)) before writing DevToolsActivePort" }
  $port = (Get-Content $portFile)[0]
  $target = Invoke-RestMethod -Method Put ("http://127.0.0.1:$port/json/new?" + [uri]::EscapeDataString($url))
  $ws.ConnectAsync([uri]$target.webSocketDebuggerUrl, $timeout.Token).GetAwaiter().GetResult() | Out-Null
  $expr = "new Promise(resolve => {const poll=()=>{const t=document.querySelector('#out')?.textContent;t?resolve(t):setTimeout(poll,100)};poll()})"
  $message = @{id=1;method='Runtime.evaluate';params=@{expression=$expr;awaitPromise=$true;returnByValue=$true}} | ConvertTo-Json -Compress
  $data = [ArraySegment[byte]]::new([Text.Encoding]::UTF8.GetBytes($message))
  $ws.SendAsync($data, 'Text', $true, $timeout.Token).GetAwaiter().GetResult() | Out-Null
  $buf = [byte[]]::new(65536)
  $stream = [IO.MemoryStream]::new()
  do {
    $packet = $ws.ReceiveAsync([ArraySegment[byte]]::new($buf), $timeout.Token).GetAwaiter().GetResult()
    $stream.Write($buf, 0, $packet.Count)
  } until ($packet.EndOfMessage)
  $reply = [Text.Encoding]::UTF8.GetString($stream.ToArray()) | ConvertFrom-Json
  $rows = $reply.result.result.value.Trim() -split "`n"
} finally {
  if ($null -ne $ws) { $ws.Dispose() }
  if ($null -ne $timeout) { $timeout.Dispose() }
  Stop-ProcessTree $process
  if ($null -ne $process) { $process.Dispose() }
  Remove-Item -Recurse -Force $profileDir -ErrorAction SilentlyContinue
}
if ($rows.Count -ne 2 * $Variants.Count * $Sizes.Count) { throw "reference: $($rows.Count) renderings, expected $(2 * $Variants.Count * $Sizes.Count)" }
$direct = @{}
$exact = @{}
foreach ($row in $rows) {
  $parts = $row.Trim().Split(' ')
  if ($parts.Count -ne 4 -or $parts[3].Length -ne 2 * [int]$parts[1] * [int]$parts[1]) { throw "reference: bad row $row" }
  if ($parts[2] -eq '1') { $direct["$($parts[0]) $($parts[1])"] = $parts[3] } else { $exact["$($parts[0]) $($parts[1])"] = $parts[3] }
}

$all = New-Object System.Text.StringBuilder
[void]$all.Append("# $BrowserName, headless, GPU disabled: <name> <size> <direct alpha hex> <exact alpha hex>, rows top down`n")
$subsetLines = New-Object System.Collections.Generic.List[string]
foreach ($variant in $Variants) {
  foreach ($size in $Sizes) {
    $key = "$variant $size"
    [void]$all.Append("$key $($direct[$key]) $($exact[$key])`n")
    if (($Subset -contains $variant -or $variant.EndsWith(':fill')) -and ($size -eq 16 -or $size -eq 24)) {
      $subsetLines.Add("IW_REF(`"$variant`", $size, `"$($direct[$key])`", `"$($exact[$key])`")")
    }
  }
}
foreach ($name in $Subset) { if (-not $Icons.Contains($name)) { throw "reference: no sketch for subset icon $name" } }
[IO.File]::WriteAllText((Join-Path $Cache 'reference.txt'), $all.ToString())
$inc = @"
// Generated by tools/icons.ps1 -Reference: original sketches rendered by $BrowserName
// (headless, GPU disabled) into a 2D canvas with drawImage, as the alpha channel in hex, rows top
// down: IW_REF("name", size, "direct", "exact"). direct: drawn at its size; exact: drawn 16 times
// larger and averaged over 16 x 16 blocks (see tools/icons_reference.ps1). "name:fill": drawn with
// fill="currentColor" (IconPaint::StrokeAndFill). tests/test_icons.cpp compares icon_raster with both.

"@
[IO.File]::WriteAllText((Join-Path $Root 'tests/icons_ref.inc'), $inc.Replace("`r`n", "`n") + ($subsetLines -join "`n") + "`n")
Write-Output "reference: $($rows.Count) renderings by $BrowserName; tests/icons_ref.inc: $($subsetLines.Count)"
