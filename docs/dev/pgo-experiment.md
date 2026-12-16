# Windows PGO experiment (#255): unmeasured

This is a recipe, not a release build mode. The comparison is the same main
source (c704641e08130374498d83d965d5829cdd523dfa), with and without profile
feedback. #207 approved the ISA baseline, not PGO. Do not reuse its numbers.

The pinned revision predates the debug-only screenshot command. Its release
gallery can render the training pages below. Do not substitute a current
debug capture: it would train and compare a different binary.

## Private workload manifest

The workload families come from #255; the exact cases below are a bounded
subset of the workloads recorded in #207, comment 7470931004. They are not
a replacement for a subsequent adoption decision.

| Target | Input | What it exercises |
|---|---|---|
| gallery | Headless screenshots of `/`, `/badge`, `/card`, one each, 1280x820, light, scale 1 | The actual pages in the private gallery's scripted navigation loop (gallery.cpp). Rendering these pages does not measure navigation or native startup. |
| tax_raster | `--filter tax_raster_frame` | Full 1280x800 CPU list frame; requires two equal canvases with visible labels. |
| bench_runtime_gallery_hover | `--filter runtime_gallery_hover` | Headless button enter/leave, one pipeline frame per iteration. |
| tax_text | `--filter tax_text_draw` | The harness uses substring matching: both `tax_text_draw` and `tax_text_draw_scene_copy`, reported separately. |
| Files | **Unavailable** | No Files target on this main revision. Wait for the orchestrator to identify a landed SHA, exact private synthetic fixture and a noninteractive driver. Do not substitute spike, a drive root, a mounted drive or a user's directory. |

## Prerequisites

Reserve an exclusive non-reference Windows x64 worker first. Do not run even
one timed pair alongside another build, benchmark or profiler. A CPU snapshot
is not a reservation. Use the same power source, core policy, display settings
and toolchain for both sides. Use a disposable user/session for native startup;
do not use a shared desktop or clipboard. Do not run build.bat release/bench,
tools/perf.ps1 -Against, gallery --bench, or a full suite for this subset.

Use an x64 developer PowerShell with matching clang-cl, lld-link,
clang_rt.profile-x86_64.lib and llvm-profdata (23.1.7), fxc, MSVC and SDK.
Record exact versions, machine, power and source SHA. From the dedicated
worktree, use a **new** ignored build directory for each experiment. Stop on
any nonzero exit, missing artifact, empty profile or profile mismatch.
The snippets below share one PowerShell session. Paths passed to tools are
arguments, not command strings.

The first snippet sets up the experiment. `$ErrorActionPreference = 'Stop'`
makes any error end the script, and `throw` raises one. `Run` starts a tool,
waits for it, and throws when the tool exits with anything but 0.
`Assert-Inputs` checks that `src`, `apps`, `bench`, `tools` and `build.bat`
match the pinned revision, with no changed or extra files, ignored ones
included. The snippet then makes a fresh folder under `build\pgo-255` in the
current folder (`$PWD`), named by `[guid]::NewGuid()`, packs the pinned
revision into a zip file with `git archive` and unpacks it there with
`ExtractToDirectory`. Each shader entry, such as `vs_main:kQuadVS:quad_vs`, is
cut into its entry point, variable and header names with `Split`, and
`Substring` takes the stage (`vs` or `ps`) from its first two letters.
`Build-One` builds one target for one arm: `base` with no profile, `gen` with
counters that write a raw profile as it runs, and `use` with the merged profile.

```powershell
$ErrorActionPreference = 'Stop'
function Run($exe, [string[]]$argv) {
    & $exe @argv | Out-Host   # wait for GUI-subsystem binaries too
    if ($LASTEXITCODE -ne 0) { throw "$exe failed: $LASTEXITCODE" }
}
$sha = 'c704641e08130374498d83d965d5829cdd523dfa'
function Assert-Inputs {
    $paths = @('src','apps','bench','tools','build.bat')
    Run git (@('diff','--quiet',$sha,'--') + $paths)
    # No exclude options: this includes ignored files, not only untracked ones.
    $extra = @(git ls-files --others -- @paths)
    if ($LASTEXITCODE -ne 0 -or $extra.Count) { throw "Unexpected compiler inputs: $extra" }
}
Assert-Inputs
$root = Join-Path $PWD ("build\pgo-255\" + [guid]::NewGuid())
New-Item $root -ItemType Directory | Out-Null
# Compile only the immutable tree, not working files that could change after preflight.
Run git @('archive','--format=zip',"--output=$root\source.zip",$sha)
Add-Type -AssemblyName System.IO.Compression.FileSystem
[IO.Compression.ZipFile]::ExtractToDirectory("$root\source.zip","$root\source")
Set-Location -LiteralPath "$root\source"
$gen = "$root\headers"
New-Item $gen -ItemType Directory -Force | Out-Null
# Generate exactly the six release bytecode headers from this source, once.
foreach ($s in 'vs_main:kQuadVS:quad_vs','vs_plain:kQuadVSPlain:quad_vs_plain',
               'ps_main:kQuadPS:quad_ps','ps_side_border:kQuadPSSideBorder:quad_ps_side_border',
               'ps_effects:kQuadPSEffects:quad_ps_effects','ps_plain:kQuadPSPlain:quad_ps_plain') {
    $e,$v,$h = $s.Split(':')
    Run fxc @('/nologo','/WX','/O3','/Qstrip_reflect','/Qstrip_debug','/T',
        ($e.Substring(0,2)+'_4_0'),'/E',$e,'/Vn',$v,'/Fh',"$gen\$h.h",'src\gpu\shaders\quad.hlsl')
}
Run .\tools\check_quad_temps.bat @("$gen\quad_ps_effects.h",'11')
Run .\tools\check_quad_temps.bat @("$gen\quad_ps.h",'14')
# One uninstrumented pre-CRT guard, including the baseline ISA and /GS-.
Run clang-cl @('/nologo','/c','/O2','/MT','/GS-','/Z7','/W4','/WX','/clang:-march=x86-64',
    'src\platform\x86_64_v2.cpp',"/Fo$root\guard.obj")
$cases = [ordered]@{gallery='';tax_raster='tax_raster_frame';
    bench_runtime_gallery_hover='runtime_gallery_hover';tax_text='tax_text_draw'}
function Build-One($arm,$name) {
    $dir = "$root\$arm\$name"
    New-Item $dir -ItemType Directory | Out-Null
    $cc = @('/nologo','/std:c++20','/W4','/WX','/GR-','/EHs-c-','/utf-8','/Z7',
        '/Isrc',"/I$gen",'-fuse-ld=lld','-Wno-missing-field-initializers','/DUNICODE',
        '/D_UNICODE','/DNOMINMAX','/DWIN32_LEAN_AND_MEAN','/D_CRT_SECURE_NO_WARNINGS',
        '/O2','/MT','/DIW_DEBUG=0','/Gw','/Gy','/clang:-march=x86-64-v2')
    if ($arm -eq 'gen') { $cc += '/clang:-fprofile-generate' }
    if ($arm -eq 'use') { $cc += "/clang:-fprofile-use=$root\profiles\$name\counts.profdata" }
    $src = "bench\$name.cpp"; $sub = '/SUBSYSTEM:CONSOLE'; $libs = @('user32.lib','gdi32.lib')
    if ($name -eq 'gallery') {
        $src = 'apps\gallery\gallery.cpp'; $sub = '/SUBSYSTEM:WINDOWS'; $libs += 'dwmapi.lib'
    } else { $cc += "/DIW_COMMIT=$sha",'/DIW_DIRTY=0' }
    Run clang-cl ($cc + @($src,"/Fo$dir\$name.obj","/Fe$dir\$name.exe",'/link',
        '/DEBUG','/INCREMENTAL:NO','/STACK:8388608','/OPT:REF','/OPT:ICF','/ENTRY:iw_entry',
        "$root\guard.obj",'/alternatename:iw_crt_start=mainCRTStartup',"/PDB:$dir\$name.pdb",$sub) + $libs)
}
```

In the following loop, no phase overlaps another. Time each Build-One and the
training/merge phases separately using a stopwatch in the worker's log.
Keep the raw files and the merged profile per executable: these are unity
builds, and bench counts are not gallery or Files execution counts.

`Require-File` throws when a file is missing or empty. `Render-Page` takes one
screenshot of a gallery page, such as `/badge`, at the fixed settings of the
table above, and checks that the image was written.

```powershell
function Require-File($path) {
    $f = Get-Item -LiteralPath $path -ErrorAction Stop
    if ($f.PSIsContainer -or $f.Length -le 0) { throw "Expected a nonempty file: $path" }
}
function Render-Page($exe,$page,$out) {
    $route = if ($page -eq 'overview') {'/'} else {"/$page"}
    Run $exe @('--screenshot',$route,$out,'--mode','light','--size','1280x820','--scale','1')
    Require-File $out
}
$pages = 'overview','badge','card'
foreach ($n in $cases.Keys) {
    Build-One base $n
    Build-One gen $n
    $dir = "$root\profiles\$n"
    New-Item $dir -ItemType Directory | Out-Null
    $verified = @()
    $old = $env:LLVM_PROFILE_FILE
    try {
        $exe = "$root\gen\$n\$n.exe"
        $inputs = if ($n -eq 'gallery') { $pages } else { 'train' }
        foreach ($inputName in $inputs) {
            $inv = "$dir\$inputName"
            New-Item $inv -ItemType Directory | Out-Null
            $env:LLVM_PROFILE_FILE = "$inv\%m-%p.profraw"
            if ($n -eq 'gallery') { Render-Page $exe $inputName "$inv\$inputName.png" }
            else { Run $exe @('--filter',$cases[$n],'--seconds','1','--json',"$inv\train.jsonl") }
            $raw = @(Get-ChildItem -LiteralPath $inv -Filter *.profraw -File)
            if (!$raw.Count) { throw "No profile from $n/$inputName" }
            foreach ($f in $raw) { Require-File $f.FullName; $verified += $f.FullName }
        }
    } finally { $env:LLVM_PROFILE_FILE = $old }
    Run llvm-profdata (@('merge','-o',"$dir\counts.profdata") + $verified)
    Run llvm-profdata @('show',"$dir\counts.profdata")
    Build-One use $n
}
# Mandatory untimed correctness gate, independent of optional native startup.
foreach ($arm in 'base','use') {
    $dir = "$root\renders\$arm"
    New-Item $dir -ItemType Directory | Out-Null
    foreach ($page in $pages) { Render-Page "$root\$arm\gallery\gallery.exe" $page "$dir\$page.png" }
}
foreach ($page in $pages) {
    & "$env:SystemRoot\System32\fc.exe" /b "$root\renders\base\$page.png" "$root\renders\use\$page.png" > $null
    if ($LASTEXITCODE -ne 0) { throw "Gallery byte comparison failed: $page" }
}
```

For each target, the loop builds the `base` and `gen` arms, then runs the `gen`
build on its training input: the three gallery pages, or one second of the
target's bench case. Each input writes its raw profiles into a folder of its
own, and each of them must be a nonempty file. The loop merges them into
`counts.profdata`, prints its summary, and builds the `use` arm with it.
The last two loops render the three pages with the `base` and the `use`
gallery and compare the images byte for byte, since a profile must never
change what is drawn.

## Evaluation and decision

Model the pairing on private ops `session/files/qr3/ab.ps1`, not its old
binaries or its timeout fallback. Round zero is warmup. Keep the reservation
throughout; fail closed if any of three consecutive samples is at least 30%.
`Assert-Quiet` reads the processor counter
(`\Processor(_Total)\% Processor Time`) three times, a second apart, and
throws when a sample is missing or invalid, or at 30% or more.

```powershell
function Assert-Quiet {
    $counter = Get-Counter '\Processor(_Total)\% Processor Time' -SampleInterval 1 -MaxSamples 3
    $samples = @($counter | ForEach-Object { $_.CounterSamples[0] })
    if ($samples.Count -ne 3 -or @($samples | Where-Object {
        $_.Status -notin 0,1 -or !($_.CookedValue -ge 0 -and $_.CookedValue -lt 30)
    }).Count) { throw 'No quiet slot: discard this pair' }
}
foreach ($n in $cases.Keys | Where-Object { $_ -ne 'gallery' }) {
    foreach ($round in 0..10) {
        $arms = if ($round % 2) { 'use','base' } else { 'base','use' }
        foreach ($arm in $arms) {
            Assert-Quiet
            $out = "$root\$n-$arm-$round.jsonl"
            if (Test-Path $out) { throw "Output already exists: $out" }
            Run "$root\$arm\$n\$n.exe" @('--filter',$cases[$n],'--seconds','1','--json',$out)
        }
    }
}
```

The loop runs each bench target for 11 rounds, round 0 being the warmup, and
swaps the order of the two arms every round so that neither always runs first.
Each run checks that the machine is quiet, then writes its results to a file
of its own and refuses to write over one that is already there.

If contention appears during a pair, discard and repeat the entire pair with new
output names. Never time the instrumented binary. Require successful semantic
checks and the expected case names on both sides. Compare each gallery PNG
byte-for-byte across base and use at identical settings before drawing conclusions.

Only with a separate private desktop, set `$launcher` to the absolute path of
the same trusted release launch.exe for both arms. Otherwise skip this entire
block and leave startup unmeasured. Log both raw records privately; publish
only complete pairs. Stop on any rejection; retry the entire series in a new
output directory rather than filling gaps from an earlier attempt.

`Read-ContentMs` takes the launcher's one line of output, splits it at its
tabs (`[char]9`), finds the one `content=` field and reads the number after it
with `TryParse`. It throws when there is not exactly one line or one `content=`
field, when the app exited early, or when the number is not a finite time
(`IsNaN`, `IsInfinity`) or is below zero.

```powershell
function Read-ContentMs([string[]]$record) {
    if ($record.Count -ne 1) { throw 'Missing or ambiguous launcher output' }
    $fields = $record[0].Split([char]9)
    $content = @($fields -clike 'content=*')
    if ($fields -clike 'exited=*' -or $content.Count -ne 1) { throw 'Early exit or missing/ambiguous content' }
    $ms = [double]0
    if (![double]::TryParse($content[0].Substring(8),[Globalization.NumberStyles]::Float,
            [Globalization.CultureInfo]::InvariantCulture,[ref]$ms) -or
        [double]::IsNaN($ms) -or [double]::IsInfinity($ms) -or $ms -lt 0) {
        throw 'No finite first-content sample'
    }
    return $ms
}
$startup = "$root\startup"
New-Item $startup -ItemType Directory | Out-Null
$pairs = foreach ($round in 0..10) {
    $pair = [ordered]@{round=$round}
    $arms = if ($round % 2) { 'use','base' } else { 'base','use' }
    foreach ($arm in $arms) {
        Assert-Quiet
        $raw = @(& $launcher "$root\$arm\gallery\gallery.exe" --observe 2500 --idle 2000 --show 1)
        $rc = $LASTEXITCODE
        $raw | Set-Content -LiteralPath "$startup\$round-$arm.txt"
        if ($rc -ne 0) { throw "Discard startup pair $round (launcher exit $rc)" }
        $pair[$arm] = Read-ContentMs $raw
    }
    if ($round -gt 0) { [pscustomobject]$pair }
}
$pairs | Export-Csv -NoTypeInformation -NoClobber -LiteralPath "$startup\accepted.csv"
```

The loop launches the `base` and the `use` gallery once each per round, for 11
rounds in alternating order, and checks that the machine is quiet before each
launch. The launcher watches the screen for 2500 milliseconds (`--observe`),
then watches the idle app for 2000 more (`--idle`), and `--show 1` opens the
window the way a normal launch does. The raw output of every launch is kept.
The loop writes the pairs of rounds 1 to 10 to `accepted.csv` and never writes
over an existing one (`-NoClobber`). It stops at the first failed launch
instead of keeping a partial series.

Report first content startup, not first frame or screenshot duration. If the
driver, a complete series or a private session is unavailable leave startup
unmeasured. Native navigation, Files and the
broader training distribution remain separate gates, not inferred results.

Report median and min/max across rounds (and paired percent changes) for CPU
raster, hover, both text cases and startup; PE byte length for base/use,
source SHA, profile hashes, compile/link, training and merge time, run counts,
toolchain, host and power. Preserve raw JSON and command logs privately, not
in git. No adoption or release-default change without a user decision.
