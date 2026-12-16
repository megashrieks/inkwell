Two-dimensional vectors (`V2`, `V2i`), half-open axis-aligned rectangles (`Rect`, `RectI`), and straight 8-bit RGBA colors (`Color`).

`base/math.h` defines the lightweight geometry and color value types shared across layout, painting, text, and platform events. Both `Rect` and `RectI` store half-open min/max corners `[x0, x1) x [y0, y1)` where `x1` and `y1` are exclusive, and treat any rectangle where `!(x0 < x1 && y0 < y1)` (including `NaN` edges on `Rect`) as empty. `Color` stores four straight (non-premultiplied) 8-bit channels `{r, g, b, a}` defaulting to transparent black. All types are trivially copyable value structs with zero heap allocation and O(1) inline operations.

Public signatures share `f32`, `i32`, `i64`, `u8`, `u32`, and `IW_INLINE` (`base/core.h`).

## V2

Two-component single-precision floating-point vector `{f32 x = 0, y = 0}` used for positions, sizes, scroll offsets, and deltas in logical or physical pixels. Default construction yields the origin `{0, 0}`, and arithmetic operators work component-wise in O(1) time without normalizing or clamping values.

## type_V2.inc

Computes the Euclidean magnitude of a `V2` vector `a` via `length(a)`, returning `sqrtf(a.x * a.x + a.y * a.y)`. Passing a default-constructed `V2{}` produces `0.0f`, while a vector such as `{3.f, 4.f}` produces `5.0f`.

## operator+

Returns the component-wise sum `{a.x + b.x, a.y + b.y}` of two `V2` vectors in O(1) time. Use this to offset a position by a displacement or combine two velocity or scroll deltas without mutating either operand.

## operator.inc

Invokes `operator+(a, b)` explicitly to return the component-wise sum of two `V2` vectors. In normal code write `a + b` directly; both forms compile to the same inline floating-point additions.

## operator-

Returns the component-wise difference `{a.x - b.x, a.y - b.y}` of two `V2` vectors in O(1) time. Useful for computing the displacement vector from `b` to `a`, such as pointer drag distance or relative coordinates inside a box.

## operator2.inc

Invokes `operator-(a, b)` explicitly to compute the component-wise difference between two `V2` vectors. In normal code write `a - b` directly to find the offset from point `b` to point `a`.

## operator*

Multiplies both components of a `V2` vector `a` by the scalar `s`, returning `{a.x * s, a.y * s}` in O(1) time. Commonly used to scale logical pixel dimensions by a display scale factor or weight a direction vector.

## operator3.inc

Invokes `operator*(a, 1.f)` explicitly to scale a `V2` vector on the right by a `f32` scalar. In normal code write `a * scale`; multiplying by `1.f` preserves both coordinates while multiplying by `2.f` doubles them.

## operator*-1

Commutative scalar-on-left multiplication returning `{a.x * s, a.y * s}` in O(1) time. Matches the vector-on-left overload so expressions like `scale * delta` and `delta * scale` evaluate identically without reordering operands.

## operator4.inc

Invokes `operator*(1.f, a)` explicitly to scale a `V2` vector with the `f32` scalar on the left. In normal code write `scale * a` directly; both argument orders emit the same two scalar multiplications.

## operator/

Divides both components of a `V2` vector `a` by the scalar `s`, returning `{a.x / s, a.y / s}` in O(1) time. Does not guard against `s == 0.0f`; dividing by zero produces IEEE-754 infinity or `NaN` rather than clamping or asserting.

## operator5.inc

Invokes `operator/(a, 1.f)` explicitly to divide both coordinates of a `V2` vector by a `f32` scalar. In normal code write `a / scale`, ensuring `scale` is non-zero before converting physical pixels back to logical pixels.

## operator+=

Adds `b` component-wise into `a` in place (`a = a + b`) and returns a reference to `a`. Runs in O(1) time and avoids naming the target vector twice when accumulating scroll deltas, layout offsets, or motion steps.

## operator6.inc

Invokes `operator+=(a, b)` explicitly to add vector `b` into `a` in place and return `V2&`. In normal code write `a += b` to accumulate incremental pointer or scroll offsets into an existing `V2`.

## operator-=

Subtracts `b` component-wise from `a` in place (`a = a - b`) and returns a reference to `a`. Runs in O(1) time and is convenient for shifting coordinates into a local frame by subtracting an origin vector.

## operator7.inc

Invokes `operator-=(a, b)` explicitly to subtract vector `b` from `a` in place and return `V2&`. In normal code write `a -= b` to translate a position or remaining distance in place.

## operator==

Compares two `V2` vectors component-wise (`a.x == b.x && a.y == b.y`) using exact IEEE-754 `f32` equality. Consequently `-0.0f` equals `+0.0f`, while any `NaN` coordinate compares `false` (including against itself). Use a tolerance check when comparing computed floating-point positions.

## operator8.inc

Invokes `operator==(a, b)` explicitly to test exact component-wise equality between two `V2` values. In normal code write `a == b`; remember that floating-point rounding or `NaN` values make exact comparison return `false`.

## dot

Computes the 2D scalar dot product `a.x * b.x + a.y * b.y` in O(1) time. Useful for testing alignment between two directions, projecting a drag vector onto an axis, or computing squared length (`dot(a, a)`) without a square root.

## dot.inc

Computes `dot(a, b)` for two `V2` vectors, returning `a.x * b.x + a.y * b.y`. Positive values indicate vectors pointing into the same half-plane, zero indicates perpendicular vectors, and negative values indicate opposing directions.

## length

Computes the Euclidean norm `sqrtf(a.x * a.x + a.y * a.y)` of a `V2` vector in O(1) time. Always non-negative for finite inputs (returning `0.0f` for `{0, 0}` and `NaN` if either component is `NaN`). For distance comparisons without square-root overhead, compare `dot(d, d)` against `threshold * threshold`.

## lerp

Linearly interpolates between `a` and `b` using `{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t}` in O(1) time. Returns `a` when `t == 0` and `b` when `t == 1`; `t` is **not** clamped, so values outside `[0, 1]` extrapolate linearly along the line through `a` and `b`.

## lerp.inc

Evaluates `lerp(a, b, 0.5f)` to compute the midpoint halfway between `V2` positions `a` and `b`. Because `lerp` does not clamp `t`, callers animating eased curves with overshoot get natural extrapolation automatically.

## V2i

Two-component signed 32-bit integer vector `{i32 x = 0, y = 0}` used for physical pixel sizes, texture dimensions, and grid coordinates. Default construction yields `{0, 0}`. Only equality (`operator==`) is defined on `V2i`; perform arithmetic explicitly on `x` and `y` so integer overflow behavior stays clear.

## operator==-1

Compares two `V2i` integer vectors for exact component-wise equality (`a.x == b.x && a.y == b.y`) in O(1) time. Useful for detecting viewport resize or framebuffer dimension changes before recreating render targets.

## type_V2i.inc

Invokes `operator==(a, b)` explicitly to compare two `V2i` integer vectors for exact equality. In normal code write `a == b` when checking whether physical pixel dimensions or integer grid cells match.

## Rect

Half-open axis-aligned floating-point rectangle `{f32 x0 = 0, y0 = 0, x1 = 0, y1 = 0}` representing the region `[x0, x1) x [y0, y1)`. Default construction produces the empty zero rectangle `{0, 0, 0, 0}`. Construct from an origin and extent with `rect_xywh(x, y, w, h)`. A rectangle is considered empty whenever `!(x0 < x1 && y0 < y1)`, which covers zero-size, inverted, and `NaN`-containing rectangles alike.

## type_Rect.inc

Shrinks a `Rect` `r` inward by `4.f` on all four sides via `inset(r, 4.f)`, returning `{r.x0 + 4.f, r.y0 + 4.f, r.x1 - 4.f, r.y1 - 4.f}`. Pass a negative distance such as `-4.f` to expand the rectangle outward instead.

## Rect::w

Returns the raw horizontal span `x1 - x0` in O(1) time without clamping to zero. For an inverted rectangle where `x1 < x0`, `w()` returns a negative number; check `empty()` first if you require a non-empty positive width.

## Rect_w.inc

Reads the horizontal span `self.w()` (`x1 - x0`) of a `const Rect&`. Because `w()` does not clamp inverted bounds, verify `!self.empty()` when an input rectangle may come from an unnormalized `intersect` or large `inset`.

## Rect::h

Returns the raw vertical span `y1 - y0` in O(1) time without clamping to zero. For an inverted rectangle where `y1 < y0`, `h()` returns a negative number; check `empty()` first when positive height is required.

## Rect_h.inc

Reads the vertical span `self.h()` (`y1 - y0`) of a `const Rect&`. As with `w()`, `h()` performs direct subtraction `y1 - y0` and can be negative on inverted rectangles.

## Rect::empty

Returns `!(x0 < x1 && y0 < y1)` in O(1) time. Evaluates to `true` when the width or height is zero or negative, or when any of the four coordinates is `NaN`. Always check `empty()` before assuming a rectangle covers positive area.

## Rect_empty.inc

Checks `self.empty()` on a `const Rect&` to test whether the rectangle has zero or negative extent or contains a `NaN` edge. Call this after `intersect` or `inset` before issuing paint or clip commands.

## Rect::contains

Tests whether point `p` lies inside the half-open rectangle `[x0, x1) x [y0, y1)` via `p.x >= x0 && p.x < x1 && p.y >= y0 && p.y < y1`. The top and left edges (`x0`, `y0`) are included while the right and bottom edges (`x1`, `y1`) are excluded, so adjacent tiled rectangles partition the plane without double-counting shared boundaries. Returns `false` for empty rectangles and any `NaN` coordinate.

## Rect_contains.inc

Tests whether point `p` falls inside `const Rect& self` using `self.contains(p)`. Points on `self.x0` or `self.y0` match while points on `self.x1` or `self.y1` return `false`, matching standard half-open hit testing.

## rect_xywh

Constructs a `Rect` from top-left corner `(x, y)` and size `(w, h)` by returning `{x, y, x + w, y + h}` in O(1) time. Passing `w <= 0` or `h <= 0` yields an `empty()` rectangle without clamping or asserting.

## rect_xywh.inc

Builds a `Rect` positioned at top-left `(16.f, 24.f)` with width `120.f` and height `48.f` via `rect_xywh(16.f, 24.f, 120.f, 48.f)`, producing the half-open bounds `{16.f, 24.f, 136.f, 72.f}` without computing `x + w` and `y + h` manually.

## operator==-2

Compares two `Rect` values edge-for-edge (`a.x0 == b.x0 && a.y0 == b.y0 && a.x1 == b.x1 && a.y1 == b.y1`) using exact IEEE-754 `f32` equality. Two distinct empty rectangles (such as `{0, 0, 0, 0}` and `{5, 5, 5, 5}`) compare `false`, and any `NaN` edge compares `false`.

## operator10.inc

Invokes `operator==(a, b)` explicitly to check whether two `Rect` values share identical coordinates on all four edges. In normal code write `a == b`; note that different empty rectangles do not compare equal.

## intersect

Returns the component-wise overlap `{max(a.x0, b.x0), max(a.y0, b.y0), min(a.x1, b.x1), min(a.y1, b.y1)}` of two `Rect` values in O(1) time. When `a` and `b` do not overlap, the returned rectangle has `x0 >= x1` or `y0 >= y1` so `empty()` is `true` (it is **not** normalized to `{0, 0, 0, 0}`).

## intersect.inc

Computes `intersect(a, b)` to clip rectangle `a` against rectangle `b`. Test `.empty()` on the returned `Rect` to detect disjoint rectangles rather than comparing against `{}` because disjoint intersections retain their inverted edges.

## overlaps

Tests whether two rectangles satisfy the separating-axis inequality `a.x0 < b.x1 && b.x0 < a.x1 && a.y0 < b.y1 && b.y0 < a.y1` in O(1) time. For non-empty rectangles this is `true` if and only if they share positive area (touching along an edge returns `false`). Note that `overlaps` does not check `a.empty()` or `b.empty()`, so a zero-size rectangle whose point lies strictly inside a non-empty rectangle still tests `true`; check `!intersect(a, b).empty()` when either operand may be empty.

## overlaps.inc

Calls `overlaps(a, b)` to test whether two non-empty `Rect` regions intersect with positive area. Rectangles that only touch along a shared edge return `false`; if an input may be empty, check `!intersect(a, b).empty()` instead.

## unite

Returns the smallest `Rect` bounding both `a` and `b` in O(1) time. If `a.empty()` is `true`, returns `b` directly (even if `b` is also empty); otherwise if `b.empty()` is `true`, returns `a`; otherwise returns `{min(a.x0, b.x0), min(a.y0, b.y0), max(a.x1, b.x1), max(a.y1, b.y1)}`. Ignoring empty operands makes `unite` safe for dirty-rect accumulation starting from `{}`.

## unite.inc

Computes the bounding box enclosing `Rect` `a` and `Rect` `b` via `unite(a, b)`. Empty inputs are ignored, so initializing an accumulator to `Rect{}` and calling `acc = unite(acc, box)` produces the tight union of all non-empty boxes.

## inset

Returns `{r.x0 + d, r.y0 + d, r.x1 - d, r.y1 - d}` in O(1) time, moving all four edges inward by `d` (or outward when `d` is negative). When `2 * d >= r.w()` or `2 * d >= r.h()`, the result is inverted and `empty()` becomes `true`.

## translate

Returns `{r.x0 + d.x, r.y0 + d.y, r.x1 + d.x, r.y1 + d.y}` in O(1) time, shifting all four edges by the vector `d` without altering `w()` or `h()`.

## translate.inc

Shifts rectangle `r` by offset vector `d` with `translate(r, d)`, adding `d.x` to `x0`/`x1` and `d.y` to `y0`/`y1`. Useful for converting element-local bounds into parent or window coordinates.

## RectI

Half-open axis-aligned 32-bit integer rectangle `{i32 x0 = 0, y0 = 0, x1 = 0, y1 = 0}` representing `[x0, x1) x [y0, y1)` in physical pixels, texture tiles, or damage regions. Default construction yields the empty zero rectangle `{0, 0, 0, 0}`. All operations run in O(1) with no allocation.

## type_RectI.inc

Computes the bounding `RectI` enclosing integer rectangles `a` and `b` via `unite(a, b)`. Empty operands are skipped automatically, so damage or dirty-tile accumulation can start from a default-constructed `RectI{}`.

## RectI::w

Returns the raw signed integer horizontal span `x1 - x0` in O(1) time without clamping to zero. Negative for inverted rectangles; callers must ensure `x1 - x0` does not overflow `i32`.

## RectI_w.inc

Reads the integer width `self.w()` (`x1 - x0`) of a `const RectI&`. Check `!self.empty()` first when working with unnormalized rectangles from `intersect` so you do not pass a negative extent to a pixel buffer API.

## RectI::h

Returns the raw signed integer vertical span `y1 - y0` in O(1) time without clamping to zero. Negative for inverted rectangles; callers must ensure `y1 - y0` does not overflow `i32`.

## RectI_h.inc

Reads the integer height `self.h()` (`y1 - y0`) of a `const RectI&`. As with `w()`, `h()` subtracts `y1 - y0` directly without clamping inverted rectangles to zero.

## RectI::empty

Returns `!(x0 < x1 && y0 < y1)` in O(1) time, evaluating to `true` whenever width or height is zero or negative. Always check `empty()` before indexing pixel buffers or submitting scissor clips.

## RectI_empty.inc

Checks `self.empty()` on a `const RectI&` to determine whether the integer rectangle covers zero pixels. Call this before allocating a staging buffer or submitting a scissor rect derived from `intersect`.

## RectI::area

Returns the covered pixel count as a 64-bit integer: `0` when `empty()`, otherwise `(i64)w() * h()`. Widening to `i64` before multiplication avoids 32-bit overflow on large viewports (such as `65536 x 65536`), though `w()` and `h()` themselves are computed in `i32`.

## RectI_area.inc

Computes `self.area()` on a `const RectI&`, returning `0` for empty rectangles and `(i64)self.w() * self.h()` otherwise. Using `i64` makes area comparisons and damage heuristics safe against 32-bit multiplication overflow.

## operator==-3

Compares two `RectI` values edge-for-edge (`a.x0 == b.x0 && a.y0 == b.y0 && a.x1 == b.x1 && a.y1 == b.y1`) in O(1) time. Two distinct empty `RectI` values with different coordinates compare `false`.

## operator11.inc

Invokes `operator==(a, b)` explicitly to compare all four integer edges of two `RectI` rectangles. In normal code write `a == b`; check `.empty()` separately if all empty rectangles should be treated as equivalent.

## intersect-1

Returns the component-wise overlap `{max(a.x0, b.x0), max(a.y0, b.y0), min(a.x1, b.x1), min(a.y1, b.y1)}` of two `RectI` rectangles in O(1) time. When disjoint, the result has `x0 >= x1` or `y0 >= y1` so `empty()` is `true` (not normalized to `{0, 0, 0, 0}`).

## intersect2.inc

Computes the integer overlap `intersect(a, b)` of two `RectI` rectangles, commonly used to clamp a pixel region against a framebuffer or scissor rectangle. Always test `.empty()` on the returned value before using `w()` or `h()`.

## overlaps-1

Tests the separating-axis condition `a.x0 < b.x1 && b.x0 < a.x1 && a.y0 < b.y1 && b.y0 < a.y1` on two `RectI` rectangles in O(1) time. For non-empty rectangles this reports whether they share at least one pixel (touching along an edge returns `false`). Like the `Rect` overload, it does not test `empty()`, so a zero-size `RectI` strictly inside a non-empty `RectI` tests `true`; use `!intersect(a, b).empty()` when either rectangle can be empty.

## overlaps2.inc

Calls `overlaps(a, b)` to check whether two non-empty `RectI` regions overlap by at least one pixel. Rectangles that only share a border return `false`; if an operand may be empty, check `!intersect(a, b).empty()` instead.

## unite-1

Returns the smallest `RectI` bounding both `a` and `b` in O(1) time. Returns `b` if `a.empty()`, returns `a` if `b.empty()`, and otherwise returns `{min(a.x0, b.x0), min(a.y0, b.y0), max(a.x1, b.x1), max(a.y1, b.y1)}`.

## rect_cover

Computes the smallest integer `RectI` covering a floating-point `Rect` `r` by taking `floorf` on `x0`/`y0` and `ceilf` on `x1`/`y1`. Coordinates beyond `i32` range saturate (`<= -2147483648.0f` saturates to `INT32_MIN`, `> 2147483520.0f` saturates to `INT32_MAX`) without undefined float-to-int conversion, and any `NaN` edge causes the entire result to be `{0, 0, 0, 0}`. Runs branchlessly in O(1) time.

## rect_cover.inc

Converts a fractional floating-point `Rect` `r` into its enclosing pixel-aligned `RectI` using `rect_cover(r)`. Subpixel bounds like `{0.2f, 0.8f, 10.1f, 5.0f}` expand to `{0, 0, 11, 5}`, while any `NaN` edge safely produces `{0, 0, 0, 0}`.

## Color

Four-byte straight (non-premultiplied) 8-bit RGBA color `{u8 r = 0, g = 0, b = 0, a = 0}`. Default construction yields fully transparent black `{0, 0, 0, 0}`; construct opaque hex colors with `rgb(0xRRGGBB)`, translucent hex colors with `rgba(0xRRGGBBAA)`, or derive translucent variants with `with_alpha`.

## type_Color.inc

Reads the 8-bit alpha channel `value.a` (`0` for fully transparent through `255` for fully opaque) directly from a `const Color&`. All four channels (`r`, `g`, `b`, `a`) are plain public `u8` fields stored in straight alpha form.

## rgb

Constructs an opaque `Color` (`a = 255`) from a packed 24-bit `0xRRGGBB` integer (`r = hex >> 16`, `g = hex >> 8`, `b = hex`), ignoring the top 8 bits of `hex`. Marked `constexpr` so palette constants evaluate at compile time with zero runtime cost.

## rgb.inc

Creates an opaque steel-blue `Color` `{0x24, 0x52, 0x73, 255}` at compile time via `rgb(0x245273)`. Only the low 24 bits are read and alpha is always set to `255`; use `rgba` when specifying an explicit alpha byte.

## rgba

Constructs a `Color` from a packed 32-bit `0xRRGGBBAA` integer (`r = hex >> 24`, `g = hex >> 16`, `b = hex >> 8`, `a = hex`). Marked `constexpr` so translucent palette entries can be declared as compile-time constants in straight alpha form.

## rgba.inc

Creates a translucent steel-blue `Color` `{0x24, 0x52, 0x73, 0xcc}` (80% opacity) via `rgba(0x245273cc)`. Notice that `rgba` shifts channels left by 8 bits relative to `rgb` to make room for the trailing alpha byte.

## operator==-4

Compares two `Color` values channel-by-channel (`a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a`) in O(1) time. Two fully transparent colors with different `r`/`g`/`b` bytes still compare `false` because all four channels are checked.

## operator12.inc

Invokes `operator==(rgb(0x245273), rgb(0x245273))` explicitly to confirm two `Color` values match across all four RGBA channels (returning `true`). In normal code write `a == b` directly to compare palette colors.

## operator!=

Returns the negation of `operator==(a, b)` in O(1) time, reporting `true` whenever any of the four 8-bit channels (`r`, `g`, `b`, or `a`) differs between two `Color` values, including transparent colors with differing RGB bytes.

## operator13.inc

Invokes `operator!=(rgb(0x245273), rgb(0x245273))` explicitly to test whether two `Color` values differ in any RGBA channel (returning `false` for identical inputs). In normal code write `a != b` directly.

## with_alpha

Returns a copy of `c` with its alpha channel replaced by `a` mapped from `[0.0f, 1.0f]` to `[0, 255]` (`(u8)(t * 255.0f + 0.5f)`), leaving `r`, `g`, and `b` unchanged. Values below `0.0f`, above `1.0f`, or `NaN` are safely clamped (`NaN` fails `a > 0.0f` and maps to `0`). Does not multiply the existing `c.a`; it replaces `c.a` directly in O(1) time.

## with_alpha.inc

Derives a 50%-opacity variant of `rgb(0x245273)` using `with_alpha(rgb(0x245273), 0.5f)`, setting `a` to `128` (`(u8)(0.5f * 255.0f + 0.5f)`) while keeping the RGB channels intact. Out-of-range and `NaN` alpha inputs clamp cleanly to `[0, 255]`.
