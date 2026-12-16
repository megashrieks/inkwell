# docsite's site folder on the real disk (#392 review 2), which the fake disk of tests\tests_docsite.cpp
# does not model. A junction in a stamped site would take the writes of docsite pages, and docshot's
# images after docsite plan --site, to where it points (HIGH-3): both refuse such a site before a file is
# written. The disk finds a name in any case and keeps the case it has, so after docs/nav.md renames a
# section folder or a Files label in case, the pages write into the old name: the cleanup keeps those
# files and gives them the new case (HIGH-2). The probe repo, its site folders and the junction's target
# are all made in one new folder under build\, and each junction is removed before its target.
param([Parameter(Mandatory)][string]$Docsite)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$exe = (Resolve-Path $Docsite).Path
$fixture = Join-Path $root ("build\docsite-folder-test-" + [guid]::NewGuid())
$utf8 = New-Object Text.UTF8Encoding($false)
$commit = '0123456789abcdef0123456789abcdef01234567'
$junctions = [Collections.Generic.List[string]]::new()
$failures = [Collections.Generic.List[string]]::new()
function Put($name, $value) {
    $path = Join-Path $fixture $name
    $null = New-Item (Split-Path $path) -ItemType Directory -Force
    [IO.File]::WriteAllText($path, $value.Replace("`r`n", "`n"), $utf8)
}
# Runs docsite.exe in the probe repo, which it reads as the current folder.
function Run([string]$arguments) {
    $psi = New-Object Diagnostics.ProcessStartInfo $exe, $arguments
    $psi.WorkingDirectory = $fixture
    $psi.UseShellExecute = $false
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    $p = [Diagnostics.Process]::Start($psi)
    $err = $p.StandardError.ReadToEndAsync()
    $out = $p.StandardOutput.ReadToEnd()
    $p.WaitForExit()
    [pscustomobject]@{ Code = $p.ExitCode; Text = ($out + $err.Result).Replace("`r`n", "`n") }
}
function Expect([bool]$ok, [string]$what) { if (-not $ok) { $failures.Add($what) } }
# docs/nav.md: Home, the section of the two pages in folder, and the Files item label.
function Nav($folder, $label) {
    Put 'docs/nav.md' @"
# Site map

- [Home](README.md)

## Guide ``$folder``

- [Page A](guide/page-a.md)
- [Page B](guide/page-b.md)

## Files

- [$label](data.txt)

## Not on the site

- [nav.md](nav.md): this file.

"@
}
function Junction($link, $target) {
    $path = Join-Path $fixture $link
    $null = cmd /c "mklink /J `"$path`" `"$(Join-Path $fixture $target)`""
    if ($LASTEXITCODE) { throw "mklink /J $link failed" }
    $junctions.Add($path)
}
$null = New-Item $fixture -ItemType Directory
try {
    Nav 'guide' 'llms.txt'
    Put 'docs/README.md' "# Home`n`nThe probe's home page.`n"
    Put 'docs/guide/page-a.md' "# Page A`n`nThe first page.`n"
    Put 'docs/guide/page-b.md' "# Page B`n`nThe second page.`n"
    Put 'docs/data.txt' "The file of the Files item.`n"
    foreach ($f in 'src\ui\theme.cpp', 'tools\docsite\site.css', 'tools\docsite\site.js',
                   'tools\docsite\FONTS-LICENSE.txt',
                   'tools\docsite\inter-latin-wght-normal.woff2',
                   'tools\docsite\jetbrains-mono-latin-wght-normal.woff2') {
        $null = New-Item (Split-Path (Join-Path $fixture $f)) -ItemType Directory -Force
        Copy-Item (Join-Path $root $f) (Join-Path $fixture $f)
    }
    # docsite plan writes these into its job lines; no job runs here.
    foreach ($v in 'CC', 'FLAGS', 'DOCS_RELEASE_FLAGS', 'RTFLAGS', 'LFLAGS', 'GUI') { Set-Item "env:$v" 'probe' }

    # The controls: the probe repo builds, so a refusal below comes from the junction.
    $r = Run "pages control --commit $commit"
    if ($r.Code -or -not (Test-Path (Join-Path $fixture 'control\guide\page-a.html'))) {
        throw "control: pages into a new folder: exit $($r.Code): $($r.Text)"
    }
    $r = Run "plan plan --site control"
    if ($r.Code) { throw "control: plan --site a stamped folder: exit $($r.Code): $($r.Text)" }

    # A site built before, whose guide folder is now a junction to a folder outside it.
    $r = Run "pages site --commit $commit"
    if ($r.Code) { throw "pages site: exit $($r.Code): $($r.Text)" }
    $null = cmd /c "rd /s /q `"$(Join-Path $fixture 'site\guide')`""
    Put 'outside/page-a.html' 'precious'
    Junction 'site\guide' 'outside'
    $link = "site/guide: a junction or a symbolic link, which docsite neither enters nor removes: remove it`n"
    $r = Run "pages site --commit $commit"
    $left = @(Get-ChildItem -Force -Name (Join-Path $fixture 'outside'))
    $bytes = (Get-Item (Join-Path $fixture 'outside\page-a.html')).Length
    Expect ($left.Count -eq 1 -and $bytes -eq 8) `
        "pages wrote through the junction site\guide: outside holds $($left -join ', '), and page-a.html has $bytes bytes, not the 8 of 'precious'"
    Expect ($r.Code -eq 1 -and $r.Text -ceq ($link + "docsite pages: 1 error`n")) `
        "pages into a stamped site with a junction: exit $($r.Code): $($r.Text)"
    $r = Run "plan plan-linked --site site"
    Expect ($r.Code -eq 1 -and $r.Text -ceq ($link + "docsite plan: 1 error`n")) `
        "plan --site a stamped site with a junction: exit $($r.Code): $($r.Text)"
    Expect (-not (Test-Path (Join-Path $fixture 'plan-linked\jobs.txt'))) 'plan --site a stamped site with a junction wrote jobs.txt'

    # A site built before docs/nav.md renamed the section folder guide to Guide and the Files label
    # llms.txt to LLMS.txt. The pages write into guide and llms.txt, which the cleanup took for files the
    # site no longer has. Each run keeps them now, in the new case, and the check passes.
    $r = Run "pages case-site --commit $commit"
    if ($r.Code) { throw "pages case-site: exit $($r.Code): $($r.Text)" }
    Nav 'Guide' 'LLMS.txt'
    foreach ($run in 1, 2) {
        $r = Run "pages case-site --commit $commit"
        Expect ($r.Code -eq 0) "case run ${run}: pages exit $($r.Code): $($r.Text)"
        $top = @(Get-ChildItem -Force -Name (Join-Path $fixture 'case-site'))
        $pages = @(Get-ChildItem -Force -Name (Join-Path $fixture 'case-site\guide') -ErrorAction SilentlyContinue)
        Expect (($top -ccontains 'LLMS.txt') -and -not ($top -ccontains 'llms.txt')) `
            "case run ${run}: the site holds $($top -join ', '), and no LLMS.txt"
        Expect (($top -ccontains 'Guide') -and ($pages -join ', ') -ceq 'page-a.html, page-b.html') `
            "case run ${run}: the site holds $($top -join ', '), and its guide folder $($pages -join ', ')"
        $r = Run 'check case-site --noimages'
        Expect ($r.Code -eq 0) "case run ${run}: check exit $($r.Code): $($r.Text)"
    }
} finally {
    foreach ($j in $junctions) { if ([IO.Directory]::Exists($j)) { [IO.Directory]::Delete($j) } }
    $null = cmd /c "rd /s /q `"$fixture`""
}
if ($failures.Count) { throw "test_docsite_folder:`n" + ($failures -join "`n") }
Write-Host 'test_docsite_folder: passed'
