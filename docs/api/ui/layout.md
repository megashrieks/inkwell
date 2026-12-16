# `ui/layout.h`

Intrinsic text-measurement width sentinels, cumulative layout telemetry counters, and scroll-container classification in `namespace iw::ui`. Public signatures share `f32` and `u64` (`base/core.h`) and `LayoutStyle` (`ui/style.h`).

Layout is non-reentrant and runs on the UI thread, writing each element's border box (`rect`, relative to its parent's border box), first `baseline`, and scroll-container `scroll_size` and clamped `scroll` offset while marking geometry changes `DirtyPaint`.

```cpp
f32 const kMinContent;
```

Sentinel `f32` width (`-1`) passed to `LayoutContext::measure_text(Element* el, f32 width)` instead of a definite non-negative width (`>= 0`). Requests the narrowest content width without overflow (the longest unbreakable run, taking every soft break opportunity). Intrinsic sizing passes for flex, grid, table, and `min-content` boxes query this width and cache its deterministic result.

Example (`kMinContent.inc`):

```cpp
#include "ui/layout.h"

using namespace iw;
using namespace iw::ui;

auto example() { return kMinContent; }
```

Returns the `kMinContent` (`-1`) sentinel for use when invoking or testing a `LayoutContext::measure_text` callback to compute an element's narrowest non-overflowing inline width without specifying a concrete pixel constraint.

```cpp
f32 const kMaxContent;
```

Sentinel `f32` width (`-2`) passed to `LayoutContext::measure_text(Element* el, f32 width)` instead of a definite non-negative width (`>= 0`). Requests the unconstrained single-paragraph content width without soft wrapping (honoring only explicit forced line breaks). Used by `max-content`, `fit-content`, flex, grid, table, and `field-sizing: content` input sizing; results must be deterministic for caching.

Example (`kMaxContent.inc`):

```cpp
#include "ui/layout.h"

using namespace iw;
using namespace iw::ui;

auto example() { return kMaxContent; }
```

Returns the `kMaxContent` (`-2`) sentinel for use when invoking or testing a `LayoutContext::measure_text` callback to compute an element's unwrapped natural inline width before line wrapping applies.

```cpp
struct LayoutStats {
  u64 visits = 0;
  u64 runs = 0;
  u64 hits = 0;
  u64 intrinsic_hits = 0, intrinsic_misses = 0;
  u64 text_measures = 0;
  u64 table_models = 0;
  u64 caches = 0;
  u64 markers = 0;
  u64 list_numberings = 0;
  u64 list_item_scans = 0;
};
```

Cumulative `u64` work counters accumulated across `layout()` passes (all zero-initialized; reset before a call to measure one pass): `visits` (element layout requests including cache hits), `runs` (cache-miss solves positioning children), `hits` (cache hits), `intrinsic_hits` and `intrinsic_misses` (min/max-content inline-size queries), `text_measures` (`measure_text` calls), `table_models` (full table grid builds), `caches` (`LayoutCache` allocations, steady-state zero), `markers` (list marker boxes built for `display: list-item`), `list_numberings` (parents numbering list items), and `list_item_scans` (children scanned while numbering, linear in list length and `2 * n` for reversed lists). `ui/layout.h` also records `query_width_changes` for container-query containers whose settled content width changed.

Example (`type_LayoutStats.inc`):

```cpp
#include "ui/layout.h"

using namespace iw;
using namespace iw::ui;

auto example(const LayoutStats& value) { return value.visits; }
```

Reads `value.visits` from a `const LayoutStats& value` counter struct to inspect total element layout visits, typically compared against `value.hits` and `value.runs` after a layout pass to verify incremental cache reuse.

```cpp
bool is_scroll_container(const LayoutStyle& s);
```

Returns `true` when `s.overflow_x` or `s.overflow_y` is `Overflow::Hidden`, `Overflow::Scroll`, or `Overflow::Auto`, and `false` when both axes are `Overflow::Visible` or `Overflow::Clip`. Scroll containers compute `scroll_size` and clamp `scroll` to `[0, scroll_size - scrollport]`; unlike `Overflow::Clip`, `Overflow::Hidden` still allows programmatic scrolling. For wheel and scrollbar eligibility (`Overflow::Scroll` or `Overflow::Auto` per axis), check `user_scrollable` in `ui/paint.h`.

Example (`is_scroll_container.inc`):

```cpp
#include "ui/layout.h"

using namespace iw;
using namespace iw::ui;

auto example(const LayoutStyle& s) {
  return is_scroll_container(s);
}
```

Calls `is_scroll_container(s)` on a `const LayoutStyle& s` to determine whether the element establishes a scroll container (`Overflow::Hidden`, `Overflow::Scroll`, or `Overflow::Auto` on either axis) and therefore tracks `scroll_size` and `scroll`.
