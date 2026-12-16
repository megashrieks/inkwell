# `text/syntax.h`

Lexical syntax highlighting for 17 source languages, incremental multi-line state tracking, palette run conversion, and ANSI terminal SGR parsing.

`text/syntax.h` lives in namespace `iw::syntax` and provides hand-written line scanners that emit UTF-8 byte-offset `Span` ranges tagged by theme-independent `Tok` categories. `highlight_line` and `highlight` scan one line or a whole buffer while threading an immutable value-compared `LineState` across line breaks (requiring zero heap allocation for ordinary nesting states). `code_runs` maps line-local `Span` slices onto `text::ColorRun` entries using the built-in light and dark code palettes, `LineStates` caches per-line start states across incremental edits so unchanged regions are skipped once states converge, and `ansi_parse` strips terminal escape sequences while extracting light/dark `AnsiSpan` runs.

Public signatures share `u8`, `u32`, `u64` (`base/core.h`), `Str`, `String` (`base/str.h`), `Array`, `Slice` (`base/array.h`), `Fn` (`base/fn.h`), `Color` (`base/math.h`), and `text::ColorRun` (`text/color_run.h`).

```cpp
enum class Lang : u8 {
  Plain, TypeScript, Tsx, JavaScript, Jsx, Json, Css, Html, Xml, Markdown, Python, Shell, C,
  Cpp, Rust, Go, Diff, Count
};
```

Enumeration of the 17 built-in source language scanners (`Plain` through `Diff`), ending with the sentinel `Lang::Count` (`17`, one past the last language). Passing `Lang::Plain` or any out-of-range enumerator skips lexing and produces no token spans. Resolve user-provided names or file extensions into a `Lang` with `lang_from_name`, and convert back to canonical IDs or display labels with `lang_name` and `lang_label`.

Example (`type_Lang.inc`):

```cpp
#include "text/syntax.h"

using namespace iw;
using namespace iw::syntax;

auto example() {
  return lang_name(Lang::Cpp);
}
```

Calls `lang_name(Lang::Cpp)` to retrieve the canonical lowercase language identifier `"cpp"`. Passing `Lang::Plain` or any out-of-range `Lang` returns `"plaintext"`, making `lang_name` safe for serialization, config files, and fenced-block tags.

```cpp
Lang lang_from_name(Str name);
```

Resolves a language name, alias, or file extension to its `Lang` enumerator, returning `Lang::Plain` when unrecognized. Trims leading and trailing ASCII spaces and horizontal tabs (`' '` and `'\t'`), drops a single leading `'.'` so extensions like `".cpp"` and `".py"` match, lowercases ASCII letters, and rejects empty strings or inputs longer than 16 bytes after trimming. Covers common aliases and extensions (such as `"c++"`, `"hpp"`, `"h"`, `"rs"`, `"py3"`, `"sh"`, `"zsh"`, `"md"`, `"golang"`, `"patch"`, `"jsonc"`, `"scss"`, and `"svg"`).

Example (`lang_from_name.inc`):

```cpp
#include "text/syntax.h"

using namespace iw;
using namespace iw::syntax;

auto example() {
  return lang_from_name(".cpp");
}
```

Resolves the file extension `".cpp"` via `lang_from_name(".cpp")`, returning `Lang::Cpp`. Leading and trailing spaces or tabs and a single leading dot are stripped before ASCII case-insensitive lookup, and unknown inputs fall back to `Lang::Plain`.

```cpp
Str lang_name(Lang lang);
```

Returns the canonical lowercase identifier for `lang` (for example `"plaintext"` for `Lang::Plain`, `"bash"` for `Lang::Shell`, `"cpp"` for `Lang::Cpp`, and `"markdown"` for `Lang::Markdown`). Out-of-range values, including `Lang::Count`, safely fall back to `"plaintext"`. Runs in O(1) and returns a static `Str` view.

Example: `type_Lang.inc`, above.

```cpp
Str lang_label(Lang lang);
```

Returns the human-readable display label for `lang` suitable for UI badges and headers (for example `"Text"` for `Lang::Plain`, `"Shell"` for `Lang::Shell`, `"C++"` for `Lang::Cpp`, and `"Markdown"` for `Lang::Markdown`). Out-of-range values, including `Lang::Count`, fall back to `"Text"`. Runs in O(1) and returns a static `Str` view.

Example (`lang_label.inc`):

```cpp
#include "text/syntax.h"

using namespace iw;
using namespace iw::syntax;

auto example() {
  return lang_label(Lang::Cpp);
}
```

Retrieves the display label `"C++"` for `Lang::Cpp` via `lang_label(Lang::Cpp)`. Use `lang_label` for user-facing language pickers, toolbar badges, or code-block headers, and `lang_name` when storing stable machine-readable identifiers.

```cpp
enum class Tok : u8 {
  Text, Comment, Keyword, String, Constant, Entity, Variable, Tag, Regexp, RegexpEscape,
  Invalid, Deleted, Heading, Bold, Italic, Strike, Link, Url, Range, Type, Property,
  Punctuation, Attribute, Count
};
```

Theme-independent lexical token categories (`Text` through `Attribute`, 23 categories total) terminated by the sentinel `Tok::Count`. `Tok::Text` denotes unstyled default foreground text and is never emitted in `Span` output; gaps between spans represent default foreground. Categories carry semantic meaning across all scanners (such as `Comment`, `Keyword`, `String`, `Constant`, `Entity`, `Variable`, `Type`, `Property`, `Punctuation`, `Attribute`, and Markdown/diff categories like `Heading`, `Bold`, `Italic`, `Strike`, `Link`, `Url`, `Range`, and `Deleted`).

Example (`type_Tok.inc`):

```cpp
#include "text/syntax.h"

using namespace iw;
using namespace iw::syntax;

constexpr auto example = Tok::Text;
```

References the enumerator `Tok::Text` as a `constexpr` token category constant. Because `highlight_line` omits `Tok::Text` spans from its output, every `Span` appended to `Array<Span>` carries one of the styled categories between `Tok::Comment` and `Tok::Attribute`.

```cpp
enum FontStyle : u8 {
  FontItalic = 1, FontBold = 2, FontUnderline = 4, FontStrike = 8
};
```

Bitflag enumeration (`u8`) encoding optional text treatments combined with bitwise OR: `FontItalic` (`1`), `FontBold` (`2`), `FontUnderline` (`4`), and `FontStrike` (`8`). Stored in `AnsiSpan::font` by `ansi_parse` and used internally by `code_runs` when mapping token categories onto `text::ColorRun` attributes (`oblique`, `weight`, `underline`, and `strike`).

Example (`type_FontStyle.inc`):

```cpp
#include "text/syntax.h"

using namespace iw;
using namespace iw::syntax;

constexpr auto example = FontStyle::FontItalic;
```

References the bitflag `FontStyle::FontItalic` (`1`) as a compile-time constant. Combine flags with bitwise OR (such as `FontStyle::FontBold | FontStyle::FontUnderline`) when testing or constructing `AnsiSpan::font` bitmasks for terminal output runs.

```cpp
struct Theme {
  Color foreground;
};
```

Per-mode syntax palette struct exposing the default text color `Color foreground` for the code surface. Built-in light and dark palettes calibrated to at least 4.5:1 contrast on the UI `code` background are applied automatically by `code_runs` and `ansi_parse`, so callers typically pass a `light_surface` flag or consume `AnsiSpan` colors directly without populating a `Theme` manually.

Example (`type_Theme.inc`):

```cpp
#include "text/syntax.h"

using namespace iw;
using namespace iw::syntax;

auto example(const Theme& theme) { return theme; }
```

Accepts a `const Theme&` and returns a copy by value, demonstrating that `Theme` is a plain copyable value struct containing `Color foreground` and its mode palette data.

```cpp
struct Span {
  u32 from = 0, to = 0;
  Tok tok = Tok::Text;
};
```

Half-open UTF-8 byte range `[from, to)` (`u32 from = 0, to = 0`) paired with a lexical category `Tok tok = Tok::Text`. Byte offsets are relative to the `base` passed to `highlight_line` (or relative to `text` when emitted by `highlight`). Adjacent tokens of identical `Tok` coalesce only when contiguous (`prev.to == next.from`), and unstyled gaps use default foreground.

Example (`type_Span.inc`):

```cpp
#include "text/syntax.h"

using namespace iw;
using namespace iw::syntax;

auto example(Array<Span>* out) {
  return highlight(Lang::Cpp, "int count = 42;\nreturn count;", out);
}
```

Tokenizes a two-line C++ snippet (`"int count = 42;\nreturn count;"`) with `highlight(Lang::Cpp, ..., out)`, appending `Span` entries whose `[from, to)` byte offsets index directly into the input string and returning the ending `LineState`.

```cpp
struct LineState {
  LineState() = default;
  LineState(const LineState&);
  LineState(LineState&&);
  ~LineState();
  bool operator==(const LineState&) const;
  bool operator!=(const LineState& o) const;
};
```

Value type capturing the scanner state carried across a line break (such as open block comments, multi-line strings, template expressions, or nested embedded languages). Default-constructed `LineState{}` is the start-of-document state. Common nesting fits inline with zero heap allocations; unusually deep stacks or long delimiters share an immutable, atomically reference-counted heap buffer so copies are O(1) and safe across threads. Supports copy, move, and value comparison (`==`, `!=`).

Example (`type_LineState.inc`):

```cpp
#include "text/syntax.h"

using namespace iw;
using namespace iw::syntax;

decltype(auto) example(const LineState& self, const LineState& o) {
  return self.operator!=(o);
}
```

Compares two `LineState` values with `self.operator!=(o)` (normally written `a != b`) to detect whether a line's ending lexer state changed after an edit. Incremental highlighters stop re-scanning subsequent lines once the ending state matches the cached start state.

```cpp
// LineState member
bool operator==(const LineState&) const;
```

Compares two `LineState` values by value, returning `true` when both their inline state and any spilled nesting bytes match identically. Runs in O(1) for ordinary inline states (and pointer-equal shared spills), or O(spill bytes) when comparing distinct deep-nesting buffers.

Example (`LineState_operator.inc`):

```cpp
#include "text/syntax.h"

using namespace iw;
using namespace iw::syntax;

decltype(auto) example(const LineState& self, const LineState& arg0) {
  return self.operator==(arg0);
}
```

Invokes `self.operator==(arg0)` explicitly to test value equality between two `LineState` objects. In normal code write `a == b`; equality compares logical lexer state rather than pointer identity.

```cpp
// LineState member
bool operator!=(const LineState& o) const;
```

Returns the logical negation of `operator==`, evaluating to `true` whenever two `LineState` values differ in inline state or spilled nesting bytes. Useful for checking whether an edit changed the state entering the next line.

Example: `type_LineState.inc`, above.

```cpp
LineState highlight_line(Lang lang, LineState state, Str line, u32 base, Array<Span>* out);
```

Tokenizes a single line `line` starting from `state` in language `lang`, appending styled `Span` entries (with offsets shifted by `base`) to `out` and returning the ending `LineState`.

- **Line-break contract**: `line` must not contain `'\n'`. In debug builds, passing a string with `'\n'` logs a message and skips the line, returning `state` unchanged; use `highlight` for multi-line buffers. A single trailing `'\r'` is stripped automatically.
- **Output handling**: `out` is optional (`nullptr` computes only the ending `LineState`) and is never cleared before appending. `Tok::Text` gaps are omitted and contiguous spans of the same `Tok` merge. Runs in O(line.len()) time with no heap allocation for ordinary states.

Example (`highlight_line.inc`):

```cpp
#include "text/syntax.h"

using namespace iw;
using namespace iw::syntax;

auto example(LineState state, Array<Span>* out) {
  return highlight_line(Lang::Cpp, state, "/* continued comment", 0, out);
}
```

Scans a single C++ line opening an unterminated block comment (`"/* continued comment"`) from `state` with `base == 0`, appending its spans to `out` and returning a `LineState` that carries the open-comment context into the following line.

```cpp
LineState highlight(Lang lang, Str text, Array<Span>* out);
```

Tokenizes a complete multi-line `text` in language `lang` by splitting on `'\n'` and invoking `highlight_line` on each line with its byte offset in `text` as `base`. Appends all `Span` entries to `out` (never clears `out` first; `out` may be `nullptr`) and returns the final line's ending `LineState` (or `LineState{}` immediately when `text` is empty). Runs in O(text.len()) time.

Example: `type_Span.inc`, above.

```cpp
void code_runs(Str line, Slice<const Span> spans, u32 base, bool light_surface, Array<text::ColorRun>* out);
```

Converts one line's `Span` slice (with line-local `base == 0` offsets from `highlight_line`) into `text::ColorRun` entries appended to `out` (which must be non-null and is not cleared) at `base + offset`.

- **Palette and surface**: assigns each run's `light` and `dark` colors from the built-in light and dark code palettes; when `light_surface` is `true`, both channels use the light palette (for a light code block inside a dark page).
- **Font styling**: maps token treatments onto `text::ColorRun` fields (`FontItalic` sets `oblique = 1`, `FontBold` sets `weight = text::kRunBolder`, `FontUnderline` sets `underline = 1`, `FontStrike` sets `strike = 1`).
- **Punctuation enrichment**: scans gaps between `spans` (and after the last span to `line.len()`) for runs of ASCII punctuation `{}()[]:;,.=+-*/<>!?&|%` and emits them with `Tok::Punctuation` ink; also recolors any `Tok::Keyword` span starting with an operator character (`=+-*/<>!?&|%^~:`) as `Tok::Punctuation`. Callers should pass sorted, non-overlapping spans within `[0, line.len()]`.

Example (`code_runs.inc`):

```cpp
#include "text/syntax.h"

using namespace iw;
using namespace iw::syntax;

auto example(Slice<const Span> spans, Array<text::ColorRun>* out) {
  return code_runs("int x = 1; // one", spans, 0, false, out);
}
```

Converts line-local `Span` tokens for `"int x = 1; // one"` at `base == 0` into dual-mode `text::ColorRun` entries appended to `out` via `code_runs(..., false, out)`. Inter-token punctuation (`=` and `;`) receives `Tok::Punctuation` color automatically.

```cpp
struct LineStates {
  Lang lang = Lang::Plain;
  u64 tokenized = 0;
};
```

Incremental cache holding the starting `LineState` of every line in an editable document so only edited lines and their unconverged descendants are retokenized. Public fields expose `Lang lang = Lang::Plain` (set by `line_states_reset`) and `u64 tokenized = 0` (cumulative count of lines tokenized by `line_states_update`, useful for benchmarks and tests). Manage the cache exclusively through `line_states_reset`, `line_states_edit`, and `line_states_update`.

Example (`type_LineStates.inc`):

```cpp
#include "text/syntax.h"

using namespace iw;
using namespace iw::syntax;

auto example(LineStates* ls) {
  return line_states_edit(ls, 1, 1, 1);
}
```

Notifies a `LineStates` cache via `line_states_edit(ls, 1, 1, 1)` that an edit on 0-based line `1` removed one line feed and inserted one line feed, marking the affected range dirty without immediately retokenizing.

```cpp
void line_states_reset(LineStates* ls, Lang lang, u32 line_count);
```

Initializes or resets `ls` for a buffer of `max(line_count, 1)` lines in language `lang` (an empty document still holds one line starting in `LineState{}`), clearing cached states past line `0` and all pending dirty ranges. Preserves the cumulative `ls->tokenized` counter rather than zeroing it. `ls` must be non-null; runs in O(line_count) time.

Example (`line_states_reset.inc`):

```cpp
#include "text/syntax.h"

using namespace iw;
using namespace iw::syntax;

auto example(LineStates* ls) {
  return line_states_reset(ls, Lang::Cpp, 120);
}
```

Resets `LineStates* ls` for a 120-line C++ document with `line_states_reset(ls, Lang::Cpp, 120)`, setting line `0` to the initial `LineState{}` and preparing subsequent lines for lazy computation via `line_states_update`.

```cpp
void line_states_edit(LineStates* ls, u32 line, u32 removed, u32 inserted);
```

Records a text edit beginning on 0-based `line` that removed `removed` line feeds and inserted `inserted` line feeds, leaving line `line`'s start state intact, shifting cached start states for trailing lines, and merging `[line, line + inserted + 1)` into the sorted disjoint dirty list.

- **Preconditions**: `line_states_reset` must have been called, with `line < line_count` and `removed < line_count - line`. In debug builds, out-of-range arguments log a diagnostic and leave `ls` unchanged; in release builds, an empty cache returns immediately and out-of-range `line`/`removed` are clamped.
- **Deferred work**: does not tokenize lines itself; call `line_states_update` up to the last visible line before painting.

Example: `type_LineStates.inc`, above.

```cpp
u32 line_states_update(LineStates* ls, u32 until, const Fn<Str(u32)>& line, Array<Span>* scratch = nullptr,
                       const Fn<void(u32, Slice<const Span>)>& sink = nullptr);
```

Brings cached start states up to date for lines `[0, min(until, line_count))`, calling `line(i)` (which must return line `i`'s UTF-8 text without `'\n'`) to scan each dirty or uncomputed line and returning the number of lines tokenized (also added to `ls->tokenized`).

- **Convergence and bounds**: returns `0` if `ls` has not been reset. Never tokenizes the final line (`line_count - 1`) because no following line consumes its end state. While advancing through an edited range, once a line's ending `LineState` equals the previously cached start state of `line + 1`, the dirty range closes and clean gaps before the next edit are skipped in O(1).
- **Optional span sink**: when both `scratch` and `sink` are non-null, clears `scratch` before each tokenized line, collects its `base == 0` spans, and invokes `sink(i, scratch->slice())` in ascending line order after storing line `i + 1`'s start state. Passing a `sink` with `scratch == nullptr` logs a warning in debug builds and skips `sink`. The `sink` callback must not mutate `ls`.

Example (`line_states_update.inc`):

```cpp
#include "text/syntax.h"

using namespace iw;
using namespace iw::syntax;

auto example(LineStates* ls, const Fn<Str(u32)>& line, Array<Span>* scratch,
             const Fn<void(u32, Slice<const Span>)>& sink) {
  return line_states_update(ls, 40, line, scratch, sink);
}
```

Advances cached start states in `ls` across `[0, min(40, line_count))` via `line_states_update(ls, 40, line, scratch, sink)`, where `40` is an exclusive upper bound (`until <= 1` is a no-op because line `0` always starts clean), reusing `scratch` to forward each newly tokenized line's spans to `sink`.

```cpp
struct AnsiSpan {
  u32 from = 0, to = 0;
  Color light, dark;
  u8 font = 0;
};
```

Styled UTF-8 byte range `[from, to)` produced by `ansi_parse`, carrying paired `Color light` and `Color dark` foreground colors and `u8 font` (`FontStyle` bitflags). A channel with `a == 0` indicates the default foreground color; dimmed (`SGR 2`) runs receive `a == 128` (defaulting to each mode's foreground color when no explicit color is active).

```cpp
void ansi_parse(Str text, String* out_text, Array<AnsiSpan>* out);
```

Parses terminal output containing ANSI escape sequences, appending escape-free text to `out_text` and styled `AnsiSpan` runs to `out` (both must be non-null; neither is cleared before appending). Span `[from, to)` offsets index into `out_text` starting from its pre-call length, and pen state resets automatically at every `'\n'` so styles never bleed across lines.

- **Supported SGR codes (`ESC [ ... m`, up to 32 semicolon- or colon-separated parameters)**: `0` (reset), `1` (bold), `2` (dim at alpha `128`), `3` (italic), `4` (underline), `9` (strikethrough), `22` (clear bold and dim), `23`/`24`/`29` (clear italic, underline, strikethrough), `30..37` and `90..97` (16 theme terminal colors with distinct light/dark inks), `39` (default foreground), `38;5;N` (256-color terminal palette: `0..15` theme inks, `16..231` 6x6x6 cube, `232..255` 24-step grayscale, clamped to `255`), and `38;2;R;G;B` (24-bit RGB).
- **Ignored sequences**: background codes (`48;5;N`, `48;2;R;G;B`), non-SGR CSI sequences (such as cursor motion), truncated trailing CSI sequences, and non-CSI `ESC` pairs are stripped without emitting spans. Runs in O(text.len()) time.

Example (`type_AnsiSpan.inc`):

```cpp
#include "text/syntax.h"

using namespace iw;
using namespace iw::syntax;

auto example(String* out_text, Array<AnsiSpan>* out) {
  return ansi_parse("\x1b[1;32mPASS\x1b[0m 42 tests", out_text, out);
}
```

Parses `"\x1b[1;32mPASS\x1b[0m 42 tests"` via `ansi_parse`, appending `"PASS 42 tests"` to `out_text` and pushing a bold green `AnsiSpan` covering `[0, 4)` with light- and dark-mode terminal green colors into `out`.
