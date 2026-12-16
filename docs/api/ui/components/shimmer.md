# `ui/components/shimmer.h`

Animated loading label with a sweeping highlight band clipped to the text glyphs.

`Shimmer` renders transparent text filled by its background (`bg-clip-text text-transparent bg-muted-foreground`) layered beneath a `250%`-wide horizontal linear gradient whose center band uses `var(--color-background)`. The infinite linear `animate-shimmer` keyframes sweep `background-position` from `100%` to `0%`, moving the bright band left to right across the label. Each frame repaints only the text with no restyle, layout, or heap allocation, and pauses when off screen or in an occluded window (`ui/anim.h`).

Call `Shimmer` directly without `component`. The example below also uses `div`.

```cpp
struct ShimmerProps {
  Str text;
  f32 duration_s = 2;
  f32 spread = 2;
  Str classes;
};
```

Configuration for `Shimmer`:

- `text`: `Str` content rendered inside the shimmer label. The highlight width scales by UTF-8 code-point count (bytes with `(b & 0xC0) != 0x80`), not raw byte length.
- `duration_s`: duration in seconds of one sweep (`2` by default). Values `<= 0` or values where `duration_s * 1000` is non-finite fall back to `2`.
- `spread`: half-width of the highlight band in px per UTF-8 character (`2` by default). Non-finite or negative values fall back to `2`, an overflowing `chars * spread` product falls back to `chars * 2`, and `-0.0f` normalizes to `0`.
- `classes`: utility classes merged after `kShimmer` (or `kShimmerTimed` when `duration_s != 2`) for font size, weight, or spacing.

```cpp
inline Node* Shimmer(const ShimmerProps& p);
```

Plain builder (call directly without `component`) emitting a text node (`txt`) with `data-slot="shimmer"` and `--spread` set to `<chars * spread>px`.

When `duration_s` equals the default `2`, `Shimmer` applies `kShimmer` (`relative inline-block bg-[length:250%_100%] bg-no-repeat bg-clip-text text-transparent bg-muted-foreground` plus the `90deg` gradient and `animate-shimmer`). When the validated `duration_s` differs from `2`, it switches to `kShimmerTimed` (adding `animation-duration-(--shimmer-duration)`) and sets `--shimmer-duration` to `<duration_s>s`.

Example (`type_ShimmerProps.inc`):

```cpp
#include "ui/components/shimmer.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("flex flex-col items-start gap-2",
      Shimmer(ShimmerProps{.text = "Thinking..."}),
      Shimmer(ShimmerProps{.text = "Generating a response", .duration_s = 1.2f, .spread = 3, .classes = "text-lg font-medium"}));
}
```

Stacks two `Shimmer` labels to compare default settings (`"Thinking..."` at `2` seconds and `2` px per character) against a faster, wider, larger variant (`duration_s = 1.2f`, `spread = 3`, `classes = "text-lg font-medium"`).
