# Browser-verified layout fixtures. Every element with a data-fixture attribute in tests\layout\*.html
# is one test case: the script lays the fixtures out in headless Edge (or Chrome), reads each
# element's border box relative to its parent's border box (the semantics of Element::rect), and
# writes tests\layout_cases.inc, which tests\test_ui_layout.cpp turns into one test per fixture.
#
#   tools\layout_fixtures.ps1                    regenerate tests\layout_cases.inc
#   tools\layout_fixtures.ps1 -Browser chrome    measure with Chrome instead of Edge
#   tools\layout_fixtures.ps1 -Filter flex       only fixture files whose name contains "flex" (prints, does not write)
#   tools\layout_fixtures.ps1 -Filter instrument_panel   inspect the generated wrap, scroll and legend cases
#
# Fixture rules (so that browser results do not depend on fonts):
# - plain CSS in style attributes, using the properties the C++ test parser understands (see
#   parse_css in tests\test_ui_layout.cpp); tags: div, span, button, or a data-line-box span;
# - font-independent: data-line-box measures a single "H" in an explicitly sized line box.
#   Other inline content is made of fixed-size inline-blocks, and whitespace between elements is
#   removed before layout; font-size and line-height are 0 so line boxes have no strut (rem is 16px);
#   a fixture may set line-height (lines are then that tall) but never font-size, so list markers
#   have no glyphs: their boxes are line-height tall and symbols take no width;
# - pages may generate cases from local templates before the harness runs; give every instantiated
#   root a distinct data-fixture name. Expected geometry always comes from the browser.
# - box-sizing: border-box, margins, padding and borders start at 0 (the compiler's preflight);
# - scrollbars take no space (scrollbar-width: none), like the engine's overlay scrollbars.
# Attributes: data-viewport="WxH" (default 800x600) on the fixture, data-tolerance="px" (default
# 0.01), data-scroll="x,y" on a scroll container (scrolls it and checks the clamped offset and
# scroll size), data-skip on an element whose box is not compared.
param(
  [ValidateSet('edge', 'chrome')][string]$Browser = 'edge',
  [string]$Filter = ''
)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$src = Join-Path $root 'tests\layout'
$outFile = Join-Path $root 'tests\layout_cases.inc'
$work = Join-Path $root 'build\layout_fixtures'
New-Item -ItemType Directory -Force $work | Out-Null

$exe = if ($Browser -eq 'edge') { "${env:ProgramFiles(x86)}\Microsoft\Edge\Application\msedge.exe" } else { "$env:ProgramFiles\Google\Chrome\Application\chrome.exe" }
if (-not (Test-Path $exe)) { throw "browser not found: $exe" }
$version = (Get-Item $exe).VersionInfo.ProductVersion

$base = @'
*, *::before, *::after { box-sizing: border-box; margin: 0; padding: 0; border: 0 solid; scrollbar-width: none; }
html { font-size: 16px; line-height: 0; }
body { font-size: 0; line-height: 0; }
'@

$harness = @'
(() => {
  const tableTags = new Set(['TABLE', 'CAPTION', 'THEAD', 'TBODY', 'TFOOT', 'TR', 'TD', 'TH', 'COL', 'COLGROUP']);
  const tableStyle = (el, cs) => {
    if (!tableTags.has(el.tagName)) return '';
    let s = `display:${cs.display};vertical-align:${cs.verticalAlign};`;
    if (el.tagName === 'TABLE') s += `border-collapse:${cs.borderCollapse};border-spacing:${cs.borderSpacing};`;
    if (el.tagName === 'TD' || el.tagName === 'TH') {
      if (el.colSpan !== 1) s += `-iw-colspan:${el.colSpan};`;
      if (el.rowSpan !== 1) s += `-iw-rowspan:${el.rowSpan};`;
    }
    return s;
  };
  const out = [];
  const fixtures = [...document.querySelectorAll('[data-fixture]')];
  for (const fx of fixtures) {
    const walker = document.createTreeWalker(fx, NodeFilter.SHOW_TEXT | NodeFilter.SHOW_COMMENT);
    const dead = [];
    while (walker.nextNode()) dead.push(walker.currentNode);
    dead.forEach(n => n.remove());
    for (const label of fx.querySelectorAll('[data-line-box]')) label.textContent = 'H';
    const [vw, vh] = (fx.dataset.viewport || '800x600').split('x').map(Number);
    const wrap = document.createElement('div');
    wrap.style.cssText = `position:relative;width:${vw}px;height:${vh}px;contain:layout`;
    fx.before(wrap);
    wrap.append(fx);
  }
  for (const el of document.querySelectorAll('[data-scroll]')) {
    const [x, y] = el.dataset.scroll.split(',').map(Number);
    el.scrollLeft = x;
    el.scrollTop = y;
  }
  for (const fx of fixtures) {
    const [vw, vh] = (fx.dataset.viewport || '800x600').split('x').map(Number);
    const nodes = [];
    const visit = (el, parent, hidden) => {
      const cs = getComputedStyle(el);
      const i = nodes.length;
      const none = hidden || cs.display === 'none';
      let ref = el.parentElement;
      while (ref !== fx.parentElement && getComputedStyle(ref).display === 'contents') ref = ref.parentElement;
      const r = el.getBoundingClientRect(), rr = ref.getBoundingClientRect();
      let box = [r.x - rr.x + ref.scrollLeft, r.y - rr.y + ref.scrollTop, r.width, r.height];
      if (cs.display === 'contents') box = [0, 0, 0, 0];
      const n = {p: parent, t: el.hasAttribute('data-line-box') ? 3 : el.tagName === 'BUTTON' ? 2 : el.tagName === 'SPAN' ? 1 : 0, s: tableStyle(el, cs) + (el.getAttribute('style') || ''), r: box,
                 skip: none || el.hasAttribute('data-skip')};
      if (el.dataset.scroll !== undefined) {
        const [sx, sy] = el.dataset.scroll.split(',').map(Number);
        n.sc = [sx, sy, el.scrollLeft, el.scrollTop, el.scrollWidth, el.scrollHeight];
      }
      nodes.push(n);
      for (const c of el.children) visit(c, i, none);
    };
    visit(fx, -1, false);
    out.push({name: fx.dataset.fixture, vw, vh, tol: Number(fx.dataset.tolerance || 0.01), nodes});
  }
  document.getElementById('out').textContent = JSON.stringify(out);
})();
'@

$inv = [Globalization.CultureInfo]::InvariantCulture
# Reads a file another process may still hold open for writing.
function Read-Shared([string]$path) {
  if (-not (Test-Path $path)) { return '' }
  try {
    $fs = [IO.File]::Open($path, 'Open', 'Read', 'ReadWrite')
    try { return (New-Object IO.StreamReader($fs)).ReadToEnd() } finally { $fs.Dispose() }
  } catch { return '' }
}
function Num([double]$v) {
  $s = $v.ToString('0.######', $inv)
  if ($s -eq '-0') { $s = '0' }
  if ($s.Contains('.')) { $s += 'f' }
  $s
}

function Quote-Arg([string]$a) {
  if ($a.Length -gt 0 -and $a -notmatch '[\s"]') { return $a }
  '"' + ($a -replace '(\\*)"', '$1$1\"' -replace '(\\+)$', '$1$1') + '"'
}

$lines = [Collections.Generic.List[string]]::new()
$names = @{}
$total = 0
foreach ($file in Get-ChildItem $src -Filter *.html | Sort-Object Name) {
  if ($Filter -and $file.BaseName -notlike "*$Filter*") { continue }
  $body = [IO.File]::ReadAllText($file.FullName)
  $page = "<!doctype html><html><head><meta charset=`"utf-8`"><style>$base</style></head><body>$body<pre id=`"out`"></pre><script>$harness</script></body></html>"
  $pagePath = Join-Path $work $file.Name
  [IO.File]::WriteAllText($pagePath, $page)
  $dump = Join-Path $work ($file.BaseName + '.dom')
  $url = ([uri]$pagePath).AbsoluteUri
  # A profile per page: a browser still shutting down with a shared profile would take the next page.
  $profile = Join-Path $work ('profile-' + $file.BaseName)
  $bargs = @('--headless=new', '--disable-gpu', '--no-first-run', '--hide-scrollbars', "--user-data-dir=$profile", '--dump-dom', $url)
  $qBargs = @($bargs | ForEach-Object { Quote-Arg $_ })
  if (Test-Path $dump) { Remove-Item $dump }
  $p = Start-Process -FilePath $exe -ArgumentList $qBargs -NoNewWindow -PassThru -RedirectStandardOutput $dump -RedirectStandardError (Join-Path $work 'browser.log')
  # Browser processes sometimes linger after dumping (and keep the output file open): wait for the
  # complete document, then end every process of this profile by PID.
  $deadline = (Get-Date).AddSeconds(60)
  $dom = ''
  $profileArg = '(?:^|\s)(?:"--user-data-dir={0}"|--user-data-dir="{0}"|--user-data-dir={0})(?=\s|$)' -f [regex]::Escape($profile)
  $procs = { Get-CimInstance Win32_Process -Filter "Name='$(Split-Path $exe -Leaf)'" | Where-Object {
    ($_.ProcessId -eq $p.Id -or $_.ParentProcessId -eq $p.Id) -and $_.CommandLine -cmatch $profileArg
  } }
  while ((Get-Date) -lt $deadline) {
    $dom = Read-Shared $dump
    if ($dom.Contains('</html>')) { break }
    if ($p.HasExited -and -not @(& $procs).Count) { break }
    Start-Sleep -Milliseconds 100
  }
  & $procs | ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }
  $dom = Read-Shared $dump
  $m = [regex]::Match($dom, '<pre id="out">(.*?)</pre>', 'Singleline')
  if (-not $m.Success -or -not $m.Groups[1].Value) { throw "$($file.Name): no results (browser exit $($p.ExitCode))" }
  $json = [Net.WebUtility]::HtmlDecode($m.Groups[1].Value) | ConvertFrom-Json
  $lines.Add('')
  $lines.Add("// tests/layout/$($file.Name)")
  foreach ($fx in $json) {
    if ($fx.name -notmatch '^[a-z][a-z0-9_]*$') { throw "$($file.Name): bad fixture name '$($fx.name)'" }
    if ($names.ContainsKey($fx.name)) { throw "$($file.Name): duplicate fixture name '$($fx.name)'" }
    $names[$fx.name] = $true
    $total++
    $rows = foreach ($n in $fx.nodes) {
      $flags = 0
      if ($n.skip) { $flags = $flags -bor 1 }
      $sc = ''
      if ($n.sc) { $flags = $flags -bor 2; $sc = ', {' + (($n.sc | ForEach-Object { Num $_ }) -join ', ') + '}' }
      $style = $n.s -replace '\s+', ' ' -replace '\\', '\\' -replace '"', '\"'
      $r = ($n.r | ForEach-Object { Num $_ }) -join ', '
      "    {$($n.p), $($n.t), $flags, `"$($style.Trim())`", $r$sc}"
    }
    $lines.Add("FIXTURE($($fx.name), $(Num $fx.vw), $(Num $fx.vh), $(Num $fx.tol),")
    $lines.Add(($rows -join ",`n") + ')')
  }
  Write-Output ("{0,-24} {1,4} fixtures" -f $file.Name, @($json).Count)
}
$header = @(
  "// Generated by tools/layout_fixtures.ps1 from tests/layout/*.html with $Browser ${version}: border boxes",
  "// measured by the browser. Do not edit; change the fixtures and regenerate.",
  "// FIXTURE(name, viewport w, h, tolerance, {parent, tag (0 div, 1 span, 2 button, 3 text line), flags, style, x, y, w, h[, scroll]}...)"
)
if ($Filter) {
  ($header + $lines) | Write-Output
} else {
  [IO.File]::WriteAllText($outFile, (($header + $lines) -join "`n") + "`n")
  Write-Output "$total fixtures -> $outFile"
}
