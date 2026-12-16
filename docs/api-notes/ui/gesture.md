Pointer drag gesture hook and release-motion physics helpers in `namespace iw::ui`. Public signatures share `u8`, `u32`, `u64`, `f32`, and `f64` (`base/core.h`); `V2` and `Rect` (`base/math.h`); `Fn` (`base/fn.h`); `platform::PointerInfo` (`platform/platform.h`); `Element` and `Event` (`ui/dom.h`); and `Node` and `Site` (`ui/tree.h`).

`use_drag` manages threshold qualification (in the bound element's press-time local axes), press claiming, pointer capture, `Escape` cancellation, and 100 ms ring-buffer velocity estimation with zero per-drag allocations on the UI thread. Release motion is driven by standard CSS transitions (`ui/anim.h`) toward targets computed by `fling_distance`, `snap_index`, `rubber_band`, and `glide_ms`.

## DragAxis

Scoped `u8` enum (`Both`, `X`, `Y`) restricting which axes qualify a drag and appear in `DragInfo::offset` and `DragInfo::delta` (the inactive axis is zeroed in both fields, while `DragInfo::velocity` stays full 2D window-space velocity). For `X` or `Y`, if initial movement at the threshold goes farther across than along the allowed axis (`across > along`), the armed press resets to idle so orthogonal gestures such as scrolling can claim it.

## type_DragAxis.inc

Selects `DragAxis::Both` as a compile-time constant for unrestricted 2D pointer drags. Substitute `DragAxis::X` or `DragAxis::Y` when configuring `DragOptions::axis` on single-axis sliders, carousels, drawers, or swipe-to-dismiss rows so orthogonal scrolling stays unobstructed.

## DragInfo

Per-callback drag snapshot passed to `on_start`, `on_move`, and `on_end`: window logical positions `start` and `pos`; axis-masked `offset` (`pos - start`) and `delta` (since the previous callback); full 2D window-space `velocity` in px/s over up to `8` samples within the last `100 ms` (`{0, 0}` if `< 2` samples, `< 1 ms` elapsed, or `cancelled`); press-time border `box`; `press_time` and `time` in `time_ns` units; bound `Element* el` (cleared if retired during callback delivery); `cancelled` (`true` on `Escape`, `PointerCancel`, unmount, or mid-drag `disabled`); and latest `platform::PointerInfo pointer`.

## type_DragInfo.inc

Reads the initial press coordinate `value.start` (in window logical pixels) from a `const DragInfo& value` callback payload. Combine `start` with `pos`, `offset`, `box`, and `velocity` to map drags onto component state.

## DragOptions

Configuration passed to `use_drag` and refreshed on every render: `axis` (`DragAxis::Both`), `threshold` (`3` local px before starting; `<= 0` starts immediately on `PointerDown`), `disabled` (`false`; toggling `true` cancels any armed or active drag), optional `accept` predicate (`Fn<bool(const Event&)>` run on primary-button `PointerDown`; null accepts all), and lifecycle callbacks `on_start`, `on_move`, and `on_end`.

## type_DragOptions.inc

Passes a `const DragOptions& o` configuration directly into `use_drag(o)` inside a component render function, returning a `Drag` handle whose `dragging` flag and `bind(node)` method attach the gesture to the returned element tree.

## Drag

Handle returned by `use_drag` carrying internal state and `bool dragging = false`. `dragging` is `true` only while `!o.disabled` and a drag has started; components typically disable CSS transitions while `dragging` is `true` and re-enable them on release so post-release snapping animates smoothly.

## Drag::bind

Attaches the gesture's `EventType::PointerDown` and `EventType::PointerMove` handlers to element node `n` and returns `n` for fluent chaining. Pointer release and cancellation are routed automatically through press ownership and capture (even if a listener stops propagation), and a capture-phase document `KeyDown` listener handles `Escape` while a drag is active.

## type_Drag.inc

Attaches a `Drag` handle to element `Node* n` via `self.bind(n)` and returns the same `Node*` so additional attributes, classes, or child nodes can be chained cleanly.

## use_drag

Component hook registering a pointer drag gesture at `site` (`Site` from `ui/tree.h`, defaulted to the call site). Stores a `StateHandle<bool>` and internal ref-counted drag state, updates `DragOptions` every render so callbacks always see fresh state, cancels armed or active drags via `use_layout_effect` when `o.disabled` becomes `true`, and returns a `Drag` handle. Each drag tracks one pointer at a time (primary mouse button, touch contact, or pen tip) and declines presses on elements with non-invertible transforms.

## kDecelerationNormal

Default exponential per-millisecond deceleration rate (`0.998f`) passed to `fling_distance`, modeling standard momentum scrolling where speed decays by `0.2%` per millisecond (`fling_distance(v)` equals `0.499 * v`, so a `1000 px/s` throw travels `499 px`).

## kDecelerationNormal.inc

Returns the `kDecelerationNormal` constant (`0.998f`), the default per-millisecond exponential deceleration rate used by `fling_distance` when computing standard momentum throw distances from a pointer's release velocity.

## kDecelerationFast

Faster exponential per-millisecond deceleration rate (`0.99f`) for `fling_distance`, where speed decays by `1%` per millisecond (`fling_distance(v, kDecelerationFast)` equals `0.099 * v`) so paged carousels and drawers settle over shorter distances.

## kDecelerationFast.inc

Returns the `kDecelerationFast` constant (`0.99f`), suitable for passing as the `rate` argument to `fling_distance` when tight, short-travel deceleration is desired for paged carousels, drawers, or dismissible cards.

## fling_distance

Computes the signed total travel distance in pixels for an exponential fling starting at `velocity` (px/s) with per-millisecond deceleration `rate` (`kDecelerationNormal` default): `velocity / 1000.f * rate / (1.f - rate)`. Callers should pass `0 < rate < 1` (passing `rate = 1.f` divides by zero).

## fling_distance.inc

Calls `fling_distance(1.f)` with the default `kDecelerationNormal` rate to compute the projected stopping distance in pixels; pass `d.velocity.x` or `d.velocity.y` from `on_end` to find the momentum landing position.

## snap_index

Linearly scans `points[0..n-1]` and returns the `u32` index whose value minimizes `fabsf(points[i] - value)`. Ties preserve the earliest matching index (strict `<` comparison). Requires `n > 0` and a valid non-null `points` pointer.

## snap_index.inc

Finds the index in `points` nearest to `1.f` across `1` candidate via `snap_index(1.f, points, 1)`. Combine with `offset + fling_distance(velocity)` in `on_end` to choose a paged carousel or drawer snap target.

## rubber_band

Applies asymptotic resistance when `value` overshoots `[lo, hi]`: returns `value` inside `[lo, hi]`, clamps to `[lo, hi]` when `dimension <= 0`, and otherwise maps overshoot `over` through `(1 - 1 / (over * c / dimension + 1)) * dimension` (`c = 0.55f` default) so displacement approaches `dimension` asymptotically without ever exceeding it.

## rubber_band.inc

Evaluates `rubber_band(1.f, 1.f, 1.f, 1.f)` with the default resistance constant `0.55f`, returning `1.f` because `value` lies within `[1.f, 1.f]`. Pass a view's width or height as `dimension` to soften over-drag past content edges.

## glide_ms

Computes a transition duration in milliseconds clamped to `[min_ms, max_ms]` (`150`..`600` ms default) so a cubic-bezier easing curve with initial slope `slope` (`y1 / x1`, defaulting to `0.72f / 0.32f` for `cubic-bezier(0.32, 0.72, 0, 1)`) begins moving at `velocity` across `distance`: `clamp(slope * |distance| / |velocity| * 1000.0, min_ms, max_ms)`. Returns `min_ms` immediately when `|velocity| < 1` px/s or `|distance| < 0.5f` px.

## glide_ms.inc

Computes a release-transition duration via `glide_ms(1.f, 1.f)` using the default `[150, 600]` ms bounds and `0.72f / 0.32f` curve slope so post-drag transitions match the pointer's release speed without a velocity discontinuity.
