# `text/unicode.h`

Header-only Unicode 16.0 character property lookups, UAX #29 extended grapheme cluster segmentation, and unconditional case-mapping helpers backed by compressed two-stage UCD tables.

`text/unicode.h` embeds fast O(1) property lookups for `U+0000..U+007F` via a compile-time `128`-entry ASCII table and for `U+0080..U+1FFFF` via two-stage tables generated from UCD 16.0 (`text/unicode_tables.h`). Code points in `U+20000..U+3FFFF` resolve inline as CJK ideograph extensions (`LineBreak::ID`, letter, East Asian wide); tags `U+E0020..U+E007F` and variation selectors `U+E0100..U+E01EF` resolve as extending combining marks (`LineBreak::CM`, `GraphemeBreak::Extend`); remaining `U+E0000..U+E0FFF` code points resolve as `LineBreak::CM` with `GraphemeBreak::Control`; and all other code points resolve as `LineBreak::AL` and `GraphemeBreak::Other`.

Public signatures share `u8`, `u32`, and `usize` (`base/core.h`) and `Str` (`base/str.h`, via `base/base.h`).

```cpp
enum class LineBreak : u8 {
  AL, BK, CR, LF, NL, CM, ZWJ, WJ, ZW, GL, SP, B2, BA, BB, HY, CL, CP, EX, IN, NS, OP, QU, IS,
  NU, PO, PR, SY, EB, EM, H2, H3, HL, ID, JL, JV, JT, RI, Count
};
```

Scoped `u8` enum holding the `37` UAX #14 line-breaking classes used by `text/linebreak.h` plus the trailing `Count` sentinel. Classes folded at table-generation time include `AI`, `SG`, `XX`, `AK`, `AP`, and `AS` to `AL`; `SA` to `CM` (marks) or `AL`; `VF` and `VI` to `CM`; `CB` to `ID`; and `CJ` to `NS` (distinguished by `char_is_cj`).

Example (`type_LineBreak.inc`):

```cpp
#include "text/unicode.h"

using namespace iw;
using namespace iw::text;

constexpr auto example = LineBreak::AL;
```

Binds compile-time constant `example` to `LineBreak::AL` (ordinary alphabetic and symbol class), the default fallback class returned by `char_line_break` for unassigned or folded alphabetic code points when inspecting or testing UAX #14 class transitions.

```cpp
enum class GraphemeBreak : u8 {
  Other, CR, LF, Control, Extend, ZWJ, RegionalIndicator, Prepend, SpacingMark, L, V, T, LV, LVT
};
```

Scoped `u8` enum holding the `14` UAX #29 `Grapheme_Cluster_Break` property values: `Other`, `CR`, `LF`, `Control`, `Extend`, `ZWJ`, `RegionalIndicator`, `Prepend`, `SpacingMark`, `L`, `V`, `T`, `LV`, and `LVT`. Consumed by `grapheme_step` alongside `Extended_Pictographic` and `Indic_Conjunct_Break` bits.

Example (`type_GraphemeBreak.inc`):

```cpp
#include "text/unicode.h"

using namespace iw;
using namespace iw::text;

constexpr auto example = GraphemeBreak::Other;
```

Binds compile-time constant `example` to `GraphemeBreak::Other`, the default grapheme-break class for ordinary base characters that do not trigger special joining rules in UAX #29 (`GB3..GB13`) and allow fast-path printable ASCII stepping.

```cpp
IW_INLINE LineBreak char_line_break(u32 cp);
```

Inline O(1) lookup returning the folded UAX #14 `LineBreak` class of Unicode scalar value `cp` (bits `0..5` of the UCD 16.0 property word). Uses the direct `128`-entry ASCII table for `cp < 0x80` and the two-stage compressed table up to `U+1FFFF`, with inline handling for CJK extensions and Plane 14 tags/variation selectors.

Example (`char_line_break.inc`):

```cpp
#include "text/unicode.h"

using namespace iw;
using namespace iw::text;

auto example() {
  return char_line_break(1);
}
```

Queries the UAX #14 `LineBreak` class for code point `1` (`U+0001`) via `char_line_break(1)`, exercising the direct `kAscii` lookup table that avoids two-stage indexing for ASCII code points and returns a `LineBreak` enum value in O(1).

```cpp
IW_INLINE GraphemeBreak char_grapheme_break(u32 cp);
```

Inline O(1) lookup returning the UAX #29 `GraphemeBreak` property of `cp` (bits `6..9` of the UCD 16.0 property word), used by `grapheme_step` and text shaping to identify combining marks, controls, Hangul jamo, ZWJ, and regional indicators.

Example (`char_grapheme_break.inc`):

```cpp
#include "text/unicode.h"

using namespace iw;
using namespace iw::text;

auto example() {
  return char_grapheme_break(1);
}
```

Queries the UAX #29 `GraphemeBreak` class of code point `1` (`U+0001`) via `char_grapheme_break(1)`, returning `GraphemeBreak::Control` directly from the compile-time ASCII property table without touching the two-stage non-ASCII tables.

```cpp
IW_INLINE bool char_is_pictographic(u32 cp);
```

Inline O(1) predicate returning `true` when `cp` has the UCD 16.0 `Extended_Pictographic` property (bit `10` of the property word), used by UAX #29 rule `GB11` to keep emoji ZWJ sequences inside one grapheme cluster.

Example (`char_is_pictographic.inc`):

```cpp
#include "text/unicode.h"

using namespace iw;
using namespace iw::text;

auto example() {
  return char_is_pictographic(1);
}
```

Checks `char_is_pictographic(1)` for code point `1` (`U+0001`), returning `false` from the ASCII property table because C0 control characters are not `Extended_Pictographic`; emoji code points such as `U+1F600` return `true`.

```cpp
IW_INLINE bool char_is_letter(u32 cp);
```

Inline O(1) predicate returning `true` when `cp` is a Unicode letter (bit `11` of the property word, including CJK ideograph extensions in `U+20000..U+3FFFF`), used for script detection and word segmentation.

Example (`char_is_letter.inc`):

```cpp
#include "text/unicode.h"

using namespace iw;
using namespace iw::text;

auto example() {
  return char_is_letter(1);
}
```

Checks `char_is_letter(1)` for code point `1` (`U+0001`), returning `false` because ASCII control characters do not carry the Unicode letter property; alphabetic letters and CJK ideographs return `true`.

```cpp
IW_INLINE bool char_is_wide(u32 cp);
```

Inline O(1) predicate returning `true` when `cp` has East Asian Wide or Fullwidth width (bit `12` of the property word, including CJK ideograph extensions in `U+20000..U+3FFFF`), used for monospace cell width and justification logic.

Example (`char_is_wide.inc`):

```cpp
#include "text/unicode.h"

using namespace iw;
using namespace iw::text;

auto example() {
  return char_is_wide(1);
}
```

Checks `char_is_wide(1)` for code point `1` (`U+0001`), returning `false` because ASCII control characters are narrow rather than East Asian Wide or Fullwidth; CJK ideographs and fullwidth ASCII forms return `true`.

```cpp
IW_INLINE bool char_is_cj(u32 cp);
```

Inline O(1) predicate returning `true` when `cp` has UAX #14 class `CJ` (Conditional Japanese Starter, bit `13` of the property word). Because `char_line_break` folds `CJ` into `LineBreak::NS`, `text/linebreak.h` uses `char_is_cj` to treat `CJ` as `ID` under CSS `line-break: normal`.

Example (`char_is_cj.inc`):

```cpp
#include "text/unicode.h"

using namespace iw;
using namespace iw::text;

auto example() {
  return char_is_cj(1);
}
```

Checks `char_is_cj(1)` for code point `1` (`U+0001`), returning `false` because only small Japanese kana and related conditional non-starter characters carry the UAX #14 `CJ` property used under CSS `line-break: normal`.

```cpp
struct GraphemeState {
  GraphemeBreak prev = GraphemeBreak::Control;
  bool pict = false;
  bool pict_zwj = false;
  bool ri_odd = false;
};
```

Streaming UAX #29 extended grapheme cluster state passed to `grapheme_step`: `GraphemeBreak prev = GraphemeBreak::Control` (so a default-initialized state reports a boundary before the first code point), `bool pict = false` (`Extended_Pictographic Extend*` tracker), `bool pict_zwj = false` (preceded by `ZWJ`), `bool ri_odd = false` (odd regional-indicator parity), plus private trailing `GB9c` Indic conjunct state.

```cpp
inline bool grapheme_step(GraphemeState* s, u32 cp);
```

Feeds the next Unicode scalar value `cp` into `*s`, updates `*s`, and returns `true` if an extended grapheme cluster boundary lies immediately before `cp`. Implements UAX #29 rules `GB3..GB13` (including `GB9c` Indic conjuncts, `GB11` emoji ZWJ sequences, and `GB12`/`GB13` regional-indicator pairs) with a fast path for printable ASCII (`0x20..0x7E`) following `GraphemeBreak::Other`.

Example (`type_GraphemeState.inc`):

```cpp
#include "text/unicode.h"

using namespace iw;
using namespace iw::text;

auto example(GraphemeState* s) {
  return grapheme_step(s, 1);
}
```

Advances a `GraphemeState` with code point `1` (`U+0001`) via `grapheme_step(s, 1)`, returning `true` on a fresh default-initialized state (boundary before the first code point, and around control characters per `GB4`/`GB5`).

```cpp
inline usize grapheme_next(Str s, usize i);
```

Returns the byte offset of the first extended grapheme cluster boundary strictly after byte offset `i` (`i < s.len()`) in UTF-8 string `s`. Decodes UTF-8 code points forward through `grapheme_step` until the next cluster begins or `s.len()` is reached; caller should pass a valid UTF-8 code-point start offset `i < s.len()`.

Example (`grapheme_next.inc`):

```cpp
#include "text/unicode.h"

using namespace iw;
using namespace iw::text;

auto example() {
  return grapheme_next("Notes", 1);
}
```

Calls `grapheme_next("Notes", 1)` starting at `'o'` (byte offset `1`) and returns `2`, the byte offset immediately after that single-byte ASCII grapheme cluster. Multi-codepoint sequences such as combining accents or emoji ZWJ sequences advance past the entire cluster.

```cpp
inline usize grapheme_prev(Str s, usize i);
```

Returns the byte offset of the extended grapheme cluster boundary immediately before byte offset `i` (`0 < i <= s.len()`) in UTF-8 string `s`. Scans forward from byte `0` using `grapheme_next` to preserve full stateful context (`GB9c`, `GB11`, `GB12`/`GB13`), so callers working on large documents should slice `s` from a known earlier boundary (such as paragraph start).

Example (`grapheme_prev.inc`):

```cpp
#include "text/unicode.h"

using namespace iw;
using namespace iw::text;

auto example() {
  return grapheme_prev("Notes", 1);
}
```

Calls `grapheme_prev("Notes", 1)` from byte offset `1` and returns `0`, the start byte offset of the preceding grapheme cluster `'N'`. Stepping backward across multi-codepoint clusters lands on the cluster's first UTF-8 byte.

```cpp
inline u32 char_to_upper(u32 cp, u32 out[3]);
```

Maps Unicode scalar value `cp` to uppercase, writing `1` to `3` resulting scalar values into `out[3]` and returning the count written. Fast-paths ASCII `'a'..'z'`, checks unconditional UCD `SpecialCasing` multi-codepoint expansions (such as `U+00DF` sharp s to `'S', 'S'`), and otherwise applies binary-searched simple uppercase runs (leaving unmapped code points unchanged with return value `1`).

Example (`char_to_upper.inc`):

```cpp
#include "text/unicode.h"

using namespace iw;
using namespace iw::text;

auto example(u32 out[3]) {
  return char_to_upper(1, out);
}
```

Converts code point `1` (`U+0001`) to uppercase into `out` via `char_to_upper(1, out)`, writing `1` unchanged to `out[0]` and returning `1` because C0 controls have no uppercase mapping; callers iterate `0..count` over `out`.

```cpp
inline u32 char_to_lower(u32 cp, u32 out[3]);
```

Maps Unicode scalar value `cp` to lowercase, writing `1` to `2` resulting scalar values into `out[3]` and returning the count written. Fast-paths ASCII `'A'..'Z'`, expands `U+0130` (Latin capital `I` with dot above) to `'i'` followed by `U+0307` (returning `2`), and otherwise applies binary-searched simple lowercase runs.

Example (`char_to_lower.inc`):

```cpp
#include "text/unicode.h"

using namespace iw;
using namespace iw::text;

auto example(u32 out[3]) {
  return char_to_lower(1, out);
}
```

Converts code point `1` (`U+0001`) to lowercase into `out` via `char_to_lower(1, out)`, writing `1` unchanged to `out[0]` and returning `1` via the ASCII fast path; inputs like `U+0130` can write `2` code points into `out`.

```cpp
inline u32 char_to_title(u32 cp, u32 out[3]);
```

Maps Unicode scalar value `cp` to titlecase (for CSS `text-transform: capitalize`), writing `1` to `3` scalar values into `out[3]` and returning the count written. Checks titlecase-specific expansions (such as `U+FB01` ligature to `'F', 'i'`) and titlecase digraph mappings (such as `U+01C6` to `U+01C5`) before falling back to `char_to_upper`.

Example (`char_to_title.inc`):

```cpp
#include "text/unicode.h"

using namespace iw;
using namespace iw::text;

auto example(u32 out[3]) {
  return char_to_title(1, out);
}
```

Converts code point `1` (`U+0001`) to titlecase into `out` via `char_to_title(1, out)`, falling through to `char_to_upper` and returning `1` with `out[0] = 1` unchanged; digraphs and ligatures produce titlecase rather than all-caps mappings.
