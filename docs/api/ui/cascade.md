# `ui/cascade.h`

Incremental CSS style cascade option and statistics types in `namespace iw::ui`. Public signatures share `u32` (`base/core.h`), `Fn` (`base/fn.h`), `Element` (`ui/dom.h`), and `Style` (`ui/style.h`).

`ui/cascade.h` exposes the configuration inputs (`MediaPrefs`, `ResolveOptions`) and per-pass telemetry (`ResolveStats`) for the style resolution pass (`resolve_styles`), which computes interned `Style` snapshots from native tag resets, utility class rules, inheritance, CSS custom properties, viewport units, media preferences, and container queries on the UI thread.

```cpp
struct MediaPrefs {
  bool reduced_motion = false;
  bool coarse_pointer = false;
};
```

Non-viewport media-query preference flags evaluated during style resolution: `bool reduced_motion = false` (matches `prefers-reduced-motion: reduce` / `motion-reduce:` and `motion-safe:` variants) and `bool coarse_pointer = false` (matches `pointer: coarse` touch-input variants). Changing either flag between passes sets the media recheck bit so only elements with media-dependent rules (`StyleFlagDepMedia`) re-resolve.

Example (`type_MediaPrefs.inc`):

```cpp
#include "ui/cascade.h"

using namespace iw;
using namespace iw::ui;

auto example(const MediaPrefs& value) { return value.reduced_motion; }
```

Reads the `reduced_motion` flag from a `const MediaPrefs& value` configuration snapshot (`false` by default). Applications typically populate `MediaPrefs` from `platform::system_theme().reduced_motion` and touch-pointer state before resolving styles.

```cpp
struct ResolveOptions {
  MediaPrefs media;
  bool recheck_containers = false;
  Fn<void(Element* el, const Style* old)> changed;
};
```

Per-pass configuration passed to `resolve_styles`: `MediaPrefs media` (active motion and pointer media flags), `bool recheck_containers = false` (forces container-query dependent descendants to re-evaluate after layout settles), and `Fn<void(Element* el, const Style* old)> changed`. The `changed` callback fires once `el` has its new computed style whenever `el`'s computed `Style*` pointer changes (`old` is `nullptr` on first resolution and stays valid for the duration of the callback; not invoked for pseudo-element-only changes). Parents are reported before children, and `:has()` second-pass invalidations may invoke `changed` again for the same element; animation hooks may replace `el->style` with an animated style inside `changed`.

Example (`type_ResolveOptions.inc`):

```cpp
#include "ui/cascade.h"

using namespace iw;
using namespace iw::ui;

auto example(const ResolveOptions& value) { return value.media; }
```

Extracts the nested `MediaPrefs` struct from a `const ResolveOptions& value` configuration via `value.media`. Combine `media` with `recheck_containers` and a `changed` callback when driving style resolution and animation hooks directly.

```cpp
struct ResolveStats {
  u32 visited = 0;
  u32 resolved = 0;
  u32 computed = 0;
  u32 changed = 0;
  u32 layout_changed = 0;
  u32 hit_changed = 0;
  u32 place_changed = 0;
  u32 passes = 0;
  u32 has_scans = 0;
};
```

Per-resolution performance counters populated by `resolve_styles` (all `u32`, zero-initialized): `visited` (elements reached by the incremental walk), `resolved` (elements whose rules were matched), `computed` (resolution-cache misses that computed a style), `changed` (elements whose computed `Style*` or pseudo-element styles changed), `layout_changed` (changes affecting layout inputs, text metrics, anonymous grids, or pseudo-element layout), `hit_changed` (layout, pseudo-style, or hit-test input changes), `place_changed` (subset of `hit_changed` where paint placement such as position, transform, or stacking changed), `passes` (walk iterations, exceeding `1` when `:has()` invalidates ancestors), and `has_scans` (`:has()` subtree evaluations not answered from cached bits).

Example (`type_ResolveStats.inc`):

```cpp
#include "ui/cascade.h"

using namespace iw;
using namespace iw::ui;

auto example(const ResolveStats& value) { return value.visited; }
```

Reads `value.visited` from a `const ResolveStats& value` telemetry snapshot to measure how many elements the incremental style walk touched compared with total document size or `resolved`/`computed` counts.
