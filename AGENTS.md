# Working on inkwell

Use [CONTRIBUTING.md](CONTRIBUTING.md) for toolchains, exact commands and the issue lifecycle. Use [the review checklist](docs/dev/reviewing.md) for reviews.

## Before editing

- Read the entire assigned issue, its comments, parent decisions and dependencies. Read the affected public headers, callers and tests. Use the [developer index](docs/internals/llms.txt) to find implementation examples and the [decision records](docs/decisions); follow each record's public sources for the scope of its approval. Update public API documentation on the same branch as the API.
- Work only in the assigned issue worktree and branch at the assigned SHA. Never stash across worktrees (they share the stash), rebase frozen refs, edit the main checkout or merge on behalf of the coordinator. Commit checkpoints instead.
- Ask on the issue before extending public API beyond approved conventions. Coordinate shared-core changes with its owners; don't introduce a second mechanism.

## While implementing

- Prioritize performance and memory, then zero-cost abstractions **and developer experience**, zero dependencies, correctness on Windows/Linux/macOS, original work and neutral naming. No third-party product names or em dashes in code, commits, issues or artifacts.
- Make the shortest call correct and fast: a missing list key should fail to compile, not silently remount every row. Put DX machinery at compile time, in debug-only checks or in code measured free in release (#158/#159).
- Diagnose at compile time before debug assert, test or runtime. Give what, where and fix: `unknown class "felx" in "felx gap-2" (button_demo.h:41), did you mean "flex"?`
- Use `value` / `on_value_change`, `open` / `on_open_change`, `disabled` and designated options with defaults, not boolean traps. Compose local primitives: extraction should be cut and paste, not hidden global registration. Explain causes in debug tools, e.g. `Row#42 rerendered: prop "label" changed`.
- Never retain pointers past a call unless their types say so. Ship every public API with a header example, gallery or test use, a misuse test showing the diagnostic, and cost against hand-written code. When its header has notes in `docs/api-notes/`, add the API's note in the same commit: both reference generators fail without it. `build.bat docs noimages` also checks the rules that only docsite applies, listed in `docs/dev/api-reference.md`, such as `alt=` on each example with a picture: the default build runs only the Python generator (build.bat:293), while CI and the lander run `build.bat docs noimages`. See recurring DX review #194.
- **No backward compatibility anywhere until 2.0.** Update all callers, fixtures and tests for renamed APIs, utility classes, custom properties, slots, files, components, formats and output fields. Rename `--ui-anchored-trigger-width` in every class string. Never add an alias table, deprecation shim or old-format migration.
- Use native C++20, arenas and our containers. No STL, exceptions, RTTI, new dependencies or borrowed implementations. Use virtual dispatch only at subsystem boundaries and compile-time class literals. Keep app/editor code separate, consume public APIs and commit library changes separately.

## Verify and hand off

- Use the [build and verification commands](CONTRIBUTING.md#build-and-verify-from-the-repository-root). Start with a focused debug and release test; prove regressions fail on the base. Exercise real behavior with private headless controls, a private clipboard and deterministic work/allocation counters. Fuzz new parsers. Never drive a shared desktop or assert unmeasured speedups.
- For A/B comparisons, control workload, build, machine and power source. Leave reference timing, final suites and merges to the coordinator. List Linux/X11 and macOS checks separately, including what was not run and how to verify it.
- Push only the isolated tip. Post evidence on the **task issue**: minimal repro; headless before/after for visual bugs, representative states for features, recording/frame strip for animation, results table and commands for benchmarks. Use test evidence for non-observable changes. Never commit artifacts.
- Report: `base..tip + branch | change and example | commands and counts | counters or A/B table | artifact links | Linux / macOS impact | not verified`. For routed hand-offs use the assigned issue tag and `needs-orchestrator`; stop at hand-off. Do not mark the issue Done.
