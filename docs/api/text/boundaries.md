# `text/boundaries.h`

Extended grapheme cluster and word-group boundary functions for caret movement, Backspace deletion, and double-click selection in UTF-8 text.

`text/boundaries.h` builds on `text/unicode.h` (including `Str`, `u32`, `u8`, and `i32` from `base/str.h` and `base/core.h`) to find UAX #29 extended grapheme cluster boundaries from either direction in a bounded neighborhood (`kClusterLookBack = 1024` bytes) without scanning from the start of a document. All offsets are UTF-8 byte offsets; malformed UTF-8 bytes decode one byte at a time as `U+FFFD` via `utf8_decode`, so each invalid byte forms its own caret stop. Word navigation classifies letters, digits, combining marks, underscores, punctuation, whitespace, and individual Han ideographs, and supports both end-of-word and start-of-next-word forward movement.

```cpp
u32 cluster_next(Str s, u32 i);
```

Returns the UTF-8 byte offset of the next UAX #29 extended grapheme cluster boundary strictly after `i`, or `s.len()` when `i >= s.len()`. If `i` lies mid-sequence or inside a multi-code-point cluster, returns that cluster's end. ASCII bytes other than `\r` followed by a lead byte below `0xCC` (`U+0000..U+02FF`) take a fast path returning `i + 1`; otherwise scans from the nearest certain boundary within `1024` bytes before `i` (`kClusterLookBack`).

Example (`cluster_next.inc`):

```cpp
#include "text/boundaries.h"

using namespace iw;
using namespace iw::text;

auto example() {
  return cluster_next("Notes", 1);
}
```

Advances one extended grapheme cluster forward from byte offset `1` (`'o'`) in `"Notes"` via `cluster_next("Notes", 1)`, returning byte offset `2` (`'t'`). On multi-byte or multi-code-point clusters such as emoji or accented characters, the returned byte offset skips the entire cluster in one step rather than stopping on an interior byte.

```cpp
u32 cluster_prev(Str s, u32 i);
```

Returns the UTF-8 byte offset of the extended grapheme cluster boundary strictly before `i`, clamping `i > s.len()` to `s.len()` and returning `0` when `i == 0`. If `i` lies inside a multi-byte UTF-8 sequence or multi-code-point cluster, steps back to that cluster's start. Steps back one code point and returns immediately when a certain break precedes it; otherwise walks forward from the nearest certain boundary within `1024` bytes (`kClusterLookBack`).

Example (`cluster_prev.inc`):

```cpp
#include "text/boundaries.h"

using namespace iw;
using namespace iw::text;

auto example() {
  return cluster_prev("Notes", 1);
}
```

Steps one extended grapheme cluster backward from byte offset `1` in `"Notes"` via `cluster_prev("Notes", 1)`, returning byte offset `0` (`'N'`). Passing an offset inside a combining-mark cluster or multi-byte sequence steps back to that cluster's starting byte rather than overshooting to the preceding cluster.

```cpp
bool cluster_boundary(Str s, u32 i);
```

Returns `true` if UTF-8 byte offset `i` falls on an extended grapheme cluster boundary (`i == 0` and `i >= s.len()` always return `true`). Returns `false` if `i` points inside a valid multi-byte UTF-8 sequence or inside a multi-code-point cluster. Uncertain boundaries involving Indic conjuncts, emoji ZWJ sequences, or regional-indicator runs are resolved by walking forward from a certain boundary within `1024` bytes before `i`.

Example (`cluster_boundary.inc`):

```cpp
#include "text/boundaries.h"

using namespace iw;
using namespace iw::text;

auto example() {
  return cluster_boundary("Notes", 1);
}
```

Checks whether byte offset `1` in `"Notes"` starts a grapheme cluster via `cluster_boundary("Notes", 1)`, returning `true` because each ASCII letter is its own cluster. Use this predicate to validate externally supplied byte indices before placing a caret or splitting a string for display.

```cpp
u32 cluster_snap(Str s, u32 i, i32 dir);
```

Sanitizes an arbitrary byte offset `i` into a valid grapheme cluster boundary: clamps `i >= s.len()` to `s.len()`, returns `i` unchanged when `cluster_boundary(s, i)` is `true`, and otherwise rounds forward to `cluster_next(s, i)` when `dir > 0` or backward to `cluster_prev(s, i)` when `dir <= 0`.

Example (`cluster_snap.inc`):

```cpp
#include "text/boundaries.h"

using namespace iw;
using namespace iw::text;

auto example() {
  return cluster_snap("Notes", 1, 1);
}
```

Snaps byte offset `1` in `"Notes"` with positive direction `dir = 1` via `cluster_snap("Notes", 1, 1)`, returning `1` unchanged because byte `1` is already on a cluster boundary. Passing a mid-cluster offset with `dir > 0` rounds up to the cluster's end, while `dir <= 0` rounds down to its start.

```cpp
u32 cluster_count(Str s);
```

Counts the total number of extended grapheme clusters in `s` by advancing `grapheme_next` across `[0, s.len())` in a single linear pass with no heap allocations. Saturates at `UINT32_MAX` if an input exceeds `2^32 - 1` clusters. Useful for UI counts such as password field bullets.

Example (`cluster_count.inc`):

```cpp
#include "text/boundaries.h"

using namespace iw;
using namespace iw::text;

auto example() {
  return cluster_count("Notes");
}
```

Counts the extended grapheme clusters in `"Notes"` via `cluster_count("Notes")`, returning `5` for the five ASCII letters. Unlike `Str::len()`, which counts raw UTF-8 bytes, `cluster_count` counts user-perceived characters even when combining marks, multi-byte scripts, or emoji sequences are present.

```cpp
u32 backspace_prev(Str s, u32 i);
```

Computes the UTF-8 byte offset that a Backspace keystroke deletes back to from caret offset `i` (clamping `i > s.len()` to `s.len()`, returning `0` at `i == 0`). Deletes a single code point for ordinary letters, accents, and Indic or Hangul jamo clusters so users can strip one combining mark at a time, while deleting whole units for `CR LF`, variation selectors (`U+FE00..U+FE0F`, `U+E0100..U+E01EF`) with their base, skin-tone modifiers (`U+1F3FB..U+1F3FF`) with their emoji base, emoji ZWJ (`U+200D`) sequences, keycap sequences (`0-9`, `#`, or `*` with optional variation selector and `U+20E3`), and regional-indicator flag pairs (`U+1F1E6..U+1F1FF`, paired from the start of the run so an odd trailing indicator deletes alone). Backward scan is bounded to `1024` bytes (`kClusterLookBack`). Forward Delete should use `cluster_next` instead.

Example (`backspace_prev.inc`):

```cpp
#include "text/boundaries.h"

using namespace iw;
using namespace iw::text;

auto example() {
  return backspace_prev("Notes", 1);
}
```

Computes the Backspace target before byte offset `1` in `"Notes"` via `backspace_prev("Notes", 1)`, returning `0` so the preceding `'N'` is deleted. Delete the byte range `[backspace_prev(s, caret), caret)` when handling a Backspace keystroke, and use `cluster_next(s, caret)` for forward Delete.

```cpp
enum class WordStyle : u8 {
  End, Start
};
```

Scoped `u8` enum selecting where forward word navigation (`word_next`) stops. `WordStyle::End` skips any whitespace at the caret and stops immediately after the next word or punctuation group (macOS and Linux convention). `WordStyle::Start` skips the remainder of the current non-space group and all following whitespace to stop at the start of the next group (Windows convention).

Example (`type_WordStyle.inc`):

```cpp
#include "text/boundaries.h"

using namespace iw;
using namespace iw::text;

constexpr auto example = WordStyle::End;
```

Binds compile-time constant `example` to `WordStyle::End`, selecting stop-at-end-of-word forward word navigation for `word_next`. Pass an explicit `WordStyle` value instead of relying on the default when an editor or shortcut requires identical cross-platform word movement regardless of host OS.

```cpp
WordStyle const kPlatformWordStyle;
```

Compile-time `WordStyle` constant reflecting the host OS convention: `WordStyle::Start` on Windows (`IW_OS_WINDOWS`) and `WordStyle::End` on macOS and Linux. Used as the default third parameter of `word_next` so forward word movement matches native platform text controls automatically.

Example (`kPlatformWordStyle.inc`):

```cpp
#include "text/boundaries.h"

using namespace iw;
using namespace iw::text;

auto example() { return kPlatformWordStyle; }
```

Returns `kPlatformWordStyle`, exposing the host platform's default forward word-navigation stop convention (`WordStyle::Start` on Windows, `WordStyle::End` on macOS and Linux). Forward this value into `word_next` or inspect it when aligning custom editor navigation with platform conventions.

```cpp
enum class WordClass : u8 {
  Space, Word, Punct
};
```

Scoped `u8` enum partitioning code points into three word-navigation classes: `Space` (ASCII space, tab/line controls `0x09..0x0D`, and Unicode space separators `U+0085`, `U+00A0`, `U+1680`, `U+2000..U+200A`, `U+2028`, `U+2029`, `U+202F`, `U+205F`, `U+3000`), `Word` (ASCII letters, digits, `'_'`, non-pictographic letters, and code points with `LineBreak::NU`, `CM`, or `ZWJ`), and `Punct` (other punctuation, symbols, controls, and pictographic/emoji code points).

Example (`type_WordClass.inc`):

```cpp
#include "text/boundaries.h"

using namespace iw;
using namespace iw::text;

constexpr auto example = WordClass::Space;
```

Binds compile-time constant `example` to `WordClass::Space`, the class used for ASCII and Unicode whitespace separators during word navigation and double-click selection. Compare `word_class(cp)` against `WordClass::Space`, `WordClass::Word`, or `WordClass::Punct` when grouping adjacent code points.

```cpp
WordClass word_class(u32 cp);
```

Maps Unicode scalar value `cp` to its `WordClass` (`Space`, `Word`, or `Punct`). Handles ASCII `< 0x80` directly and consults `char_is_pictographic`, `char_is_letter`, and `char_line_break` from `text/unicode.h` for non-ASCII code points (treating pictographic code points as `Punct` and numeric/combining/ZWJ code points as `Word`).

Example (`word_class.inc`):

```cpp
#include "text/boundaries.h"

using namespace iw;
using namespace iw::text;

auto example() {
  return word_class(1);
}
```

Classifies code point `1` (`U+0001`, ASCII SOH control) with `word_class(1)`, returning `WordClass::Punct` because only `0x09..0x0D` and `0x20` classify as `Space` and ASCII letters, digits, and `'_'` as `Word`. Pass any decoded Unicode scalar value from `utf8_decode` to query its word-grouping class.

```cpp
u32 word_next(Str s, u32 i, WordStyle style = kPlatformWordStyle);
```

Advances one word group forward from byte offset `i` (clamped to `s.len()`) according to `style` (defaulting to `kPlatformWordStyle`). In `WordStyle::Start`, advances to the end of the current non-space group (if not on whitespace) and skips any trailing whitespace clusters; in `WordStyle::End`, skips leading whitespace clusters and advances to the end of the next non-space group. Word groups join internal apostrophes (`'` or `U+2019`) and periods between letters (`"don't"`, `"e.g"`), as well as periods and commas between digits (`"3.14"`, `"1,000"`). Each Han ideograph (`U+4E00..U+9FFF`, `U+3400..U+4DBF`, `U+F900..U+FAFF`, `U+20000..U+2EBEF`, `U+30000..U+3134F`) together with its cluster marks forms a single-ideograph group. Returned offsets snap outward to a grapheme cluster boundary.

Example (`word_next.inc`):

```cpp
#include "text/boundaries.h"

using namespace iw;
using namespace iw::text;

auto example() {
  return word_next("Notes", 1);
}
```

Advances one word forward from byte offset `1` (`'o'`) in `"Notes"` via `word_next("Notes", 1)` using `kPlatformWordStyle`, returning byte offset `5` (the end of `"Notes"`). On multi-word strings, `WordStyle::Start` also crosses trailing whitespace to land on the next word's first byte.

```cpp
u32 word_prev(Str s, u32 i);
```

Moves one word group backward from byte offset `i` (clamped to `s.len()`), using the same behavior across all platforms: skips any immediately preceding whitespace clusters (`cluster_prev`), then walks back to the start of the preceding word, punctuation, or single-ideograph group (preserving internal word joiners like apostrophes, decimal points, and digit commas) and snaps backward to a grapheme cluster boundary. Returns `0` when only whitespace precedes `i`.

Example (`word_prev.inc`):

```cpp
#include "text/boundaries.h"

using namespace iw;
using namespace iw::text;

auto example() {
  return word_prev("Notes", 1);
}
```

Moves one word backward from byte offset `1` in `"Notes"` via `word_prev("Notes", 1)`, returning byte offset `0` at the start of `"Notes"`. Use this for Ctrl+Left or Option+Left caret navigation and for Ctrl+Backspace word deletion.

```cpp
void word_range(Str s, u32 i, u32* from, u32* to);
```

Computes the `[from, to)` byte range of the word, punctuation, or whitespace group around offset `i` for double-click selection (setting `*from = *to = 0` when `s` is empty). Clamps `i >= s.len()` to the last code point, snaps backward to a code-point start, and when `i` sits on whitespace immediately following a non-space character, selects that preceding group instead. Selecting directly on an internal joiner between two word characters (such as `'.'` in `"3.14"` or `'\''` in `"don't"`) expands to the full enclosing word. Both `*from` and `*to` are snapped to extended grapheme cluster boundaries.

Example (`word_range.inc`):

```cpp
#include "text/boundaries.h"

using namespace iw;
using namespace iw::text;

auto example(u32* from, u32* to) {
  return word_range("Notes", 1, from, to);
}
```

Computes the double-click selection span around byte offset `1` in `"Notes"` via `word_range("Notes", 1, from, to)`, writing `*from = 0` and `*to = 5` into the caller's out-parameters. Pass both non-null pointers to highlight the full word, punctuation run, or whitespace run under a double-click hit offset.
