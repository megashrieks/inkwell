# `text/bidi.h`

Unicode Bidirectional Algorithm (UAX #9, Unicode 16.0) for resolving paragraph embedding levels and left-to-right visual ordering on `BidiClass` arrays.

`text/bidi.h` operates on caller-supplied `BidiClass` and optional `BidiBracket` arrays rather than UTF-8 strings directly, covering rules P2 and P3 (base direction), X1 through X10 (explicit embeddings, overrides, isolates up to `kBidiMaxDepth`, and isolating run sequences), W1 through W7 (weak types), N0 through N2 (paired brackets and neutral types), I1 and I2 (implicit levels), L1 (per-line trailing whitespace and separator reset), and L2 (visual reordering). Rule L3 (reordering combining marks) is omitted, and rule L4 (glyph mirroring in odd-level runs) is delegated to the shaper via `char_mirror`. Internal scratch buffers are allocated on the thread-local `scratch()` arena (`base/base.h`) and released before returning.

Public signatures share `u8` and `u32` (`base/core.h`, pulled in by `base/base.h`).

```cpp
enum class BidiClass : u8 {
  L, R, AL, EN, ES, ET, AN, CS, NSM, BN, B, S, WS, ON, LRE, LRO, RLE, RLO, PDF, LRI, RLI, FSI, PDI
};
```

Scoped `u8` enum representing the 23 Unicode `Bidi_Class` property values: strong types (`L`, `R`, `AL`), weak types (`EN`, `ES`, `ET`, `AN`, `CS`, `NSM`, `BN`), neutral and separator types (`B`, `S`, `WS`, `ON`), explicit embedding and override controls (`LRE`, `LRO`, `RLE`, `RLO`, `PDF`), and explicit isolate controls (`LRI`, `RLI`, `FSI`, `PDI`). Enum order places all explicit controls at or above `BidiClass::LRE`, which `bidi_class_is_rtl_or_explicit` relies on.

```cpp
struct BidiBracket {
  u32 key = 0;
  u8 type = 0;
};
```

Paired-bracket metadata returned by `char_bracket` for UAX #9 rule N0. `u32 key = 0` holds the opening bracket code point shared by both halves of a pair (with canonical equivalents `U+2329` and `U+232A` folded to `0x3008`), and `u8 type = 0` marks `1` for an opening bracket, `2` for a closing bracket, or `0` for any non-bracket code point.

```cpp
BidiClass char_bidi_class(u32 cp);
```

Maps Unicode scalar value `cp` to its `BidiClass` using a two-stage lookup table generated from Unicode 16.0 data. Any out-of-range code point (`cp >= 0x110000`) defaults to `BidiClass::L`, matching the default strong left-to-right class for unassigned or invalid values. Constant-time lookup with no allocations.

```cpp
BidiBracket char_bracket(u32 cp);
```

Binary-searches the Unicode `BidiBrackets` table for `cp` and returns its `BidiBracket` descriptor, or `{0, 0}` when `cp` is not a paired bracket. For closing brackets, `key` is the paired opening code point; both `U+2329` and `U+232A` fold their `key` to `0x3008` so canonically equivalent angle brackets match `U+3008` and `U+3009` in rule N0.

```cpp
u8 bidi_first_strong(const BidiClass* cls, u32 n);
```

Evaluates UAX #9 rules P2 and P3 over `cls[0, n)` to detect the paragraph's first strong character outside isolate spans. Matches `LRI`, `RLI`, and `FSI` against their closing `PDI` (stopping at paragraph separator `B` or an unmatched isolate initiator) using a temporary stack on `scratch()`. Returns `0` for `L`, `1` for `R` or `AL`, or `2` when no strong character is found (including `n == 0`).

```cpp
u8 bidi_resolve(const BidiClass* cls, const BidiBracket* brackets, u32 n, u8 para_level, u8* levels);
```

Runs UAX #9 rules X1 through I2 for a single paragraph `cls[0, n)`, writing resolved embedding levels to `levels[0, n)` and returning the resolved base paragraph level (`0` or `1`). Pass `0` for left-to-right, `1` for right-to-left, or `kBidiAuto` to infer from the text via rules P2 and P3 (defaulting to `0` when no strong character exists; explicit values are masked with `para_level & 1`). Pass `brackets` (one `BidiBracket` per character from `char_bracket`) to enable rule N0 paired-bracket resolution (up to 63 open brackets per isolating run sequence per BD16), or `nullptr` to skip bracket pairing. Characters removed by rule X9 (`LRE`, `LRO`, `RLE`, `RLO`, `PDF`, `BN`) receive `kBidiRemoved`. Uses `scratch()` for temporary buffers and handles `n == 0` safely.

```cpp
void bidi_line_levels(const BidiClass* cls, u32 from, u32 to, u8 para_level, u8* levels);
```

Applies UAX #9 rule L1 to one wrapped line slice `[from, to)` inside a paragraph, mutating `levels[from, to)` in place using the original unmodified `cls` array. Resets every segment separator (`S`) and paragraph separator (`B`), plus every contiguous run of whitespace (`WS`), isolate controls (`LRI`, `RLI`, `FSI`, `PDI`), and X9-removed controls immediately preceding `S`, `B`, or the line end `to`, to `para_level`. Characters removed by rule X9 are bridged across when scanning backward but keep `kBidiRemoved` in `levels`.

```cpp
u32 bidi_reorder(const u8* levels, u32 n, u32* order);
```

Applies UAX #9 rule L2 to character embedding levels `levels[0, n)`, writing the logical indices of visible characters in left-to-right visual order into `order` and returning the number of indices written (`<= n`). Entries equal to `kBidiRemoved` are skipped before reversing contiguous runs from the highest resolved level down to the lowest odd level. When no odd levels exist, visible indices remain in ascending logical order. Allocates a temporary level array on `scratch()`; `order` must have room for at least `n` entries.

Example (`visual_order.inc`):

```cpp
#include "text/bidi.h"

using namespace iw;
using namespace iw::text;

u32 example(u32 (&order)[3]) {
  const u32 letters[] = {0x05d0, '(', ')'};
  BidiClass classes[3];
  BidiBracket brackets[3];
  for (u32 i = 0; i < 3; ++i) {
    classes[i] = char_bidi_class(letters[i]);
    brackets[i] = char_bracket(letters[i]);
  }
  u8 levels[3];
  u8 base = bidi_first_strong(classes, 3);
  base = bidi_resolve(classes, brackets, 3, base == 2 ? kBidiAuto : base, levels);
  bidi_line_levels(classes, 0, 3, base, levels);
  return bidi_reorder(levels, 3, order);
}
```

Walks the full paragraph-to-line pipeline on `{0x05d0, '(', ')'}` (Hebrew letter Alef followed by parentheses): populates `classes` and `brackets` via `char_bidi_class` and `char_bracket`, queries `bidi_first_strong`, resolves levels with `bidi_resolve` (passing `kBidiAuto` when no strong character is found), runs `bidi_line_levels` on `[0, 3)`, and writes left-to-right visual indices into `order` with `bidi_reorder`, returning the `3` placed characters.

```cpp
u32 char_mirror(u32 cp);
```

Binary-searches the Unicode `BidiMirroring` table for `cp` and returns its `Bidi_Mirroring_Glyph` code point (for example `0x0029` for `0x0028` and vice versa), or `0` when `cp` has no mirrored glyph. Callers and text shapers apply this lookup for rule L4 on characters in odd (right-to-left) embedding levels.

```cpp
inline bool bidi_class_is_rtl_or_explicit(BidiClass c);
```

Inline fast-path predicate returning `true` when `c` is `R`, `AL`, `AN`, or any explicit formatting control (`LRE`, `LRO`, `RLE`, `RLO`, `PDF`, `LRI`, `RLI`, `FSI`, `PDI`). If every character in a left-to-right paragraph returns `false`, all characters resolve to level `0` and the caller can skip `bidi_resolve` and `bidi_reorder` completely.

```cpp
void bidi_reorder_runs(const u8* levels, u32 n, u32* order);
```

Applies UAX #9 rule L2 directly to `n` logical runs whose resolved embedding levels are `levels[0, n)`, writing the logical run indices in left-to-right visual order into `order[0, n)`. Unlike `bidi_reorder`, this function expects no `kBidiRemoved` entries and always places all `n` runs. Uses `scratch()` for its working copy of `levels`.

Example (`runs.inc`):

```cpp
#include "text/bidi.h"

using namespace iw;
using namespace iw::text;

void example(u32 (&order)[2]) {
  const u8 levels[] = {1, 2};
  bidi_reorder_runs(levels, 2, order);
}
bool needs_levels(u32 cp) { return bidi_class_is_rtl_or_explicit(char_bidi_class(cp)); }
u32 mirrored_or_self(u32 cp) { const u32 mirror = char_mirror(cp); return mirror ? mirror : cp; }
```

Demonstrates run-level reordering and the two per-character helpers: `example` calls `bidi_reorder_runs` on two runs with levels `{1, 2}` (an RTL run followed by an embedded LTR run), `needs_levels` checks whether `cp` requires full bidi resolution via `bidi_class_is_rtl_or_explicit(char_bidi_class(cp))`, and `mirrored_or_self` falls back to `cp` when `char_mirror(cp)` returns `0`.

```cpp
constexpr u8 kBidiMaxDepth = 125;
```

Maximum explicit embedding and isolate nesting depth (`125`) specified by UAX #9 (`max_depth`). Explicit embeddings, overrides, and isolates that would exceed level `125` are tracked as overflow counters in `bidi_resolve` rather than pushing onto the directional status stack.

```cpp
constexpr u8 kBidiAuto = 0xFE;
```

Sentinel `para_level` constant (`0xFE`) passed to `bidi_resolve` to infer the base paragraph level from the text via UAX #9 rules P2 and P3, falling back to level `0` (left-to-right) when no strong character appears outside isolates.

```cpp
constexpr u8 kBidiRemoved = 0xFF;
```

Sentinel level (`0xFF`) written by `bidi_resolve` into `levels[i]` for characters removed by UAX #9 rule X9 (`LRE`, `LRO`, `RLE`, `RLO`, `PDF`, and `BN`). `bidi_reorder` skips entries equal to `kBidiRemoved`, and higher-level text layout typically assigns them the preceding character's visual level because they draw no glyphs.

Example (`limits.inc`):

```cpp
#include "text/bidi.h"

using namespace iw;
using namespace iw::text;

bool example(u8 level) { return level != kBidiRemoved && level <= kBidiMaxDepth; }
constexpr u8 infer_direction = kBidiAuto;
```

Tests a resolved embedding `level` against `kBidiRemoved` and `kBidiMaxDepth` to confirm it is an active visible level within UAX #9 bounds, and binds `infer_direction` to `kBidiAuto` as a compile-time constant for automatic paragraph direction detection.
