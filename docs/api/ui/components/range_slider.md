# `ui/components/range_slider.h`

Two-thumb horizontal range slider selecting a `[low, high]` `RangeSliderValue` interval on a stepped numeric scale.

`RangeSlider` accepts either a controlled `RangeSliderValue` (`value` set via `overlay::Controlled<RangeSliderValue>`) or uncontrolled local state initialized from `default_value` (defaulting either omitted endpoint to `min` or `max`). Passing an impossible `min_steps_between` gap or an invalid/unrepresentable `f32` grid disables input rather than letting endpoints drift off-grid. Setting `dir="rtl"` on an ancestor reverses the visual track and swaps Left and Right arrows.

Call `RangeSlider` directly without `component` (it internally mounts its stateful root via `component`). Because the surface uses `w-full`, give its container a width. The UI example below also uses `div` and `txt`.

```cpp
struct RangeSliderValue {
  f32 low = -__builtin_inff(), high = __builtin_inff();  // an end left out is the track's end
  bool operator==(const RangeSliderValue&) const = default;
};
```

Pair of `[low, high]` endpoints for `RangeSliderProps::value`, `RangeSliderProps::default_value`, and `on_value_change`:

- `low` (`f32`, default `-infinity`): lower endpoint; leaving it omitted (or below `min`) snaps to `min`.
- `high` (`f32`, default `+infinity`): upper endpoint; leaving it omitted (or above `max`) snaps to `max`.
- `operator==`: defaulted memberwise equality comparing `low` and `high`.

```cpp
struct RangeSliderProps {
  overlay::Controlled<RangeSliderValue> value;
  f32 min = 0, max = 100, step = 1;
  u32 min_steps_between = 0;
  RangeSliderValue default_value;
  Str low_label = "Minimum", high_label = "Maximum";
  bool disabled = false;
  Fn<void(RangeSliderValue)> on_value_change;
  bool operator==(const RangeSliderProps& o) const;
};
```

Configuration for `RangeSlider`:

- `memo_equal_keeps_references`: `true` (`static constexpr bool`), an opt-in guarantee from `RangeSliderProps::operator==` that equal props already share identical borrowed pointers (labels and callback captures), so a memo hit can move to the new parent render region and release the previous parent region immediately even when raw bytes differ (such as `+0.0f` vs `-0.0f`), instead of pinning the old parent region.
- `value`: `overlay::Controlled<RangeSliderValue>` (unset by default). Assign a `RangeSliderValue` to control both endpoints from parent state; leave unset for uncontrolled local state.
- `min`, `max`, `step`: scale bounds and step spacing (`0`, `100`, `1` by default). Non-finite values, `max <= min`, `step <= 0`, or a step finer than `f32` precision at the range endpoints disables input (and logs a one-time precision notice in debug builds).
- `min_steps_between`: minimum number of grid steps kept between `low` and `high` (`0` by default, allowing the two thumbs to meet). Exceeding the total step count of `[min, max]` disables input.
- `default_value`: `RangeSliderValue` initial endpoints in uncontrolled mode. Omitting either endpoint defaults it to `min` or `max` respectively.
- `low_label`, `high_label`: accessible names applied as `aria-label` on the two thumbs (`"Minimum"` and `"Maximum"` by default).
- `disabled`: disables pointer, keyboard, and assistive-technology edits (`false` by default).
- `on_value_change`: `Fn<void(RangeSliderValue)>` invoked with both snapped endpoints whenever either thumb changes value (including a cancel restoring the prior pair).

Example (`type_RangeSliderProps.inc`):

```cpp
#include "ui/components/range_slider.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("flex w-80 flex-col gap-4",
      div("flex flex-col gap-1",
          div("flex justify-between text-sm",
              txt("font-medium", "Budget"),
              txt("text-muted-foreground", "$500 to $2,000")),
          RangeSlider(RangeSliderProps{
                              .min = 0,
                              .max = 5000,
                              .step = 100,
                              .min_steps_between = 5,
                              .default_value = RangeSliderValue{500, 2000},
                              .low_label = "Minimum budget",
                              .high_label = "Maximum budget",
                          })),
      div("flex flex-col gap-1",
          div("flex justify-between text-sm",
              txt("font-medium", "Locked window"),
              txt("text-muted-foreground", "20 to 80")),
          RangeSlider(RangeSliderProps{.default_value = RangeSliderValue{20, 80}, .disabled = true})));
}
```

Renders two uncontrolled `RangeSlider` controls inside a fixed-width column: an active budget filter (`min = 0`, `max = 5000`, `step = 100`, `min_steps_between = 5`, `default_value = {500, 2000}`) and a disabled range (`{20, 80}`).

```cpp
// RangeSliderProps member
bool operator==(const RangeSliderProps& o) const;
```

Equality operator used by component memoization. Compares numeric bounds, controlled/default `RangeSliderValue` pairs, `min_steps_between`, and `disabled` by value; compares `low_label` and `high_label` by pointer and length (`ptr` and `len()`); and compares `on_value_change` via `detail::callbacks_equal`. Keep label buffers stable across renders if you rely on memoization.

Example (`RangeSliderProps_operator.inc`):

```cpp
#include "ui/components/range_slider.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

decltype(auto) example(const RangeSliderProps& self) {
  return self.operator==(RangeSliderProps{});
}
```

Compares an existing `RangeSliderProps` instance against a default-constructed `RangeSliderProps{}` using `operator==`, showing the memoization check that compares numeric fields and `RangeSliderValue` pairs by value, labels by pointer/length, and `on_value_change` by callback equality.

```cpp
inline Node* RangeSlider(const RangeSliderProps& p);
```

Plain wrapper (call directly without `component`) that mounts the stateful horizontal range slider root. Emits `<div data-slot="range-slider">` (`flex h-8 w-full items-center rounded-md px-2 ... disabled:opacity-50`, with HTML `disabled` when disabled) containing `<div data-slot="slider-track">`, `<div data-slot="slider-range">` positioned via `--slider-start` and `--slider-fill`, and two `<div data-slot="slider-thumb">` handles.

Each thumb carries `role="slider"`, `aria-label` (`low_label` or `high_label`), `aria-orientation="horizontal"`, `aria-valuemin`, `aria-valuemax`, `aria-valuenow`, `tabindex="0"` (`"-1"` when disabled), `step` when the grid is valid, and both `disabled` and `aria-disabled="true"` when disabled. The low thumb's `aria-valuemax` and the high thumb's `aria-valuemin` track each other dynamically so `min_steps_between` is preserved on the `f32` grid.

Pointer presses grab a hit thumb or focus and jump the nearest thumb on the track (when both thumbs coincide and are grabbed directly, pointer movement chooses which thumb drags), and `Escape` cancels an active drag back to its press-time value. On a focused thumb, `Left`/`Down` step down by `step`, `Right`/`Up` step up by `step`, `PageDown`/`PageUp` move by `10` steps, `Home`/`End` jump to the thumb's min/max limit, and `EventType::SetRange` commits an assistive-technology range request directly.

Example: `type_RangeSliderProps.inc`, above.
