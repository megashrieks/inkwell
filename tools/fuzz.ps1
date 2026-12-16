# Runs the libFuzzer targets (fuzz/*_fuzz.cpp) on persistent corpora in build/fuzz/corpus/<name>,
# after building them (build.bat fuzz / build.sh fuzz). Crashes, leaks and timeouts stop the run
# with the sanitizer report; the input that triggered it is saved in build/fuzz/artifacts.
#   tools\fuzz.ps1                              every target, 60 s each
#   tools\fuzz.ps1 -Target font -Seconds 900 -Jobs 4
#   build\fuzz\font_fuzz.exe build\fuzz\artifacts\font-crash-<sha1>    replays one input
# Corpora start from seeds: system fonts for the font target. Works on Windows and Linux (pwsh).
param(
  [string]$Target = "",
  [int]$Seconds = 60,
  [int]$Jobs = 1,
  [switch]$NoBuild
)
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$out = Join-Path $root "build/fuzz"

if (-not $NoBuild) {
  # call: a plain "cmd /c file.bat" drops the batch file's exit code.
  if ($IsLinux) { & sh (Join-Path $root "build.sh") fuzz } else { & $env:ComSpec /c "call `"$(Join-Path $root 'build.bat')`" fuzz" }
  if ($LASTEXITCODE -ne 0) { throw "fuzz build failed" }
}

function Add-Seeds([string]$name, [string]$corpus) {
  switch ($name) {
    "jpeg" {
      Get-ChildItem (Join-Path $root "tests/data/images") -Filter "*.jpg" | Copy-Item -Destination $corpus
    }
    "font" {
      $files = if ($IsLinux) {
        Get-ChildItem /usr/share/fonts -Recurse -Include "DejaVuSans.ttf", "DejaVuSansMono.ttf", "DejaVuSerif.ttf" -ErrorAction SilentlyContinue
      } else {
        $fonts = Join-Path $env:WINDIR "Fonts"
        "marlett.ttf", "symbol.ttf", "webdings.ttf", "consola.ttf", "segoeui.ttf", "cambria.ttc" |
          ForEach-Object { Join-Path $fonts $_ } | Where-Object { Test-Path $_ } | Get-Item
      }
      $files | ForEach-Object { Copy-Item $_.FullName $corpus }
    }
    "color_glyph" {
      $files = if ($IsLinux) {
        Get-ChildItem /usr/share/fonts -Recurse -Include "NotoColorEmoji.ttf" -ErrorAction SilentlyContinue
      } elseif ($IsMacOS) {
        Get-Item "/System/Library/Fonts/Apple Color Emoji.ttc" -ErrorAction SilentlyContinue
      } else {
        Get-Item (Join-Path $env:WINDIR "Fonts/seguiemj.ttf") -ErrorAction SilentlyContinue
      }
      $files | ForEach-Object { Copy-Item $_.FullName $corpus }
    }
    "svg" {
      # Path data with a trailing newline (the selector byte: path data, width 3, butt caps).
      $seeds = "M4 12h16M12 4v16", "M12 2a10 10 0 1 0 0 20a10 10 0 1 0 0-20z", "m6 9 6 6 6-6",
               "M3 3h18v18H3zM8 8l8 8m0-8-8 8", "M21 12a9 9 0 1 1-6.219-8.56", "M4 4c4 0 4 8 8 8s4-8 8-8q2 6 0 12t-4 4"
      $i = 0
      foreach ($s in $seeds) { [IO.File]::WriteAllText((Join-Path $corpus "seed$i"), "$s`n"); $i++ }
    }
    "text" {
      $seeds = "Hello, world! office fi-ffl a/b", "日本語のテキストを折り返す", "👩‍👩‍👧 🇺🇸🇯🇵 é ǹ", "a-b/c d e`r`nf`tg", "مرحبا بالعالم שלום"
      $i = 0
      foreach ($s in $seeds) { [IO.File]::WriteAllText((Join-Path $corpus "seed$i"), $s); $i++ }
    }    "json" {
      # First byte: the mode (0/1 raw JSON, 2 document, 3 step); see fuzz/json_fuzz.cpp.
      $doc = '{"type":"doc","content":[{"type":"paragraph","content":[{"type":"text","text":"Hi "},{"type":"text","text":"there","marks":[{"type":"link","attrs":{"href":"https://x.org"}}]}]},{"type":"blockquote","content":[{"type":"paragraph"}]}]}'
      $step = '{"step":"replace","from":2,"to":5,"slice":{"content":[{"type":"text","text":"x"}]}}'
      $seeds = @(([char]0) + '{"a":[1,2.5e-3,true,null,"\u00e9\ud83d\ude00"],"b":{}}'), (([char]2) + $doc), (([char]3) + $step),
               (([char]3) + '{"step":"add_mark","from":1,"to":6,"mark":{"type":"em"}}')
      $i = 0
      foreach ($s in $seeds) { [IO.File]::WriteAllText((Join-Path $corpus "seed$i"), $s); $i++ }
    }
    "binary" {
      # Encoded documents and chunk stores for every mode, written by the target itself.
      & (Join-Path $out "binary_fuzz$exeSuffix") --seeds $corpus
      if ($LASTEXITCODE -ne 0) { throw "binary seeds failed" }
    }
    "envelope" {
      # First byte: the state (0 every plugin, 1 blocks and marks); see fuzz/envelope_fuzz.cpp.
      $doc = '{"format":"inkwell","v":1,"types":{"heading":1},"doc":{"type":"doc","content":[{"type":"heading","attrs":{"level":2},"content":[{"type":"text","text":"T"}]},{"type":"bullet_list","content":[{"type":"list_item","content":[{"type":"paragraph","content":[{"type":"text","text":"a","marks":[{"type":"em"}]}]}]}]},{"type":"widget","attrs":{"x":[1,{"y":null}]}}]}}'
      $seeds = @(([char]0) + $doc), (([char]1) + $doc), (([char]0) + '{"type":"doc","content":[{"type":"table","content":[{"type":"table_row","content":[{"type":"table_cell","content":[{"type":"paragraph"}]}]}]}]}')
      $i = 0
      foreach ($s in $seeds) { [IO.File]::WriteAllText((Join-Path $corpus "seed$i"), $s); $i++ }
    }
    "html" {
      # First byte: the state (0 every plugin, 1 blocks and marks); see fuzz/html_fuzz.cpp.
      $seeds = @(([char]0) + '<h2>Title</h2><p>Hi <b>bold</b> <a href="https://x.org">link</a><br>&amp; &eacute;</p><ul><li><p>one</p><ul><li>two</li></ul></li></ul>'),
               (([char]0) + '<table><tr><th>h</th><td colspan="2">c</td></tr></table><pre><code class="language-c">int x;</code></pre><blockquote><p>q</p></blockquote><hr><img src="a.png" alt="x">'),
               (([char]1) + '<div><span style="font-weight:bold">x</span><ol start="3"><li>a</li></ol><input type="checkbox" checked></div>')
      $i = 0
      foreach ($s in $seeds) { [IO.File]::WriteAllText((Join-Path $corpus "seed$i"), $s); $i++ }
    }
    "markdown_format" {
      # First byte: the state (0 every plugin, 1 blocks and marks); see fuzz/markdown_format_fuzz.cpp.
      $seeds = @(([char]0) + "# Title`n`nHi **bold** _em_ ``code`` [link](https://x.org)`n`n- one`n  - two`n- [x] done`n`n1. a`n2. b`n"),
               (([char]0) + "> quote`n> more`n`n``````c`nint x;`n```````n`n| a | b |`n|---|:-:|`n| 1 | 2 |`n`n---`n`n![alt](a.png)`n"),
               (([char]1) + "Setext`n===`n`n    indented`n`n<div>html</div>`n`n\*escaped\* &amp; &#233;`n"),
               (([char]0) + "<aside class=`"ink-callout`" data-variant=`"warning`" data-icon=`"a&#10;b`">`n<p>x &lt;/aside> <!-- &#96;</p></aside>`n`n<pre>a`n`nb</pre>`n<!-- c`n`n-->`n"),
               (([char]0) + "a <span class=`"ink-mention`" data-mention=`"7`" data-label=`"x&#10;y`"><span class=`"ink-mention-char`">@</span>x y</span> *<b>b</b>* <x>open`n")
      $i = 0
      foreach ($s in $seeds) { [IO.File]::WriteAllText((Join-Path $corpus "seed$i"), $s); $i++ }
    }    "png" {
      # First byte 0: PNG. A tiny valid PNG made by the platform's own encoder would need a build;
      # Windows ships small PNGs, Linux CI uses any found under /usr/share.
      $pngs = if ($IsLinux) { Get-ChildItem /usr/share -Recurse -Filter *.png -ErrorAction SilentlyContinue | Where-Object { $_.Length -lt 4096 } | Select-Object -First 8 }
              else { Get-ChildItem "$env:WINDIR\Web", "$env:WINDIR\SystemResources" -Recurse -Filter *.png -ErrorAction SilentlyContinue | Where-Object { $_.Length -lt 8192 } | Select-Object -First 8 }
      $i = 0
      foreach ($f in $pngs) { [IO.File]::WriteAllBytes((Join-Path $corpus "seed$i"), [byte[]](@(0) + [IO.File]::ReadAllBytes($f.FullName))); $i++ }
    }    "clipboard" {
      # First byte: the parser (0 CF_HTML, 5 uri-list, 7 text); see fuzz/clipboard_fuzz.cpp.
      $html = "<html><body><!--StartFragment--><b>bold</b><!--EndFragment--></body></html>"
      $cf = "Version:0.9`r`nStartHTML:0000000105`r`nEndHTML:{0:D10}`r`nStartFragment:0000000141`r`nEndFragment:{1:D10}`r`n" -f (105 + $html.Length), (105 + $html.Length - 36)
      $seeds = @(([char]0) + $cf + $html), (([char]5) + "# comment`r`nfile:///home/u/a%20b.md`r`nhttps://x.org/`r`n"), (([char]7) + "a`r`nb`rc`nd")
      $i = 0
      foreach ($s in $seeds) { [IO.File]::WriteAllText((Join-Path $corpus "seed$i"), $s); $i++ }
    }
    "markdown" {
      # First byte: the options (GFM, mentions and ticket refs on, a nesting cap varying per seed);
      # the repository's own Markdown files make the rest.
      $i = 0
      foreach ($f in Get-ChildItem $root -Filter *.md) {
        [IO.File]::WriteAllBytes((Join-Path $corpus "seed$i"), [byte[]](@(7 + 8 * ($i % 32)) + [IO.File]::ReadAllBytes($f.FullName)))
        $i++
      }
    }
  }
}

$exeSuffix = if ($IsLinux) { "" } else { ".exe" }
$targets = Get-ChildItem (Join-Path $root "fuzz") -Filter "*_fuzz.cpp" | ForEach-Object { $_.BaseName -replace "_fuzz$", "" }
if ($Target) { $targets = $targets | Where-Object { $_ -eq $Target } }
if (-not $targets) { throw "no fuzz target named '$Target'" }

$artifacts = Join-Path $out "artifacts"
New-Item -ItemType Directory -Force $artifacts | Out-Null
$failed = @()
foreach ($name in $targets) {
  $exe = Join-Path $out "${name}_fuzz$exeSuffix"
  $corpus = Join-Path $out "corpus/$name"
  if (-not (Test-Path $corpus) -or -not (Get-ChildItem $corpus)) {
    New-Item -ItemType Directory -Force $corpus | Out-Null
    Add-Seeds $name $corpus
  }
  $fargs = @("-max_total_time=$Seconds", "-timeout=10", "-rss_limit_mb=4096", "-print_final_stats=1",
            "-artifact_prefix=$(Join-Path $artifacts "$name-")")
  if ($Jobs -gt 1) { $fargs += @("-jobs=$Jobs", "-workers=$Jobs") }
  Write-Host "== $name ($Seconds s, corpus $corpus)"
  & $exe @fargs $corpus
  if ($LASTEXITCODE -ne 0) { $failed += $name }
}
if ($failed) {
  Get-ChildItem $artifacts | ForEach-Object { Write-Host "artifact: $($_.FullName)" }
  throw "fuzz targets failed: $($failed -join ', ')"
}
