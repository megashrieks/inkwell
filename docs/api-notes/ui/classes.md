Compile-time checked utility class strings (`Classes`), cache diagnostics (`classes_unknown`, `ClassStats`, `classes_stats`), and CSS value parsers (`css_parse_*`).

Utility class strings passed to element builders such as `div` compile once into cached rule sets sorted in CSS cascade order, resolving conflicting utilities within each variant chain and merging across variant chains with importance and specificity. Put `"typeset"` on a container to style semantic descendants at low priority while letting child utilities override it. Use `scroll-fade` (and axis/edge variants) on scrollports to paint edge fade cues blending into the nearest solid background, and `scrollbar-*` utilities (with `scrollbar-hover:` and `scrollbar-active:` variants) to style scrollbars. All functions in `ui/classes.h` are UI-thread only.

Public signatures share `u32`, `f32`, `usize` (`base/core.h`), `Str` (`base/str.h`), `Easing` (`ui/style.h`), and the internal compiled types `ClassSet`, `ColorVal`, and `Expr` declared in `ui/classes.h`.

## Classes

Non-owning class string parameter accepted by element builders (`div`, `el`, etc.), `Element::classes`, and the class compiler. Occupies the same size as `Str`.

- **Compile-time checked literals**: constructing `Classes` from a string literal invokes the `consteval` constructor, which validates utility names/roots and variant names at compile time (reporting unknown utilities or variants with close-match suggestions; invalid values attached to valid functional roots are diagnosed at runtime) and embeds a precomputed 32-bit hash so cached compilation skips runtime hashing and comparison after first sight. Declare reusable constants as `constexpr Classes`.
- **Runtime strings**: constructing `Classes` from `Str` stores the view without compile-time validation (borrowing the `Str` buffer for its lifetime); utilities are compiled and validated when used, and unknown runtime classes are logged in debug builds.
- **Accessors**: `str()` and implicit `operator Str()` return the underlying view, `len()` and `empty()` inspect its byte length, and `operator[](usize i)` reads byte `i` without bounds checking.

## type_Classes.inc

Declares a compile-time validated constant `constexpr Classes kRow = "flex items-center gap-2"` alongside a runtime `Classes` built from `Str dynamic_classes`, then adds their byte lengths with `len()`. Literal construction catches typos during compilation while `Str` handles dynamic combinations.

## classes_unknown

Re-validates every whitespace-separated token in a compiled `ClassSet` (`set` must be non-null) using temporary scratch memory and copies up to `max` unrecognized token views into `out`, returning the total number of unknown tokens found (which may exceed `max`; pass `out = nullptr` and `max = 0` to count). Returned `Str` views borrow directly from `set` and remain valid while `set` is alive. Recognizes `typeset` and marker tokens (`group`, `peer`, `group/...`, `peer/...`, and `dark`) as known; tokens with more than 24 `:`-separated variants are counted as unknown.

## classes_unknown.inc

Queries `classes_unknown(set, out, 1)` to capture the first unrecognized class token from a compiled `ClassSet` into `out[0]` and return the total number of unknown tokens in `set` for diagnostics or tests.

## ClassStats

Process-wide totals across currently live compiled class sets, returned by `classes_stats()`.

- `strings`: count of distinct class strings currently cached and live.
- `rules` and `decls`: total compiled rules and style declarations across all live sets.
- `bytes`: total heap memory held by live compiled sets.
- `unknown`: total unrecognized class tokens across live sets.
- `ignored`: accepted utility tokens that compile without affecting `Style` (such as `will-change`, `contain`, `appearance`, or unsupported filter/mask properties).
- `unsupported`: class tokens whose variant chain contains a selector that never matches.
- `freed`: cumulative count of cached sets reclaimed by memory sweeps.

## type_ClassStats.inc

Reads `value.strings` from a `const ClassStats&` snapshot to check how many distinct class strings are currently cached in memory. Inspect `value.unknown`, `value.bytes`, and `value.freed` alongside `strings` when profiling cache growth or sweeps.

## classes_stats

Returns a copy of the process-wide `ClassStats` counters across all live compiled class sets in O(1) time. Must be called on the UI thread; use it in performance overlays, memory audits, or tests verifying zero unknown classes.

## classes_stats.inc

Calls `classes_stats()` with no arguments to capture a live `ClassStats` snapshot of cached class string count, compiled rule and declaration totals, cache memory bytes, unknown/ignored/unsupported counts, and swept sets.

## css_parse_color

Parses a CSS color value from `css` into `*out` (`out` must be non-null) and returns `true` on success, or `false` without modifying `*out` on empty or invalid input.

- **Keywords and custom properties**: accepts `currentColor` (case-insensitive), `inherit`, and `var(--name[, fallback])` (interning the custom property name and recursively parsing any optional fallback color into internal class storage).
- **Color mixing**: accepts `color-mix(in <space>, <c1> [<p1>%], <c2> [<p2>%])` using Oklab by default (or sRGB when `srgb` appears in the color space); when `<c2>` is `transparent`, the mix folds directly into an alpha scale factor, while other combinations store both operands in internal class storage.
- **Fixed colors**: accepts any color handled by `parse_color` (`#rgb`, `#rgba`, `#rrggbb`, `#rrggbbaa`, `transparent`, CSS named colors, and `rgb()`, `rgba()`, `hsl()`, `hsla()`, `oklch()`, and `oklab()`), retaining exact unclipped Oklab coordinates for out-of-gamut `oklch()`/`oklab()` colors used in gradients.

## css_parse_color.inc

Parses `"oklch(0.62 0.21 255)"` into `*out` via `css_parse_color`. The parser accepts perceptual `oklch()` and `oklab()` colors, hex and named colors, `currentColor`, `var(--name, fallback)`, and `color-mix(...)`, returning `true` when `*out` is populated.

## css_parse_length

Parses a CSS length, plain number, or arithmetic expression from `css`, returning a pointer to an immutable `Expr` tree in internal class storage (process-lifetime by default), or `nullptr` on invalid syntax, trailing tokens, unknown units, or nesting depth exceeding 16.

- **Units**: supports `px`, `rem` (`16 px`), `em`, `%`, viewport width/height units (`vw`/`svw`/`lvw`/`dvw`/`vi`/`svi`/`lvi`/`dvi` and `vh`/`svh`/`lvh`/`dvh`/`vb`/`svb`/`lvb`/`dvb`), `ch`/`ex` (`0.5 em`), `lh` (`1.5 em`), `pt` (`4/3 px`), unitless `0`, and plain numbers. Does not parse sizing keywords such as `auto` or `min-content`.
- **Expressions**: supports `+`, `-`, `*`, `/`, unary `+`/`-`, parentheses, `calc(...)`, `min(...)`, `max(...)`, `clamp(lo, v, hi)`, `--spacing(...)` (multiplying by `4 px`), and `var(--name[, fallback])`, folding constant subexpressions during parsing.

## css_parse_length.inc

Calls `css_parse_length("calc(100% - 24px)")` to parse a mixed-unit CSS `calc()` expression into an `Expr`. The parser folds the subtraction at parse time into a single constant linear-length node carrying both percentage and pixel terms that resolve once layout knows the containing size.

## css_parse_time

Trims leading and trailing whitespace from `css` and parses a CSS `<time>` value in `ms` or `s` (multiplying `s` by `1000`), writing milliseconds into `*ms` (`ms` must be non-null) and returning `true`. Returns `false` without modifying `*ms` for unitless numbers (including bare `0`), unknown units, or trailing characters.

## css_parse_time.inc

Parses `"150ms"` into `*ms` using `css_parse_time`, storing `150.0f` milliseconds and returning `true`. Passing `"0.2s"` stores `200.0f`, whereas a unitless string such as `"150"` is rejected with `false`.

## css_parse_easing

Trims whitespace from `css` and parses a CSS timing function into `*out` (`out` must be non-null), returning `true` on success or `false` without modifying `*out` on invalid input. Recognizes the exact lowercase keywords `linear`, `ease`, `ease-in`, `ease-out`, and `ease-in-out`, as well as `cubic-bezier(x1, y1, x2, y2)` with four numeric control-point coordinates.

## css_parse_easing.inc

Parses `"cubic-bezier(0.2, 0, 0, 1)"` into `*out` via `css_parse_easing`, populating the four cubic control points and returning `true`. Standard keywords (`"linear"`, `"ease"`, `"ease-in"`, `"ease-out"`, `"ease-in-out"`) are accepted in the same way.

## css_parse_angle

Trims whitespace from `css` and parses a CSS `<angle>` value into degrees at `*deg` (`deg` must be non-null), returning `true` on success or `false` without modifying `*deg` on invalid input. Accepts `deg`, `rad` (converted by `180 / pi`), `turn` (multiplied by `360`), `grad` (multiplied by `0.9`), and unitless `0` (`0.0f` degrees); nonzero unitless values are rejected.

## css_parse_angle.inc

Parses `"0.25turn"` into `*deg` via `css_parse_angle`, converting a quarter turn to `90.0f` degrees and returning `true`. Also accepts `deg`, `rad`, `grad`, and unitless `"0"`, while rejecting nonzero unitless numbers without modifying `*deg`.

## css_parse_ratio

Trims whitespace from `css` and parses a CSS `<ratio>` value into `*ratio` (`ratio` must be non-null), returning `true` on success or `false` without modifying `*ratio` on invalid input. Accepts either a single number (e.g. `"1.5"`, denominator `1`) or two numbers separated by `/` (e.g. `"16 / 9"`), storing `numerator / denominator`. Rejects more than one `/`, non-numeric operands, and a `0` denominator.

## css_parse_ratio.inc

Parses `"16 / 9"` into `*ratio` via `css_parse_ratio`, writing approximately `1.777778f` (`16.0 / 9.0`) and returning `true`. A single numeric string such as `"1.5"` is also accepted as `1.5 / 1`.
