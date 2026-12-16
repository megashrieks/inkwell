# Standalone generator control. Optionally type-check the supplied examples with clang-cl.
# The notes of the API pages (docs/api-notes) are read by two generators: tools/gen_api_reference.py for
# the markdown pages and docsite pages (tools/docsite/api.cpp) for the site. Both read the notes of one
# synthetic header, and each page they write reduces to the same outline, tests/data/api-notes-outline.txt:
# a note under the declaration or the example its ## names. Each notes file that one refuses, the other
# refuses with the same first message, and docsite check --noimages passes on the site docsite wrote. With
# no -Docsite, only the generator's half runs. build.bat docs runs it with -Docsite build\docs\docsite.exe.
param([string]$Compiler, [string]$Docsite)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$fixture = Join-Path $root ("build\reference-test-" + [guid]::NewGuid())
$out = Join-Path $fixture 'out'
$inventory = Join-Path $fixture 'inventory.json'
$utf8 = New-Object Text.UTF8Encoding($false)
$exe = if ($Docsite) { (Resolve-Path $Docsite).Path }
$junction = $null
function Put($name, $value) {
    [IO.File]::WriteAllText((Join-Path $fixture $name), $value, $utf8)
}
function Run([int]$expected, [string[]]$options, [string]$diagnostic) {
    # Windows PowerShell wraps redirected native stderr as error records.
    $ErrorActionPreference = 'Continue'
    $messages = @(& python (Join-Path $root 'tools\gen_api_reference.py') $inventory --out $out @options 2>&1)
    if ($LASTEXITCODE -ne $expected) { throw "Expected generator exit $expected, got ${LASTEXITCODE}: $messages" }
    if ($diagnostic -and (($messages -join "`n") -cne $diagnostic)) {
        throw "Expected '$diagnostic', got '$messages'"
    }
}
function Bytes($name) {
    [Convert]::ToBase64String([IO.File]::ReadAllBytes((Join-Path $out $name)))
}
function ExpectText($name, $value) {
    if ((Bytes $name) -cne [Convert]::ToBase64String($utf8.GetBytes($value))) { throw "Unexpected bytes in $name" }
}
# A page as a reader meets it, a line each: its title, each declaration and example with its code as | lines,
# each link back to an example shown above, and each paragraph of a note as its words. Links keep their
# text, and code spans lose their marks: `planted(Seed{7})` and <code>planted(Seed{7})</code> are both
# planted(Seed{7}).
function CodeLines([string]$code) {
    foreach ($line in $code -split "`n") { if ($line) { "| $line" } else { '|' } }
}
function Paragraph([string]$words) {
    if ($words -cmatch '^Example: (.*), above\.$') { "link: $($Matches[1])" } else { "note: $words" }
}
function MarkdownOutline([string]$text) {
    $para = @()
    $fence = ''
    $example = ''
    foreach ($line in @($text.Replace("`r`n", "`n") -split "`n") + '') {
        if ($fence) {
            if ($line -ceq $fence) { $fence = '' } elseif ($line) { "| $line" } else { '|' }
            continue
        }
        if ($line -cmatch '^(```+)cpp$') {
            $fence = $Matches[1]
            if ($example) { "example: $example" } else { 'declaration:' }
            $example = ''
            continue
        }
        if ($line.Trim()) {
            $para += $line
            continue
        }
        if (-not $para) { continue }
        $words = (($para -join ' ') -creplace '\[([^\]]*)\]\([^)]*\)', '$1' -creplace '`', '' -creplace '\s+', ' ').Trim()
        $para = @()
        if ($words -cmatch '^# (.*)$') { "title: $($Matches[1])" }
        elseif ($words -cmatch '^Example \((.*)\):$') { $example = $Matches[1] }
        else { Paragraph $words }
    }
}
function HtmlText([string]$html) { [Net.WebUtility]::HtmlDecode(($html -creplace '<[^>]*>', '')) }
# The page's main element, without the crumbs, the lead, the include line, the list of symbols, the
# symbols' headings and the pictures, which the markdown page does not have.
function HtmlOutline([string]$html) {
    $main = [regex]::Match($html, '(?s)<main class="doc" id="content">(.*)</main>').Groups[1].Value
    $body = '<div class="code-body"><div class="code-gutter" aria-hidden="true">[^<]*</div><pre><code>'
    $parts = '(?s)<h1>(?<title>.*?)</h1>|<div class="code decl">' + $body + '(?<decl>.*?)</code></pre></div></div>' +
        '|<div class="code"(?: id="[^"]*")?><div class="code-bar">.*?<span class="file">(?<file>.*?)</span>.*?</div>' +
        $body + '(?<code>.*?)</code></pre></div></div>|<p>(?<p>.*?)</p>'
    foreach ($m in [regex]::Matches($main, $parts)) {
        if ($m.Groups['title'].Success) {
            "title: $(HtmlText $m.Groups['title'].Value)"
        } elseif ($m.Groups['decl'].Success) {
            'declaration:'
            CodeLines (HtmlText $m.Groups['decl'].Value)
        } elseif ($m.Groups['file'].Success) {
            "example: $(HtmlText $m.Groups['file'].Value)"
            CodeLines (HtmlText $m.Groups['code'].Value)
        } else {
            $words = ((HtmlText $m.Groups['p'].Value) -creplace '\s+', ' ').Trim()
            Paragraph $words
        }
    }
}
function ExpectOutline([string]$what, [string[]]$got) {
    $path = Join-Path $root 'tests\data\api-notes-outline.txt'
    $want = @([IO.File]::ReadAllText($path).Replace("`r`n", "`n").TrimEnd("`n") -split "`n")
    for ($i = 0; $i -lt [Math]::Max($want.Count, $got.Count); $i++) {
        if ($want[$i] -cne $got[$i]) { throw "${what}: line $($i + 1) of the outline is '$($got[$i])', not '$($want[$i])'" }
    }
}
$null = New-Item $fixture -ItemType Directory -Force
try {
    $a = '#include "angle.h"' + "`n" + 'static_assert(turn(3) == 6);'
    $b = '#include "garden/seed.h"' + "`n" + 'static_assert(planted(Seed{7}) == 7 && grown(Seed{7}));'
    $c = '#include "garden/seed.h"' + "`n" + 'static_assert(sprout(Seed{1}) == 2);'
    $intro = '# A small garden'
    Put 'intro.md' ($intro + "`r`n")
    Put 'angle.h' 'constexpr int turn(int n) { return n * 2; }'
    $null = New-Item (Join-Path $fixture 'garden') -ItemType Directory
    Put 'garden/seed.h' ("struct Seed { int value; };`nconstexpr int planted(Seed s) { return s.value; }`n" +
        "constexpr int sprout(Seed s) { return s.value + 1; }`nconstexpr bool grown(Seed s) { return s.value > 5; }")
    Put 'turn.cpp' ($a.Replace("`n", "`r`n") + "`r`n")
    Put 'seed.cpp' $b
    Put 'sprout.cpp' $c
    # Seed and planted share one example, shown once after planted; grown points back to it.
    $headers = @(
        @{header='garden/seed.h'; symbols=@(
            @{declaration='struct Seed'; example='seed.cpp'}
            @{declaration='constexpr int planted(Seed s)'; example='seed.cpp'}
            @{declaration='constexpr int sprout(Seed s)'; example='sprout.cpp'}
            @{declaration='constexpr bool grown(Seed s)'; example='seed.cpp'}
        )}
        @{header='angle.h'; symbols=@(@{declaration='constexpr int turn(int n)'; example='turn.cpp'})}
    )
    $spec = @{pages=@('intro.md'); headers=$headers}
    function Save { Put 'inventory.json' ($spec | ConvertTo-Json -Depth 6) }
    Save
    if ($Compiler) {
        foreach ($mode in '/Od','/O2') {
            & $Compiler /nologo /std:c++20 /Zs $mode (Join-Path $fixture 'turn.cpp') (Join-Path $fixture 'seed.cpp') (Join-Path $fixture 'sprout.cpp')
            if ($LASTEXITCODE) { throw "Example compilation failed: $mode" }
        }
    }

    Put 'inventory.json' '{"pages":[],"headers":[{"header":"angle.h","symbols":[]}],"headers":[{"header":"seed.h","symbols":[]}]}'
    Run 1 @() "reference: duplicate JSON key 'headers'"
    if (Test-Path $out) { throw 'Duplicate keys produced output' }
    Put 'inventory.json' '{"pages":[],"headers":[{"header":"angle.h","symbols":[{"declaration":"int turn(int n)","example":"turn.cpp","example":"seed.cpp"}]}]}'
    Run 1 @() "reference: duplicate JSON key 'example'"
    if (Test-Path $out) { throw 'Duplicate example keys produced output' }
    Save
    Run 1 @('--check')
    if (Test-Path $out) { throw 'Check mode created output' }
    Run 0
    $angle = @('# `angle.h`','','```cpp','constexpr int turn(int n)','```','','Example (`turn.cpp`):','','```cpp',$a,'```') -join "`n"
    $seed = @('# `garden/seed.h`','','```cpp','struct Seed','```','',
        '```cpp','constexpr int planted(Seed s)','```','','Example (`seed.cpp`):','','```cpp',$b,'```','',
        '```cpp','constexpr int sprout(Seed s)','```','','Example (`sprout.cpp`):','','```cpp',$c,'```','',
        '```cpp','constexpr bool grown(Seed s)','```','','Example: `seed.cpp`, above.') -join "`n"
    ExpectText 'docs/api/angle.md' ($angle + "`n")
    ExpectText 'docs/api/garden/seed.md' ($seed + "`n")
    $bundle = ($intro,$angle,$seed -join "`n`n") + "`n"
    ExpectText 'llms-full.txt' $bundle
    $spec.headers = @($headers[1], $headers[0])
    Save
    Run 0 @('--check')

    Put 'turn.cpp' ($a + "`n// changed example")
    Run 1 @('--check')
    ExpectText 'docs/api/angle.md' ($angle + "`n")
    ExpectText 'llms-full.txt' $bundle
    Run 0
    ExpectText 'docs/api/angle.md' ($angle.Replace($a, ($a + "`n// changed example")) + "`n")
    ExpectText 'llms-full.txt' ($bundle.Replace($a, ($a + "`n// changed example")))
    Put 'out/llms-full.txt' 'stale bundle only'
    Run 1 @('--check')
    ExpectText 'llms-full.txt' 'stale bundle only'
    Run 0
    Run 0 @('--check')

    Put 'out/docs/api/obsolete.md' 'obsolete page only'
    Run 1 @('--check') 'reference: unexpected reference page (remove it or correct the inventory): docs/api/obsolete.md'
    Remove-Item -LiteralPath (Join-Path $out 'docs/api/obsolete.md')
    Run 0 @('--check')
    $spec.headers = @($headers[1], $headers[1])
    Save
    Run 1
    $spec.headers = $headers
    $headers[0].symbols[0].example = 'absent.cpp'
    Save
    Run 1
    $headers[0].symbols[0].example = 'seed.cpp'
    Save
    Run 0 @('--check')
    $headers[0].symbols[2].example = 'garden/seed.cpp'
    Save
    Run 1 @('--check') 'reference: garden/seed.h: two examples are named seed.cpp: seed.cpp and garden/seed.cpp'
    $headers[0].symbols[2].example = 'sprout.cpp'
    Save
    Run 0 @('--check')
    $spec.headers = @($headers) + @{header='../escape.h'; symbols=$headers[0].symbols}
    Save
    Run 1 @('--check') 'reference: header: expected a portable relative path'

    $out = Join-Path $fixture 'dotted-parent'
    Put 'inventory.json' '{"pages":[],"headers":[{"header":"v1.md/angle.h","symbols":[]}]}'
    Run 0
    Run 0 @('--check')
    Run 0
    $page = 'docs/api/v1.md/angle.md'
    ExpectText $page ('# `v1.md/angle.h`' + "`n")
    ExpectText 'llms-full.txt' ('# `v1.md/angle.h`' + "`n")
    Remove-Item -LiteralPath (Join-Path $out $page)
    $null = New-Item (Join-Path $out $page) -ItemType Directory
    Run 1 @('--check') "reference: ${page}: expected a regular output file"
    Run 1 @() "reference: ${page}: expected a regular output file"

    # The notes, in a repository that both generators read as they read this one. garden/seed.h has two
    # hash_of, whose headings are hash_of and hash_of-1, and seed.cpp, which Seed, planted and grown share:
    # it shows after planted, and grown links back to it. seed_bed.cpp draws UI, so the site shows its picture,
    # which the words after its name describe: alt="A & B < C". The notes come in another order than the page's.
    $repo = Join-Path $fixture 'repo'
    $inventory = Join-Path $repo 'consumer-api.json'
    $out = $repo
    function PutRepo($name, $value) {
        $path = Join-Path $repo $name
        $null = New-Item (Split-Path $path) -ItemType Directory -Force
        [IO.File]::WriteAllText($path, $value, $utf8)
    }
    $examples = 'docs/examples/reference/garden'
    function PutInventory([string]$last = 'hash.cpp') {
        $symbols = @(
            @('struct Seed', 'seed.cpp'), @('constexpr int planted(Seed s)', 'seed.cpp'),
            @('constexpr int sprout(Seed s)', 'sprout.cpp'), @('constexpr bool grown(Seed s)', 'seed.cpp'),
            @('Node* Bed(Seed s)', 'seed_bed.cpp'),
            @('constexpr int hash_of(Seed s)', 'hash.cpp'), @('constexpr int hash_of(int n)', $last)
        ) | ForEach-Object { "  {""declaration"": ""$($_[0])"", ""example"": ""$examples/$($_[1])""}" }
        PutRepo 'consumer-api.json' ("{""pages"": [], ""headers"": [{""header"": ""garden/seed.h"", ""symbols"": [`n" +
            ($symbols -join ",`n") + "`n]}]}`n")
    }
    $noteLines = @(
        'The garden header plants a `Seed` and watches it grow: `planted(Seed{7})` gives 7.'
        'Each function is `constexpr`, so a `static_assert` checks it as the program compiles.'
        ''
        '## Seed'
        ''
        'A `Seed` holds the number a plant grows from: `Seed{7}` has the value 7.'
        ''
        '## seed.cpp'
        ''
        'The example plants `Seed{7}` and checks two answers. [The catalog](../../guide/reference.md) lists the other headers.'
        ''
        '## grown'
        ''
        '`grown` is true once the value is above 5: `grown(Seed{7})` is true.'
        ''
        '`grown(Seed{5})` is false, so 6 is the smallest value that has grown.'
        ''
        '## planted'
        ''
        '`planted` gives the value back: `planted(Seed{7})` is 7.'
        ''
        '## sprout'
        ''
        '`sprout` adds 1 to the value: `sprout(Seed{1})` is 2.'
        ''
        '## sprout.cpp'
        ''
        'The example checks that a sprout is more than the seed it came from.'
        ''
        '## hash_of'
        ''
        '`hash_of(Seed s)` gives a number for a seed: `hash_of(Seed{3})` is 9.'
        ''
        '## hash_of-1'
        ''
        '`hash_of(int n)` gives the same number for an int: `hash_of(3)` is 9 too.'
        ''
        '## hash.cpp'
        ''
        'The example checks that a seed and its value hash alike.'
        ''
        '## Bed'
        ''
        '`Bed` draws the bed that a seed grows in: `Bed(Seed{7})` shows the seed 7 in it.'
        ''
        '## seed_bed.cpp alt="A & B < C"'
        ''
        'The example draws the bed of `Seed{7}`.'
    )
    $notes = 'docs/api-notes/garden/seed.md'
    # The notes with line $at made $text, and the lines $drop left out (1-based).
    function PutNotes([int]$at = 0, [string]$text = '', [int[]]$drop = @()) {
        $lines = for ($i = 1; $i -le $noteLines.Count; $i++) {
            if ($drop -contains $i) { continue }
            if ($i -eq $at) { $text } else { $noteLines[$i - 1] }
        }
        PutRepo $notes (($lines -join "`n") + "`n")
    }
    PutRepo 'src/garden/seed.h' ("#pragma once`n`nstruct Seed {`n  int value;`n};`n" +
        "constexpr int planted(Seed s) { return s.value; }`nconstexpr int sprout(Seed s) { return s.value + 1; }`n" +
        "constexpr bool grown(Seed s) { return s.value > 5; }`nconstexpr int hash_of(Seed s) { return s.value * 3; }`n" +
        "constexpr int hash_of(int n) { return n * 3; }`n`nstruct Node;`nNode* Bed(Seed s);`n")
    PutRepo "$examples/seed.cpp" "#include ""garden/seed.h""`n`nstatic_assert(planted(Seed{7}) == 7 && grown(Seed{7}));`n"
    PutRepo "$examples/sprout.cpp" "#include ""garden/seed.h""`n`nstatic_assert(sprout(Seed{1}) > planted(Seed{1}));`n"
    PutRepo "$examples/hash.cpp" "#include ""garden/seed.h""`n`nstatic_assert(hash_of(Seed{3}) == hash_of(3));`n"
    PutRepo "$examples/seed_bed.cpp" "#include ""garden/seed.h""`n`nNode* example() { return Bed(Seed{7}); }`n"
    PutInventory
    PutNotes
    PutRepo 'docs/nav.md' ("# Site map`n`n- [Home](README.md)`n`n## API reference ``api```n`n" +
        "- [Find an API by task](guide/reference.md)`n- [The API pages](../consumer-api.json): one page per header.`n`n" +
        "## Not on the site`n`n- [api/](api/): the API pages are made from ``consumer-api.json``.`n" +
        "- [api-notes/](api-notes/): their notes.`n- [nav.md](nav.md): this file.`n")
    PutRepo 'docs/README.md' "# Home`n`nThe garden's home page.`n"
    PutRepo 'docs/guide/reference.md' ("# Find an API by task`n`n## Garden`n`n" +
        "- [``garden/seed.h``](../api/garden/seed.md): Seeds and how they grow. [Header](../../src/garden/seed.h)`n")
    foreach ($f in 'src\ui\theme.cpp', 'tools\docsite\site.css', 'tools\docsite\site.js',
        'tools\docsite\FONTS-LICENSE.txt',
        'tools\docsite\inter-latin-wght-normal.woff2',
        'tools\docsite\jetbrains-mono-latin-wght-normal.woff2') {
        $null = New-Item (Split-Path (Join-Path $repo $f)) -ItemType Directory -Force
        Copy-Item (Join-Path $root $f) (Join-Path $repo $f)
    }
    if ($Compiler) {
        foreach ($mode in '/Od','/O2') {
            & $Compiler /nologo /std:c++20 /Zs $mode /I (Join-Path $repo 'src') (Join-Path $repo "$examples/seed.cpp") `
                (Join-Path $repo "$examples/sprout.cpp") (Join-Path $repo "$examples/hash.cpp") `
                (Join-Path $repo "$examples/seed_bed.cpp")
            if ($LASTEXITCODE) { throw "Notes example compilation failed: $mode" }
        }
    }
    # docsite, from the repository's folder as build.bat docs runs it. Its messages go to stdout.
    function RunDocsite([string]$arguments) {
        $psi = New-Object Diagnostics.ProcessStartInfo $exe, $arguments
        $psi.WorkingDirectory = $repo
        $psi.UseShellExecute = $false
        $psi.RedirectStandardOutput = $true
        $psi.RedirectStandardError = $true
        $p = [Diagnostics.Process]::Start($psi)
        $err = $p.StandardError.ReadToEndAsync()
        $text = $p.StandardOutput.ReadToEnd()
        $p.WaitForExit()
        [pscustomobject]@{ Code = $p.ExitCode; Text = ($text + $err.Result).Replace("`r`n", "`n") }
    }
    function Pages { RunDocsite 'pages site --commit 0123456789abcdef0123456789abcdef01234567' }
    # Both generators refuse the notes, each with $message first.
    function Refused([string]$message) {
        Run 1 @() "reference: $message"
        if (-not $exe) { return }
        $r = Pages
        if ($r.Code -ne 1 -or ($r.Text -split "`n")[0] -cne $message) {
            throw "docsite pages: expected exit 1 and '$message' first, got exit $($r.Code): $($r.Text)"
        }
    }
    Run 0
    # A picture is the site's alone: the markdown page shows neither it nor the words that describe it.
    $markdown = [IO.File]::ReadAllText((Join-Path $repo 'docs/api/garden/seed.md'))
    if ($markdown.Contains('alt=')) { throw "docs/api/garden/seed.md shows the alt= of a picture: $markdown" }
    ExpectOutline 'docs/api/garden/seed.md' (MarkdownOutline $markdown)
    if ($exe) {
        $r = Pages
        if ($r.Code) { throw "docsite pages: exit $($r.Code): $($r.Text)" }
        $html = [IO.File]::ReadAllText((Join-Path $repo 'site/api/garden/seed.html'))
        ExpectOutline 'site/api/garden/seed.html' (HtmlOutline $html)
        # Its two images, light and dark, say the words with & and < escaped.
        $alts = [regex]::Matches($html, '<img [^>]*alt="([^"]*)"') | ForEach-Object { $_.Groups[1].Value }
        if (($alts -join '|') -cne 'A &amp; B &lt; C|A &amp; B &lt; C') { throw "site/api/garden/seed.html: images alt=$alts" }
        # Each link and id of the site holds, as build.bat docs noimages checks the real one: the list of symbols, the
        # heading's own # link, the "On this page" list and the search index find the second hash_of at hash_of-1.
        $r = RunDocsite 'check site --noimages'
        if ($r.Code) { throw "docsite check: exit $($r.Code): $($r.Text)" }
    }
    $rejected = @(
        @{at = 12; text = '##'; message = "${notes}(12): ## names nothing: give it a symbol's id or an example's file name"}
        @{at = 12; text = '## bloom'; message = "${notes}(12): ## bloom names no symbol or example of garden/seed.h"}
        @{at = 12; text = '## grown tall'; message = "${notes}(12): ## grown names a symbol: its heading has no other words"}
        @{at = 18; text = '## grown'; message = "${notes}(18): ## grown is on line 12 already"}
        @{at = 15; text = '```cpp'; message = "${notes}(15): notes hold no code blocks: put the code in an example file"}
        @{at = 15; text = '~~~'; message = "${notes}(15): notes hold no code blocks: put the code in an example file"}
        @{at = 15; text = '~~~ `seed`'; message = "${notes}(15): notes hold no code blocks: put the code in an example file"}
        @{at = 12; text = '### grown'
            message = "${notes}(12): a ### heading: the notes have only ## headings, each naming a symbol or an example"}
        @{drop = @(20); message = "${notes}(18): ## planted has no note under it"}
        @{drop = @(1, 2, 3); message = "${notes}(1): the notes start with an intro, a paragraph or more before the first ##"}
        @{drop = @(12..17); message = "${notes}: ## grown is missing: once a header has notes, each symbol and example has one"}
    )
    foreach ($row in $rejected) {
        PutNotes $row.at $row.text $row.drop
        Refused $row.message
    }
    # A line that starts with ``` and has another ` after them opens no code block: it is a paragraph that starts with
    # inline code, here `Seed{7}` with its backticks.
    PutNotes 10 '``` `Seed{7}` ``` is the seed the example plants.'
    Run 0
    if ($exe) {
        $r = Pages
        $html = [IO.File]::ReadAllText((Join-Path $repo 'site/api/garden/seed.html'))
        if ($r.Code -or -not $html.Contains('<code>`Seed{7}`</code> is the seed the example plants.')) {
            throw "docsite pages (inline code): exit $($r.Code): $($r.Text)"
        }
    }
    # Notes the generator takes and docsite refuses as it renders the page: $message and the count of errors, without
    # the line that counts the pages made, which read as a site that was made when it came above them.
    function DocsiteRefused([string]$message) {
        Run 0
        if (-not $exe) { return }
        $r = Pages
        if ($r.Code -ne 1 -or $r.Text -cne "$message`ndocsite pages: 1 error`n") {
            throw "docsite pages: expected exit 1 and only '$message', got exit $($r.Code): $($r.Text)"
        }
    }
    PutNotes 10 '<div>Seeds</div>'
    DocsiteRefused "${notes}(10): raw HTML: write it in markdown"
    # The notes as bytes, each line ended by $eol, with line $at made $bytes.
    function PutNoteBytes([int]$at, [byte[]]$bytes, [string]$eol) {
        $data = New-Object Collections.Generic.List[byte]
        for ($i = 1; $i -le $noteLines.Count; $i++) {
            if ($i -eq $at) { $data.AddRange($bytes) } else { $data.AddRange($utf8.GetBytes($noteLines[$i - 1])) }
            $data.AddRange($utf8.GetBytes($eol))
        }
        [IO.File]::WriteAllBytes((Join-Path $repo $notes), $data.ToArray())
    }
    # Notes that are not UTF-8, refused at the line of the first bad byte: 0xFF starts no character, and E2 82 is
    # the start of a character cut short (the euro sign is E2 82 AC), here with CR LF line ends.
    PutNoteBytes 1 ([byte[]]($utf8.GetBytes('Intro ') + 0xFF + $utf8.GetBytes('.'))) "`n"
    Refused "${notes}(1): this line is not valid UTF-8: save the notes as UTF-8"
    PutNoteBytes 6 ([byte[]]($utf8.GetBytes('A ') + 0xE2 + 0x82 + $utf8.GetBytes(' seed.'))) "`r`n"
    Refused "${notes}(6): this line is not valid UTF-8: save the notes as UTF-8"
    # A lone CR ends a line, as the markdown reads it: notes with CR line ends give the same pages.
    PutNoteBytes 0 $null "`r"
    Run 0
    ExpectOutline 'docs/api/garden/seed.md (CR)' (MarkdownOutline ([IO.File]::ReadAllText((Join-Path $repo 'docs/api/garden/seed.md'))))
    if ($exe) {
        $r = Pages
        if ($r.Code) { throw "docsite pages (CR): exit $($r.Code): $($r.Text)" }
        ExpectOutline 'site/api/garden/seed.html (CR)' (HtmlOutline ([IO.File]::ReadAllText((Join-Path $repo 'site/api/garden/seed.html'))))
    }
    # A notes file of no header fails before any notes are read, in both: weed.md, though seed.md has a ## bloom that
    # names nothing of garden/seed.h.
    PutNotes 12 '## bloom'
    PutRepo 'docs/api-notes/garden/weed.md' "Weeds grow anywhere.`n"
    Refused ("docs/api-notes/garden/weed.md: no header of consumer-api.json has these notes: a header's notes are" +
        ' docs/api-notes/<header without .h>.md')
    Remove-Item -LiteralPath (Join-Path $repo 'docs/api-notes/garden/weed.md')
    PutNotes
    # A junction in the notes folder, to a folder of this test's: the generator read the notes past it and docsite
    # did not, and both passed. The junction is removed before its target.
    $garden = Join-Path $repo 'docs\api-notes\garden'
    $target = Join-Path $fixture 'garden-notes'
    Move-Item -LiteralPath $garden $target
    $null = cmd /c "mklink /J `"$garden`" `"$target`""
    if ($LASTEXITCODE) { throw 'mklink /J docs\api-notes\garden failed' }
    $junction = $garden
    Refused 'docs/api-notes/garden: a junction or a symbolic link, which docsite neither enters nor removes: remove it'
    [IO.Directory]::Delete($junction)
    $junction = $null
    Move-Item -LiteralPath $target $garden
    # docs/api-notes itself a junction, to a folder of this test's: both generators entered it and made pages of the
    # notes there. The junction is removed before its target.
    $apiNotes = Join-Path $repo 'docs\api-notes'
    $target = Join-Path $fixture 'api-notes'
    Move-Item -LiteralPath $apiNotes $target
    $null = cmd /c "mklink /J `"$apiNotes`" `"$target`""
    if ($LASTEXITCODE) { throw 'mklink /J docs\api-notes failed' }
    $junction = $apiNotes
    Refused 'docs/api-notes: a junction or a symbolic link, which docsite neither enters nor removes: remove it'
    [IO.Directory]::Delete($junction)
    $junction = $null
    Move-Item -LiteralPath $target $apiNotes
    # An example named as a symbol's heading is, which a ## could name either.
    PutRepo "$examples/sprout" "#include ""garden/seed.h""`n"
    PutInventory 'sprout'
    Refused "${notes}: the example sprout has the id of a symbol of garden/seed.h: rename the example file"
    PutInventory
    Run 0 @('--check')
    Write-Output 'Reference controls passed.'
} finally {
    if ($junction -and [IO.Directory]::Exists($junction)) { [IO.Directory]::Delete($junction) }
    Remove-Item -LiteralPath $fixture -Recurse -Force
}
exit 0
