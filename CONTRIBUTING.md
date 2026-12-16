# Contributing to inkwell

Start with the issue: read its body, comments, dependencies and linked decisions before choosing an implementation. The issue is also where the next contributor should be able to reproduce your result.

## What we optimize for, in order

1. **Performance and memory.** Specify the work an operation should do. For example, changing one row should not rebuild the list. Aim for no steady-state heap allocations and no frames or CPU work while idle. Count work, not just elapsed time.
2. **Zero-cost abstractions and developer experience.** An abstraction must cost no more than writing against the layer below ([#158](https://github.com/megashrieks/inkwell/issues/158)). Make library code easy to use without trading performance for convenience. Put DX machinery at compile time, in debug-only checks, or show that it is free in release with the [#159 tax suite](https://github.com/megashrieks/inkwell/issues/159).
3. **Zero dependencies.** Use the project's own primitives and native platform APIs. Don't vendor an implementation or add a package.
4. **Correctness on all three desktops.** Windows, Linux (X11) and macOS are targets. An untested platform is a verification gap, not a pass.
5. **Original work only.** Describe required behavior and implement it here; don't copy code, designs or assets from a reference.
6. **No third-party product names.** Describe behavior, not the product being compared. Use “utility classes” or “the reference” in identifiers, docs, screenshots, commits and issue comments. Platform APIs, specifications and toolchain names are fine. Don't use em dashes.

**No backward compatibility anywhere before 2.0.** APIs, utility classes, custom properties, data-slot values, file and component names, serialized formats and tool output fields can all change. Renaming `--ui-anchored-trigger-width` means updating every class string that uses it, not keeping the old spelling as an alias. Update callers, fixtures and tests together; do not write alias tables, deprecation shims or migrations for old shapes.

## Designing a library call

Write the call site first. For the recurring DX review, see [#194](https://github.com/megashrieks/inkwell/issues/194).

- Make the shortest code correct and fast. A missing list key should be a compile error, not a silent O(n) remount.
- Diagnose misuse as early as possible: compile time, then debug assert, then test, then runtime. Say what, where and how to fix it: `unknown class "felx" in "felx gap-2" (button_demo.h:41), did you mean "flex"?`
- Use one name per concept: `value` / `on_value_change`, `open` / `on_open_change`, `disabled`. Prefer designated-initializer options with good defaults to positional booleans.
- Keep complexity local: small primitives should compose, and extracting a component should be cut and paste, without hidden global registration. Debug tools should explain causes: `Row#42 rerendered: prop "label" changed`.
- Never retain a pointer past a call unless its type says so. Copy into the appropriate arena or accept ownership explicitly.
- Obtain sign-off through the coordinator before changing public API. Update its documentation on the same branch. Ship a header example, a gallery or test use, a misuse test showing the diagnostic, and a cost comparison with the hand-written equivalent.

Use native C++20: no STL, exceptions or RTTI. Prefer arenas with an explicit lifetime and our containers (`Array`, `String`, `Str`, `Slice`, `HashMap`). Use virtual dispatch only at subsystem boundaries. Unity builds share a translation unit: give file-local helpers and macros specific names. Select between whole class literals rather than constructing them at runtime.

Keep application and editor code in their own areas (the files app under `apps/files`, editor under `src/editor` when present). They consume public library APIs. If an app needs a library change, commit the library change separately; don't move app policy into the library.

## Build and verify from the repository root

| Host | Setup |
| --- | --- |
| Windows x64 | Install VS 2022 C++ Build Tools, MSVC x64 CRT, Windows SDK and clang-cl (project setup: 23.1.7). The batch file finds the tools, skipping any clang-cl older than 23 (such as the one Visual Studio's C++ Clang tools put on PATH), or accepts `IW_LLVM` pointing to the LLVM **bin** directory. Use PowerShell for the tools below. |
| Linux | Use clang++ 23 or newer (the sources need `__builtin_clear_padding`) with `#embed` and sanitizer runtimes. On Ubuntu 24.04, add the LLVM apt repository (`deb http://apt.llvm.org/noble/ llvm-toolchain-noble-23 main`), then `sudo apt install clang-23 lld-23 libclang-rt-23-dev libx11-dev libxkbcommon-dev libegl-dev libgl-dev fonts-dejavu-core xvfb libgl1-mesa-dri`. The script finds `clang++-23`, skipping any clang++ older than 23, or accepts `CXX` or `IW_LLVM` pointing to the LLVM **bin** directory. X11 loads libXi at runtime for pen (XI 2.0) and touchscreen (XI 2.2) input. Without it, the core mouse path remains available. |
| macOS | Install the native SDK; select an Xcode toolchain providing `xcrun -sdk macosx metal` and `metallib`. Compile with an upstream clang++ 23 or newer, not Apple clang, which lacks `__builtin_clear_padding`: for example, unpack the `LLVM-23.1.5-macOS-ARM64` release archive (23.1.7 has no macOS build), then set `CXX` to its `bin/clang++` and `SDKROOT=$(xcrun --show-sdk-path)`. The build compiles the shaders and links the system frameworks. |

Full debug and release builds also require Python 3.9+ (`python` on Windows,
`python3` elsewhere) for the [consumer reference check](docs/dev/api-reference.md).
Tests-only builds skip this check.

| Intent | Windows | Linux / macOS |
| --- | --- | --- |
| Iterate on named tests | `build.bat tests ui_anim_accordion -v` | `./build.sh tests ui_anim_accordion -v` |
| Check the same path optimized | `build.bat release tests ui_anim_accordion` | `./build.sh release tests ui_anim_accordion` |
| Full debug build and suite (asserts, ASan + UBSan) | `build.bat` | `./build.sh` |
| Full optimized build and suite | `build.bat release` | `./build.sh release` |
| Build release benchmark executables | `build.bat bench` | `./build.sh bench` |
| Build fuzz targets | `build.bat fuzz` | `./build.sh fuzz` on Linux |

Filters match test-name substrings; without filters the tests target runs all tests. In PowerShell, invoke batch commands as `& $env:ComSpec /c "call build.bat tests ui_anim_accordion -v"` and check `$LASTEXITCODE`. On x64 Windows and x86-64 Linux, release and bench require an x86-64-v2 CPU. See the [CI recipe](.github/workflows/ci.yml) for platform setup, not as evidence that your branch passed.

For a bug, demonstrate failure on the base and success on the tip using the same input and production path. Use the private screen and clipboard in [testing.h](src/ui/testing.h); use deterministic counters and fixtures, not a shared desktop or personal files. New parsers need a fuzz target: for example, on Windows or Linux with PowerShell, `tools/fuzz.ps1 -Target font -Seconds 30` builds and exercises the font target. A failure saves the input under `build/fuzz/artifacts`; replay it with the matching fuzzer.

**Comparing A and B.** Build clean base and tip in separate worktrees. Keep compiler, release flags, input, backend, warmup, sample count, hardware and power source identical. Verify both sides produce the same expected output. After building bench on each side, run the same command in each tree, e.g. `tools/perf.ps1 -NoBuild -Filter tax -Runs 5`. For memory, compare the same release scenario on an authorized Windows measurement host with `tools\memmap.ps1 -Scenarios` (resident/private memory); sanitizer overhead is not a release footprint. Use allocation and frame counters for focused controls. Report both SHAs, machine, power source, runs, median, spread, units and exact commands. Non-reference timings are exploratory. Leave final timing and hardware checks to the coordinator.

For layout/paint allocation controls, run `tools\table-controls.ps1 -Root <checkout>` on both release builds, then add `-Table` on the candidate. It checks each selected test by name. Older runners include unselected tests in "skipped"; current runners report those separately as "filtered out".

After `build.bat bench`, run `build\release\bench\bench_formats.exe --filter _1k` for the
1,000-block codec matrix and `build\release\bench\bench_charts.exe` for the 1,000-point line and
50-bar charts. Add `--under-load` to label non-reference timings. Each case replays one operation
outside the timer: `heap_allocs` counts calling-thread heap allocations including reallocations;
`peak_heap_bytes` is the maximum sum of live requests made or resized during that operation.
Neither includes pre-existing inputs, VM arenas, native allocations or worker threads. Chart
mounts start on a fresh initialized CPU screen; hover moves between two warmed categories.
Quad counts sum the draw lists emitted through idle, not the number of source points or bars.

**Platform checklist for hand-off:**
- Linux: identify affected X11, input, clipboard, GL and shared paths. When assigned, run affected debug and release tests on an isolated X server (e.g. `xvfb-run -a ./build.sh tests ui_anim_accordion`); record display/backend and any behavior needing real hardware.
- macOS: identify affected Objective-C++ ownership, Cocoa input/window and Metal paths. When assigned on a Mac, build and run the affected tests in debug and release and check the changed behavior. State which native or hardware checks remain.
- For either platform, give a specific test and expected result if not run. The coordinator tracks deferred verification under [#26](https://github.com/megashrieks/inkwell/issues/26).

## From issue to merge

1. Confirm scope, owner, dependencies and base on the issue. Respect frozen refs. The board and issue status should agree: Backlog (triage), Ready (available), In progress (claimed), In review (handed off), Done (landed). Use the coordinator's status helper/route for synchronized updates. New sub-issues inherit the parent's priority; work in assigned priority order (P0 first). Don't reprioritize existing issues.
2. Create one branch and worktree per issue from the assigned commit: `git worktree add -b fix/issue-N ../inkwell-wt/issue-N <base-sha>`. Leave the main checkout alone. Never stash: all worktrees share the stash list. Commit checkpoints to your branch. Don't rebase or move the base unless coordinated.
3. Make scoped commits with a clear imperative subject; describe the observable change, not just “fix tests”. Keep regression tests with the fix. Run focused checks in your own worktree. Honor the assignment's verification boundary: final suites, reference measurements and merges belong to the coordinator.
4. Push only the issue branch. Post a hand-off on the issue with the exact base and tip, scope, commands and results, evidence, platform checklist and gaps. For routed work, use `[remote -> orchestrator] ready-for-review <sha>` and the `needs-orchestrator` label. Use the [review checklist](docs/dev/reviewing.md) for independent review and its report format; address findings on the same branch.
5. After review and final verification, the coordinator lands the reviewed tip, closes the issue, sets Done and routes platform follow-ups. A pushed branch is not a merge.

**Evidence belongs on the related issue**, not in git. Include a minimal bug repro (input, steps, observed vs expected); attach before and after images for visual fixes, representative states for features, and a recording or frame strip for animation. Use [headless gallery capture](apps/gallery/README.md#screenshots), for example `build\debug\gallery.exe --screenshot code-block after.png --mode dark` from your worktree. Keep captures and reports untracked. With a gh version supporting attachments, run `gh issue comment N --body-file report.md --attach ./before.png --attach ./after.png` from the artifact directory and check that the images render. Paste benchmark tables and reproduce commands inline. If nothing is visible (e.g. a concurrency fix), post the failing-first test evidence instead.
