# `text/color_run.h`

Compact 20-byte inline text-style runs for coloring, decorating, and switching font faces or script positions on UTF-8 byte ranges within a single text node or layout.

`text/color_run.h` separates paint-only attributes (`light`, `dark`, `oblique`, `underline`, `strike`) from shaping attributes (`weight`, `italic`, `family`, `position`). Changing only paint fields triggers a repaint without re-shaping or re-wrapping; changing any font field re-runs layout. Runs must be sorted by `from`, nonoverlapping, nonempty (`from < to`), and within the text's UTF-8 byte length; uncovered gaps inherit the element's color and font.

Public signatures share `u32` (`base/core.h`) and `Color` (`base/math.h`, via `base/base.h`); examples also construct `Color` values with `rgb` (`base/math.h`, via `base/base.h`).

```cpp
enum class RunFamily : u32 {
  Element, Sans, Serif, Mono
};
```

Scoped `u32` enum selecting the font family role for a `ColorRun` (`2`-bit bitfield). `RunFamily::Element` (`0`) keeps the text element's resolved family, while `RunFamily::Sans` (`1`), `RunFamily::Serif` (`2`), and `RunFamily::Mono` (`3`) override the run to the active theme's sans, serif, or monospace family (matching the `font-sans`, `font-serif`, and `font-mono` utility classes). Because changing `family` swaps font faces and glyph metrics, any non-`Element` value triggers text re-shaping.

Example (`type_RunFamily.inc`):

```cpp
#include "text/color_run.h"

using namespace iw;
using namespace iw::text;

// "printf" in "Use printf here": the theme's code font, in the element's color.
constexpr ColorRun example = {.from = 4, .to = 10, .family = RunFamily::Mono};
```

Builds a `constexpr ColorRun` spanning UTF-8 byte range `[4, 10)` (`"printf"` in `"Use printf here"`) with `family = RunFamily::Mono`. Leaving `light`, `dark`, and decoration bits zero keeps the enclosing element's text color while switching only the font face to the theme's monospace family.

```cpp
enum class RunPosition : u32 {
  Baseline, Sub, Super
};
```

Scoped `u32` enum selecting baseline placement and script scaling for a `ColorRun` (`2`-bit bitfield): `RunPosition::Baseline` (`0`, normal baseline), `RunPosition::Sub` (`1`, subscript), or `RunPosition::Super` (`2`, superscript). For `Sub` and `Super`, text layout reads the primary face's OS/2 subscript or superscript size and offset when size is in `[0.5, 0.9]` em and offset is in `(0, 0.6]` em, otherwise scaling to `0.7` em and shifting down `0.15` em (`Sub`) or up `0.35` em (`Super`). Out-of-range bit values (`3`) fall back to baseline in layout and are rejected by debug `txt` validation.

Example (`type_RunPosition.inc`):

```cpp
#include "text/color_run.h"

using namespace iw;
using namespace iw::text;

// The 2 in "H2O": smaller, below the baseline.
constexpr ColorRun example = {.from = 1, .to = 2, .position = RunPosition::Sub};
```

Builds a `constexpr ColorRun` spanning byte range `[1, 2)` (the `'2'` in `"H2O"`) with `position = RunPosition::Sub`, drawing the digit at subscript scale below the baseline while inheriting the element's family, weight, and color.

```cpp
constexpr u32 kRunBolder = 1023;
```

Sentinel weight constant (`1023`) for `ColorRun::weight` that selects one bolder weight step relative to the enclosing element's weight, following CSS `bolder` thresholds: element weights below `350` resolve to `400`, weights below `550` resolve to `700`, weights below `900` resolve to `900`, and weights `900` and above stay unchanged.

Example (`kRunBolder.inc`):

```cpp
#include "text/color_run.h"

using namespace iw;
using namespace iw::text;

// "Note" in "Note: saved": one weight step bolder than the element (400 gives 700).
constexpr ColorRun example = {.from = 0, .to = 4, .weight = kRunBolder};
```

Builds a `constexpr ColorRun` over byte range `[0, 4)` (`"Note"` in `"Note: saved"`) with `weight = kRunBolder`. Using `kRunBolder` instead of a fixed numeric weight keeps the bold contrast relative to the parent element's weight (for example mapping `400` to `700` and `600` to `900`).

```cpp
struct ColorRun {
  u32 from, to;
  Color light, dark;
  u32 oblique : 1 = 0;
  u32 underline : 1 = 0;
  u32 strike : 1 = 0;
  u32 italic : 1 = 0;
  RunPosition position : 2 = RunPosition::Baseline;
  RunFamily family : 2 = RunFamily::Element;
  u32 weight : 10 = 0;
  u32 reserved : 14 = 0;
};
```

Fixed-size 20-byte (`static_assert(sizeof(ColorRun) == 20)`) inline style span over half-open UTF-8 byte range `[from, to)`. `light` and `dark` are theme-aware `Color` overrides: a transparent `light` (`light.a == 0`) inherits the element's text color, and a transparent `dark` (`dark.a == 0`) reuses `light` in dark mode too. Paint bitfields are `oblique` (synthetic slant without altering advances or line breaks), `underline`, and `strike` (drawn using the element's decoration thickness and vertical offset so lines stay unbroken across inline family changes, colored with the run's color or the element's decoration color). Font bitfields are `italic` (OR'd with the element's italic flag, so `0` inherits rather than clearing italic), `position` (`RunPosition`, 2 bits), `family` (`RunFamily`, 2 bits), and `weight` (10 bits: `0` inherits the element's weight, `1..1000` sets an explicit weight, or `kRunBolder`). `reserved` (14 bits) must stay `0`. In debug builds (`IW_DEBUG`), `txt` logs and falls back to plain text if any run is empty (`from >= to`), out of bounds, unsorted, overlapping, uses an invalid `weight` or `position`, or sets `reserved` bits (an empty `Slice<const ColorRun>` falls back to plain text without logging).

Example (`type_ColorRun.inc`):

```cpp
#include "text/color_run.h"

using namespace iw;
using namespace iw::text;

// "Use printf for H2O, not the old deadline": the code font, a subscript, bold, and a gray line
// through "old deadline". Pass the array as a Slice<const ColorRun> to txt or text_layout_set.
constexpr ColorRun example[] = {
    {.from = 4, .to = 10, .family = RunFamily::Mono},
    {.from = 16, .to = 17, .position = RunPosition::Sub},
    {.from = 20, .to = 23, .weight = 700},
    {.from = 28, .to = 40, .light = rgb(0x808080), .strike = 1},
};
```

Defines a sorted, nonoverlapping four-run `constexpr ColorRun` array for `"Use printf for H2O, not the old deadline"`: bytes `[4, 10)` (`"printf"`) in `RunFamily::Mono`, `[16, 17)` (`"2"`) as `RunPosition::Sub`, `[20, 23)` (`"not"`) at weight `700`, and `[28, 40)` (`"old deadline"`) in gray (`rgb(0x808080)`) with `strike = 1`. Pass `{example, IW_COUNT(example)}` as a `Slice<const ColorRun>` to `txt`, `text_layout_set`, or `text_block_set`.
