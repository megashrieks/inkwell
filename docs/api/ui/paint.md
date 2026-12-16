# `ui/paint.h`

Paint telemetry, window-space element geometry and inverse coordinate transforms, scroll bounds, scrollbar overview markers and custom rail painters, and reverse-paint-order hit testing in `namespace iw::ui`. Public signatures share `u8`, `u32`, `u64`, `f32`, and `f64` (`base/core.h`); `V2`, `Rect`, and `Color` (`base/math.h`, via `base/base.h`); `Slice` (`base/array.h`); `Fn` (`base/fn.h`); `gfx::Xform` (`gfx/path.h`, via `gpu/gpu.h`); `gpu::DrawList` (`gpu/gpu.h`); `Document` and `Element` (`ui/dom.h`); and `Style` and `ScrollbarState` (`ui/style.h`).

Examples also use `IW_COUNT` (`base/core.h`), `rgb` (`base/math.h`), and the `ScrollbarActive` enumerator of `ScrollbarState` (`ui/style.h`). Paint follows CSS 2.2 Appendix E stacking-context order with incremental per-element ink caches (`PaintCache`), so moving or scrolling an ancestor avoids re-measuring descendants and hit testing walks the exact inverse of painted visibility.

```cpp
struct PaintStats {
  u32 damage_rects = 0;
  u64 damage_px = 0;
  u64 moved_px = 0;
  bool full = false;
  u32 updated = 0;
  u32 deferred = 0;
  u32 visited = 0;
  u32 quads = 0;
  f64 update_ms = 0;
  f64 emit_ms = 0;
  u64 wake_at = 0;
};
```

Per-frame telemetry returned by `paint()`: `damage_rects` (count of merged device-pixel rects in `dl->damage`; `0` means nothing changed and presentation can be skipped), `damage_px` (damaged device pixels), `moved_px` (device pixels moved by `dl->move` during pixel-scrolling optimization instead of redrawn), `full` (whether the entire viewport was damaged), `updated` (elements whose paint caches recomputed), `deferred` (dirty off-screen subtrees kept stale until walked), `visited` (elements inspected during emission), `quads` (quads emitted), `update_ms` and `emit_ms` (dirty-walk and emit durations in milliseconds, or `0` when `PaintContext::stage_times` is `false`), and `wake_at` (`time_ns` for the next timed frame such as hiding an overlay scrollbar, or `0` if none).

Example (`type_PaintStats.inc`):

```cpp
#include "ui/paint.h"

using namespace iw;
using namespace iw::ui;

auto example(const PaintStats& value) { return value.damage_rects; }
```

Reads `value.damage_rects` from a `const PaintStats& value` frame report to check whether any device-pixel region changed; a zero count lets callers skip submitting and presenting the frame while non-zero counts accompany `damage_px` and `quads`.

```cpp
struct ElementBox {
  Rect border;
  Rect padding;
};
```

Window-space geometry of an element in logical pixels, computed along CSS containing frames with ancestor scroll offsets, sticky offsets, anchored `Element::offset`, and transforms applied: `border` is the border box and `padding` is the padding box (the scrollport of a scroll container). In `ui/paint.h`, `ElementBox` also provides `clip` (rectangular intersection of ancestor overflow clips, unbounded when none apply) and `transformed` (`true` when a scale, rotation, or skew applies, making `border` and `padding` axis-aligned bounds of the transformed boxes).

Example (`type_ElementBox.inc`):

```cpp
#include "ui/paint.h"

using namespace iw;
using namespace iw::ui;

auto example(const ElementBox& value) { return value.border; }
```

Reads `value.border` from a `const ElementBox& value` result to obtain the element's window-space border rectangle in logical pixels for overlay anchoring, tooltip placement, or hit-region diagnostics.

```cpp
ElementBox element_box(const Element* el, const Document* doc = nullptr);
```

Computes the logical-pixel `ElementBox` of `el` in window coordinates by walking `el`'s ancestor chain using the same containing-frame, scroll, sticky, and transform rules as `paint()`. Pass optional `doc` so sticky elements outside scroll containers resolve against `doc->viewport`. Returns a zero-initialized `ElementBox{}` when `el` is null or any element along its ancestor path lacks a resolved `style`.

Example (`element_box.inc`):

```cpp
#include "ui/paint.h"

using namespace iw;
using namespace iw::ui;

auto example(const Element* el) {
  return element_box(el);
}
```

Queries `element_box(el)` with the default null `doc` argument to retrieve `el`'s window-space border and padding rectangles in logical pixels when viewport-level sticky bounds are unnecessary for the queried element.

```cpp
struct ElementSpace {
  gfx::Xform to_window, to_local;
  bool ok = false;
};
```

Bidirectional affine mapping between an element's untransformed border-box origin and window logical pixels: `gfx::Xform to_window` maps local points to window coordinates, `gfx::Xform to_local` maps window points back into local coordinates, and `bool ok = false` reports whether both matrices are valid. Check `ok` before calling `gfx::apply` (points) or `gfx::apply_vector` (displacements and velocities).

Example (`type_ElementSpace.inc`):

```cpp
#include "ui/paint.h"

using namespace iw;
using namespace iw::ui;

auto example(const ElementSpace& value) { return value.to_local; }
```

Reads `value.to_local` from a `const ElementSpace& value` transform pair to map window-space pointer coordinates or drag deltas back into an element's local coordinate frame after confirming `value.ok` is `true`.

```cpp
ElementSpace element_space(const Element* el, const Document* doc = nullptr);
```

Computes the `ElementSpace` mapping for `el` (with optional `doc` providing the viewport for top-level sticky elements), incorporating ancestor scroll offsets, sticky offsets, `Element::offset`, and 2D transforms. Returns `ok = false` if `el` is null, any ancestor lacks a resolved `style`, or the composed transform is singular (non-invertible).

Example (`element_space.inc`):

```cpp
#include "ui/paint.h"

using namespace iw;
using namespace iw::ui;

auto example(const Element* el) {
  return element_space(el);
}
```

Calls `element_space(el)` to obtain both forward (`to_window`) and inverse (`to_local`) affine matrices for `el`, letting callers convert pointer positions or gesture vectors across scaled, rotated, or skewed subtrees.

```cpp
inline bool element_local_point(const Element* el, const Document* doc, V2 window, V2* local);
```

Inline helper that computes `element_space(el, doc)` and, when `space.ok` is `true`, writes `gfx::apply(space.to_local, window)` into `*local` and returns `true`. When `el` is null, unstyled, or under a singular transform, returns `false` without modifying `*local` (expects non-null `local` when mapping succeeds).

Example (`element_local_point.inc`):

```cpp
#include "ui/paint.h"

using namespace iw;
using namespace iw::ui;

auto example(const Element* el, const Document* doc, V2 window, V2* local) {
  return element_local_point(el, doc, window, local);
}
```

Maps a window-space logical point `window` into `el`'s untransformed border-box coordinate space via `element_local_point(el, doc, window, local)`, returning `false` without touching `*local` if the transform has no inverse.

```cpp
bool user_scrollable(const Style* s, u32 axis);
```

Returns `true` when non-null `s` permits user-initiated scrolling (mouse wheel and scrollbars) along `axis` (`0` for horizontal `overflow_x`, non-zero such as `1` for vertical `overflow_y`): `Overflow::Scroll` or `Overflow::Auto`. Returns `false` for `Overflow::Visible`, `Overflow::Hidden` (programmatically scrollable via `is_scroll_container` in `ui/layout.h`, but not user-scrollable), and `Overflow::Clip`.

Example (`user_scrollable.inc`):

```cpp
#include "ui/paint.h"

using namespace iw;
using namespace iw::ui;

auto example(const Style* s) {
  return user_scrollable(s, 1);
}
```

Calls `user_scrollable(s, 1)` to test whether style `s` allows wheel and scrollbar interaction along the vertical axis (`axis == 1`, returning `true` for `Overflow::Scroll` or `Overflow::Auto` and `false` for `Overflow::Hidden`).

```cpp
V2 scroll_max(const Element* el);
```

Returns the largest valid scroll offset `{max_x, max_y}` in logical pixels for non-null `el` (which must have a resolved `el->style`): for each axis where `overflow_scrolls` holds (`Overflow::Auto`, `Overflow::Scroll`, or `Overflow::Hidden`), `max(0.f, el->scroll_size() - scrollport_size)`, and `0.f` otherwise.

Example (`scroll_max.inc`):

```cpp
#include "ui/paint.h"

using namespace iw;
using namespace iw::ui;

auto example(const Element* el) {
  return scroll_max(el);
}
```

Queries `scroll_max(el)` to retrieve the maximum horizontal and vertical scroll offsets (`V2`) derived from `el`'s laid-out `scroll_size` minus its padding-box scrollport, clamped to at least `0` per scrollable axis.

```cpp
struct ScrollbarMarker {
  f32 offset = 0;
  f32 length = 0;
  Color color;
};
```

Overview band drawn across a scroll container's visible track (over the track, under the thumb, clipped to the track's rounded shape): `offset` and `length` are logical pixels into the scrolled content along the rail's axis, mapped across `max(scroll_size, scrollport)` to track length with each painted band clamped to at least `2` logical px and `1` device px. `color` sets the band fill; fully transparent markers paint nothing and ignore clicks.

```cpp
enum class ScrollbarMarkerPress : u8 {
  Track, Jump
};
```

Scoped `u8` enum choosing how a primary press on a visible `ScrollbarMarker` band outside the thumb behaves: `Track` treats the press as a normal scrollbar track click (thumb jumps and begins dragging), while `Jump` scrolls the marker's range midpoint to the center of the scrollport once with no drag and no `PointerDown`, `PointerUp`, or `Click` events.

```cpp
void scrollbar_markers(Document* doc, Element* el, u32 axis, Slice<const ScrollbarMarker> markers,
                       ScrollbarMarkerPress press = ScrollbarMarkerPress::Track);
```

Replaces the overview markers on `el`'s scrollbar rail in `axis` (`0` horizontal, `1` vertical) with a copy of `markers` and press policy `press` (default `ScrollbarMarkerPress::Track`); an empty slice clears markers and frees their storage. Requires non-null `doc` and `el`, `axis < 2`, and `markers.len < 0xFFFFFFFFu`. Overlapping markers draw and accept presses in slice order (later wins). Damages `el->painted`, marks `el` `DirtyPaint`, and releases automatically in `paint_release`. Calls from inside a `ScrollbarPainters` callback are ignored (and calls on non-scroll-containers are kept until scrollable), both counted in `detail::g_scrollbar_hook_misuses` and logged once in debug builds.

Example (`scrollbar_markers.inc`):

```cpp
#include "ui/paint.h"

using namespace iw;
using namespace iw::ui;

void example(Document* doc, Element* list) {
  ScrollbarMarker errors[] = {{.offset = 1200, .length = 18, .color = rgb(0xE5484D)}};
  scrollbar_markers(doc, list, 1, {errors, IW_COUNT(errors)}, ScrollbarMarkerPress::Jump);
}
```

Attaches a single red (`rgb(0xE5484D)`) `18` px vertical marker at content offset `1200` on `list` using `ScrollbarMarkerPress::Jump`, so clicking the band centers that line in the scrollport without starting a drag.

```cpp
struct ScrollbarPartPaint {
  gpu::DrawList* dl;
  Element* el;
  u32 axis;
  Rect rect;
  Rect track;
  Color color;
  f32 radius;
  f32 scale;
  f32 opacity;
  ScrollbarState state;
};
```

Geometry and state passed to custom `ScrollbarPainters` callbacks: `dl` (`gpu::DrawList*`), `el`, `axis` (`0` horizontal, `1` vertical), device-pixel snapped `rect` (this part) and `track` (axis track, equal to `rect` when painting the track), default `color` for `state` already faded by `opacity` (possibly transparent), device-pixel `radius`, `scale` (device px per logical px), inherited `opacity`, and `state` (`ScrollbarNormal`, `ScrollbarHovered`, or `ScrollbarActive`). The built-in paint equivalent is `p.dl->rounded(p.rect, p.color, p.radius)`.

```cpp
struct ScrollbarPainters {
  Fn<void(const ScrollbarPartPaint&)> track;
  Fn<void(const ScrollbarPartPaint&)> thumb;
};
```

Pair of optional `Fn<void(const ScrollbarPartPaint&)>` callbacks (`track` and `thumb`) for custom scrollbar rendering. Setting a callback replaces that part's default quad and invokes it whenever the part repaints, even if `p.color` is transparent; leaving a callback null keeps default rendering. `p.dl->clip` is pre-configured for the part's clip, callbacks must draw only inside `p.rect` into `p.dl` without mutating the DOM, styles, or `scrollbar_*` hooks, and hit testing keeps the default track/thumb geometry.

```cpp
void scrollbar_painters(Document* doc, Element* el, ScrollbarPainters painters);
```

Installs custom `painters` for `el` in `doc` (requiring non-null `doc` and `el`; passing both `track` and `thumb` null clears them). Shares `scrollbar_markers`'s damage, `DirtyPaint`, `paint_release` lifetime, and misuse handling (re-entrant calls during part painting are ignored, non-scroll-container calls are retained, and the first misuse logs in debug builds).

Example (`scrollbar_painters.inc`):

```cpp
#include "ui/paint.h"

using namespace iw;
using namespace iw::ui;

void example(Document* doc, Element* list) {
  scrollbar_painters(doc, list, {.thumb = [](const ScrollbarPartPaint& p) {
    p.dl->rounded(p.rect, p.state == ScrollbarActive ? rgb(0x3E63DD) : p.color, p.radius);
  }});
}
```

Installs a custom `thumb` painter on `list` via `scrollbar_painters` that highlights the dragged thumb (`p.state == ScrollbarActive`) in blue (`rgb(0x3E63DD)`) while delegating non-active states to `p.color` and leaving the track with default rendering.

```cpp
struct HitResult {
  Element* el = nullptr;
  Element* scrollbar = nullptr;
  u32 axis = 0;
};
```

Result of `hit_test`: `Element* el = nullptr` is the topmost element at the queried point (`nullptr` if none), `Element* scrollbar = nullptr` names the scroll container whose overlay scrollbar rail was hit (if any), and `u32 axis = 0` identifies that rail's axis (`0` horizontal, `1` vertical).

Example (`type_HitResult.inc`):

```cpp
#include "ui/paint.h"

using namespace iw;
using namespace iw::ui;

auto example(const HitResult& value) { return value.el; }
```

Reads `value.el` from a `const HitResult& value` structure to obtain the topmost hit `Element*` (or `nullptr` if nothing hit), typically paired with `value.scrollbar` and `value.axis` when routing pointer input.

```cpp
HitResult hit_test(Document* doc, V2 pos, u64 now = 0);
```

Finds the topmost element at window logical point `pos` in non-null `doc` (returning `{}` if `doc->root` is null) by walking reverse paint order. Honors `pointer-events: none`, `StateInert` subtrees, `visibility`, `clip_all`, rounded overflow clips (circular-arc approximation), scroll offsets, and inverse 2D transforms, while still hitting `opacity: 0` elements per CSS. When no descendant hits, a visible non-inert root with pointer events enabled covers `[0, doc->viewport]`. Prunes subtrees via cached paint bounds, caches clean hits at the anchored resting pointer and its alternating point, and checks scroll-only overlay rail expiry against `now` (or the last paint timestamp when `now == 0`).

Example (`hit_test.inc`):

```cpp
#include "ui/paint.h"

using namespace iw;
using namespace iw::ui;

auto example(Document* doc, V2 pos) {
  return hit_test(doc, pos);
}
```

Queries `hit_test(doc, pos)` with default `now = 0` (using the last paint timestamp for overlay scrollbar expiry) to resolve which element or scrollbar rail lies under window point `pos`.
