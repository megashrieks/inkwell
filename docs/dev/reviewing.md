# Reviewing a change

This is the checklist for every code review of an inkwell branch, by a person or an agent. Implementers should read it too: anything listed here will be checked.

## Who reviews, and what

- **Reviewer:** a separate reviewer reviews, never the author or the session that wrote the code. Reviews are read-only: the reviewer reports, the implementer fixes.
- **Inputs:**
  - the issue with all its comments (decisions and earlier findings live there);
  - the branch range `base..sha`, where base is the merge base with main;
  - the author's hand-off comment.
- **Scope by round:**
  - Rounds 1 and 2: the whole range.
  - From round 3: only the earlier findings and the lines changed since the last review. Say so at the top of the report.
- **The same bug class three times:** if findings of one kind keep coming back at new sites (for example "a callback frees something the caller still uses"), stop reviewing site by site. Report that the branch needs one mechanism that makes the class impossible, and send it to the orchestrator.

## Severity

| Severity | Meaning | Blocks merge |
|---|---|---|
| HIGH | Crash, use after free, memory corruption, hang, data loss, a security or privacy leak (for example a password shown in plain text), wrong output in a normal flow, a build break on any platform, or a perf regression past a budget | yes |
| MEDIUM | Wrong behavior in a reachable edge case, a leak, avoidable cost in a hot path, a fix without a failing-first regression, or a public API that is inconsistent or easy to misuse | yes |
| LOW | Clarity, naming, comments, small cleanups | no: listed, author decides |

**CLEAN** means no HIGH or MEDIUM findings.

## Finding format

Each finding must let the author reproduce it without asking questions:

```
**MEDIUM: <one-line summary>** (`src/ui/components/slider.h:119`)
Problem: what goes wrong, in one or two sentences.
Example: concrete inputs and steps, observed vs expected.
  (200 px rail, min 0, max 10000000, step 1, value 5000001: pressing and
  releasing the thumb without moving emits 5000000; expected no change.)
Fix: the smallest change that removes the cause, not the symptom.
Test: the regression that must fail before the fix.
```

Copy the block and put your own severity, one-line summary (the part in angle brackets) and file and line in its first line. Keep the four labels, Problem, Example, Fix and Test, in this order, so the author finds each part in the same place in every finding. The example in it shows the detail to aim for: the rail width, the range, the step and the value, then what happened and what should have happened. Use real numbers like these, not "large values" or "some edge case". When you are not sure, say what you could not verify instead of guessing.

## Checklist

### 1. Correctness
- Walk the changed code with concrete values, including the boundaries:
  - empty, zero, one, max;
  - negative values, NaN and infinity;
  - float precision at large magnitudes (2^24 and 1e20 break naive `min + t * (max - min)`);
  - integer wrap (generation counters, ids).
- Text: multi-byte UTF-8, grapheme clusters, RTL, empty strings, very long lines.
- Layout and paint: DPI scales such as 1.5, transforms (rotation, shear, non-uniform scale), dark mode, clipping, zero-size boxes.
- Controlled vs uncontrolled props, and a controlled rerender in the middle of a gesture.

### 2. Lifetime and reentrancy (the most common HIGH)
Every call into user code can do anything: close the window, unmount the component, free its state, start a nested dispatch or pump platform messages. User code means:
- event handlers;
- callback props;
- effects;
- render;
- lazy initializers;
- timers;
- platform upcalls.

For each such call in the change:
- **Pointers across the call:** no raw pointer or reference may cross it if the callee can move or free what it points to. For example, a hook slot pointer kept across a lazy initializer that registers more hooks (the hook array grows and the old storage is freed); keep the index and look it up again.
- **After the call returns:**
  - check that the window, element or component is still alive before using it;
  - check that the operation is still current: a nested release can end the press the outer handler is about to restore.
- **Arguments passed to callbacks** must stay valid for the whole call. For example, a `Str` that points into the component's own state dies when the callback unmounts that component.
- **Notify only consistent state:** do not notify observers while state is half updated (for example the edit changed but the layout projection did not yet).
- **Platform code:** keep the original window record in a local variable, and stop after any upcall that marked it dead.

### 3. Input and events
- Pointer capture, cancel and capture loss.
- Focus changes during a press.
- IME:
  - which field owns a composition;
  - what happens when focus moves in the middle of a composition;
  - whether password fields stay masked.
- Keyboard repeat and modifier keys.
- Events on a hand-built DOM (no component owner) take the same paths as component events.

### 4. Tests
- **Regressions:** every fix has a regression that fails without it. Check by reasoning or by reverting the fix locally.
- **Production path:** tests drive the real dispatch, render and platform paths, not internals called directly.
- **Determinism:**
  - count work instead of asserting wall-clock bounds;
  - no dependence on machine load;
  - use temp folders and the testing screen's private clipboard; never touch the user's real files or clipboard.
- **New parsers** get a fuzz target in `fuzz/`.

### 5. Performance and zero-cost
- **Hot paths:**
  - state the cost against hand-written code: a plain `Fn` call is one indirect call;
  - class strings stay compile-time literals;
  - a static subtree does no work on rerender.
- **Steady state:** zero heap allocations; no work per frame that is proportional to unrelated content (an edit must not rebuild 10,000 rows).
- **Idle:**
  - zero frames and zero CPU;
  - no polling timers (a 1 s poll that wakes an idle app is a HIGH);
  - no animation that keeps rendering while invisible.
- **Memory:** struct sizes on hot types, static data committed at launch, arenas reset.
- **Budgets the build enforces:** shader temps (`tools/check_quad_temps.bat`: ps_effects 11, ps_main 14). Never raise a budget to make a change fit.
- **Perf claims:**
  - need a table (median, spread, runs, machine, power source, commit of each side) and the command to reproduce;
  - numbers from a machine other than the reference machine are not final.

### 6. Numerics and GPU
- **Rounding mode:** CPU raster requires round-to-nearest.
- **FMA:** code must not depend on FMA contraction (an FMA flip changed a border owner once).
- **Parity:** CPU raster, D3D11, OpenGL and Metal must match. `quad_math.h` is shared, so parity tests cannot catch a logic error in it. Check its formulas against expected coverage values for a concrete pixel.
- **Precision near decision boundaries:** anti-alias transitions instead of hard switches.

### 7. Platforms
- Windows, Linux (X11) and macOS (`.mm`) code that the reviewer cannot compile must be read line by line: syntax, ownership, Objective-C object lifetimes, and the dead-window checks after upcalls.
- If the change touches Linux or macOS behavior, the hand-off must say so. It then needs a #26 sub-issue at merge.

### 8. API and developer experience
- **Sign-off:** any public API change (new props, renamed types, changed semantics) needs user sign-off through the orchestrator. Flag it; do not approve it yourself.
- **No backward compatibility before 2.0:** no shims, aliases or deprecated paths.
- **Developer experience:**
  - the easy way is the correct way;
  - misuse is caught early, by a compile error or a debug assert with a hint;
  - names are easy to remember;
  - complexity grows linearly.
  - None of this may cost runtime performance.

### 9. Repository rules
- **Code:** no STL, no exceptions, no RTTI, no third-party code.
- **Unity builds:** no generic file-private names or macros.
- **Text:** no third-party product names (the build's name guard must pass) and no em dashes in code, comments, commits or docs.
- **Artifacts on the issue:**
  - screenshots (before and after for visual bugs);
  - frame strips for animation;
  - bench tables for perf.

## What the build already enforces

`build.bat` / `build.sh` compile with warnings as errors, run the name guard (`tools/check_names.cpp`), the docs site's theme table check (`tools/theme_table.cpp --check tools/docsite/themes.js`: the file must be what the library's table writes, or the build fails at the first differing line), the shader temps budget (Windows, where the HLSL is compiled) and the whole test suite. A review does not need to repeat these, but the hand-off must show both debug (ASan + UBSan) and release passing.

Formatting is opt-in and does not gate builds or tests. All five tracked samples
currently have formatting differences, so the default check reports all five and
exits 1. Leave them unchanged until the one-shot reformat at a quiet merge point (#288).
Run `tools\format.ps1 -Check` or `./build.sh format-check` for the five paths in
`tools/format-sample.txt`. To check just one file, append its repo-relative path,
for example `./build.sh format-check src/ui/tree.cpp`. Both commands report files
with drift and exit nonzero; neither writes fixes. Set `IW_LLVM` to the bin
directory containing clang-format 23.1.7 if it is not found automatically.

Not automated yet, so check them by hand when relevant:
- binary size;
- memory and perf budgets;
- fuzz runs.

## Report

A report starts with two lines. The first names the issue, the commit you reviewed, its range, the round and whether you covered the whole range or only the changed lines. The second is the verdict: CLEAN, or FINDINGS with the count at each severity, such as FINDINGS (0 high, 2 medium, 1 low).

```
Review of #N at <sha> (range <base>..<sha>, round K, scope: full | changed lines)
CLEAN | FINDINGS (H high, M medium, L low)

<findings in the format above, HIGH first>

Checked and fine: <one line per checklist area you covered with nothing to report>
Not verified: <what you could not check, e.g. macOS compile, timing on a loaded machine>
```

The findings follow, in the format above, the HIGH ones first. "Checked and fine" has one line for each area of the checklist you went through and found nothing in, such as "3. Input and events: capture loss and focus changes during a press". Do not report "looks good" without these lines: they show what was covered. "Not verified" names what you could not check, so that nobody takes it as checked.
