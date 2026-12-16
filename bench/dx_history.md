# DX history

One row per DX review (#194), so ease of use is tracked over time like performance. Method and probe list: the "DX review N" issue linked in each row.

- Tasks: cold-start tasks written from public headers and gallery examples only (settings dialog, 10k-row file list, hover card, theme change, plus one task per area added since the previous review).
- App LOC: non-blank, non-comment lines of the app part (before `main`), summed over the tasks; the growth check is separate.
- Compile errors: errors hit while writing the tasks; good = says what, where and how to fix; ok = what and where; poor = wrong place or misleading.
- Lookups: header or gallery reads needed to finish the tasks. Minutes: agent wall-clock for all tasks. Values marked ~ are estimates.
- Probes: misuse probes caught at compile / debug run (assert, log or sanitizer) / test / silent; n/a = cannot be written with the API.

| Review | Date | Commit | Tasks | App LOC | Compile errors (good/ok/poor) | Lookups | Minutes | Growth (3 features) | Probes compile/debug/test/silent (n/a) | Findings |
|---|---|---|---|---|---|---|---|---|---|---|
| [1](https://github.com/megashrieks/inkwell/issues/222) | 2026-12-07 | c789702, re-run 15602c7 | 5 | 269 | 9 (0/6/3) | ~33 | ~17 | +16 LOC (+21%), 1 error | 3/4/1/6 (1) | 13 issues + 1 comment |
| 2 | 2026-12-10 | 02c720ae | 5 | 184 | 5 (1/4/0) | ~37 | ~49 | +25 LOC (+56%), 0 errors, 1 silent | 3/6/2/2 (1), 1 now safe | 1 comment, no new issues |

## Review 2 (2026-12-10, 02c720ae)

True cold start: app code was written only from `llms.txt`, `llms-full.txt` and `docs/` (no `src/`, `apps/`, `tests/`); compiler and runtime diagnostics were allowed. Same 5 tasks and 15 probes as review 1. Apps, probes and the attempt log are in `bench/dx/round-2/` (`log.md` has the timestamps). Each app is a headless `ui/testing.h` test built with `build.bat debug <file>` (ASan + UBSan). Note: a cut-off earlier attempt had left a `settings.cpp` that was glanced at before being deleted; task 1 was then rewritten from the docs.

Builds were the main time cost: the first library compile took 1m47s, a no-op rebuild 11.6 s (mostly vcvars), app rebuilds up to ~1m48 wall time. A failed build leaves the stale `consumer.exe` in place.

### Tasks

| Task | Result | App LOC | Compile errors (good/ok/poor) | Attempts to green | Lookups | Where the docs misled or were missing |
|---|---|---|---|---|---|---|
| T1 settings dialog | green | 45 | 1 (0/1/0) | 3 | ~13 | `select.md:59` `Fn<void(Str)> on_value_change;` has no lifetime note; storing the `Str` in state gave ASan use-after-poison in `Ui::str` (select.h:293) on the next render |
| T2 10k file list | green | 44 | 2 (0/2/0) | 5 (2 debug-print builds) | ~7 | `gallery.md:275` "Bump `version` when the data change": bumping it with a filter that drops deleted rows did not refilter while the query was empty (silent); no doc says when `filter` runs. `ContextMenuItem` direct call failed with an arity error that does not mention `ui.c`. Resize handle has no accessible name |
| T3 hover card | green | 41 | 2 (1/1/0) | 2 | ~4 | No doc lists the animation classes; `transition-opacity duration-150 data-[state=closed]:opacity-0` was a guess that worked |
| T4 theme + accent | green | 21 | 0 | 2 | ~5 | `->var("primary", ...)` silently ignored; `tree.md:536` example `self.var("notes", "Notes")` has no dashes and `docs/theme.md` never says how to set an accent. Fix: `var("--primary", ...)` |
| T5 router | green | 33 | 0 | 1 | ~1 | none |
| Growth (T1 + tabs, bio counter, density radio) | green | +25 (70) | 0 | 3 (1 debug dump) | ~4 | `RadioGroupItem(ui, {...})` compiles but is not connected to the group: clicking it did nothing, only log was `ui: StateHandle::update on an unmounted component (ignored; later ones are not logged)` with no component named. `radio_group.md:30` uses `ui.c(RadioGroupItem, ...)`, but no doc says when a direct call is wrong |

Compile errors seen:

- `no member named 'data' in 'iw::Str'` (ok): use `.ptr`.
- `no matching function for call to 'ContextMenuItem' ... requires 2 arguments, but 3 were provided` (ok): needs `ui.c(ContextMenuItem, MenuItemProps{...}, "Delete")`.
- `use of undeclared identifier 'snprintf'` (ok).
- `no viable conversion from 'const char *' to 'Str'` for `cond ? "open" : "closed"` (ok): wrap as `Str("open")`.
- Fn static_assert `capture bytes must be stable for memo equality; reorder captures, use a state handle, or capture a struct with explicit zero-initialized padding` for `[handle, bool]` (good; "reorder" cannot help this pair).

### Probes

| # | Probe | Review 1 | Review 2 | Names component / fix |
|---|---|---|---|---|
| 1 | class typo `text-forground` | debug log, hidden by Screen | test (Screen error at teardown: `unknown classes: text-forground in component #1 (props NoProps) > div`) | props type only / no suggestion |
| 2 | missing key on stateful rows | silent | debug log: component #, props type, hook lines, `add ->key(id)` | yes / yes |
| 3 | owning `String` captured by value | compile, good | compile, ok: `call to implicitly-deleted copy constructor of 'String'` only | no / no (regression; `gallery.md:114` still quotes the old message) |
| 4 | `[&]` capture of a render local | silent | debug run: ASan stack-use-after-return at the user lambda | line / no fix hint |
| 5 | `String` local passed to `ui.text` | debug run (ASan) | debug run (ASan heap-use-after-free in `copy_bytes`) | no / no |
| 6 | set state during render | debug log, repeated | debug log once: component, hook site, "set state in an event handler or effect" | yes / yes |
| 7 | hooks in a loop | silent | debug log: "changed hook order or count at index 3; first hook at probes.cpp:54; keep hooks in a consistent order" (state still moves) | site / yes |
| 8 | set state from another thread | silent | debug panic: "StateHandle::set called off the UI thread; use platform::post ..." | no component / yes |
| 9 | unbalanced begin/end | n/a | n/a | |
| 10 | value without change handler | silent | silent: Input `.value` without `.controlled` edits freely; Checkbox `.checked = true` without `on_change` stays checked | no / no |
| 11 | layout feedback loop | test | test: "act: frames keep scheduling frames: component #1 (props NoProps), layout effect hook 2 at probes.cpp:84" | site / partial |
| 12 | owning `String` in props | compile, good | compile, good | |
| 13 | `Label(ui, "Email")` | silent | silent; `gallery.md:12` still teaches positional `Label(ui, "airplane-mode", "Airplane Mode")` | no / no |
| 14 | NativeSelect options from a stack array | debug run (UBSan, by luck) | safe: option chosen after render, no report | |
| 15 | node kept in a ref | compile, good | compile, good | |

Extras: `Node* Shell(Ui&)` in an app now compiles (#223); the `select.md` function-local `constexpr` options example works; `use_layout_effect` with no deps behaves as mount-only (deps semantics not documented); only `Unit::Percent` is documented for sizes.

### Diff vs review 1

- App LOC 269 to 184 (-32%); compile errors 9 (0/6/3) to 5 (1/4/0), no poor errors; minutes ~17 to ~49 (cold docs-only start plus slow builds).
- Probes silent 6 to 2 and debug 4 to 6: missing key (#227), hooks in a loop, wrong thread (#228) and `[&]` capture (#224) are now caught; Screen fails on unknown classes (#229); NativeSelect stack options are safe (#236); `use_theme` exists (#235).
- Still open: value without handler (#218), positional `Label` (#232), `ui.c` versus direct call (#231). New: owning-capture message regressed to a bare copy-constructor error.
- Growth: +16 (+21%, 1 error) to +25 (+56%, 0 compile errors, 1 silent wrong behavior from a direct `RadioGroupItem` call).
