# `ui/components/slider.h`

Single-thumb numeric slider supporting horizontal and vertical tracks on a stepped `f32` scale.

`Slider` runs either controlled (set `SliderProps::value` and update parent state in `on_value_change`) or uncontrolled (leave `value` unset and pass `default_value`). Invalid limits or step grids that cannot be provably distinguished in `f32` disable input without snapping the display, and debug builds (`IW_DEBUG`) log one precision notice per distinct invalid grid on the mounted control. Setting `dir="rtl"` on an ancestor reverses horizontal track fill and swaps `Left` and `Right` arrow keys.

Public signatures share core UI types `Node`, `Str`, `Fn`, `f32`, `Orientation` (`ui/components/roving_focus.h`), and `overlay::Controlled` (`ui/overlay.h`). Call `Slider` directly without `component` (it internally mounts its stateful root via `component`). Because the horizontal surface uses `w-full`, give its container a width; the rendered example below also uses `div` and `txt`.

```cpp
struct SliderProps {
  f32 min = 0, max = 100, step = 1;
  overlay::Controlled<f32> value;
  f32 default_value = 0;
  Str label;
  bool disabled = false;
  Orientation orientation = Orientation::Horizontal;
  Fn<void(f32)> on_value_change;
  bool operator==(const SliderProps& o) const;
};
```

Configuration passed to `Slider`:

- `memo_equal_keeps_references`: `true` (`static constexpr bool`, declared on `SliderProps` in `ui/components/slider.h`), an opt-in guarantee from `SliderProps::operator==` that equal props already share identical borrowed pointers (`label` and `on_value_change` captures), so a memo hit can move to the new parent render region and release the previous parent region immediately even when raw bytes differ (such as `+0.0f` vs `-0.0f`), instead of pinning the old parent region.
- `min`, `max`, `step`: scale bounds and step spacing (`0`, `100`, `1` by default). Non-finite bounds or `step`, `max <= min`, `step <= 0`, step counts `(max - min) / step >= 2^52`, steps narrower than inward `f32` spacing at the endpoints, or half-spacing phase ties disable input rather than letting positions collapse on the `f32` grid.
- `value`: `overlay::Controlled<f32>` (unset by default). Set to drive the thumb from parent state; leave unset for uncontrolled local state.
- `default_value`: initial uncontrolled value (`0` by default), snapped to the valid grid on mount.
- `label`: accessible name applied as `aria-label` on the slider root (`""` by default).
- `disabled`: disables pointer, keyboard, and assistive-technology edits (`false` by default).
- `orientation`: `Orientation::Horizontal` (default, `h-8 w-full`) or `Orientation::Vertical` (`h-40 w-8`, filling upward from the bottom).
- `on_value_change`: `Fn<void(f32)>` invoked with the snapped value whenever user input proposes a different value.

Example (`type_SliderProps.inc`):

```cpp
#include "ui/components/slider.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

SliderProps example() { return {.default_value = 40, .label = "Volume"}; }
```

Constructs an uncontrolled `SliderProps` with `default_value = 40` and `label = "Volume"`, keeping the default `0` to `100` scale, `step = 1`, and horizontal orientation.

```cpp
// SliderProps member
bool operator==(const SliderProps& o) const;
```

Equality operator used by component memoization. Compares `min`, `max`, `step`, `value`, `default_value`, `disabled`, and `orientation` by value; compares `label` by pointer and length (`ptr` and `len()`); and compares `on_value_change` via `detail::callbacks_equal`. Keep `label` buffers stable across renders when relying on memoization.

Example (`SliderProps_operator.inc`):

```cpp
#include "ui/components/slider.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

decltype(auto) example(const SliderProps& self) {
  return self.operator==(SliderProps{.default_value = 40, .label = "Volume"});
}
```

Calls `operator==` explicitly on an existing `SliderProps` instance against `SliderProps{.default_value = 40, .label = "Volume"}`, exercising the pointer-and-length label check alongside value and callback comparisons.

```cpp
inline Node* Slider(const SliderProps& p);
```

Plain wrapper (call directly without `component`) that mounts the stateful slider root. Emits `<div data-slot="slider">` (`h-8 w-full` horizontal or `h-40 w-8` vertical, with `disabled:opacity-50`) containing `<div data-slot="slider-track">`, `<div data-slot="slider-range">` positioned via `--slider-start` and `--slider-fill`, and `<div data-slot="slider-thumb">`.

Unlike `RangeSlider` (which puts slider semantics on each thumb), `Slider` places `role="slider"`, `aria-label`, `aria-orientation`, `aria-valuemin`, `aria-valuemax`, `aria-valuenow`, `tabindex="0"` (`"-1"` when disabled), `step` (when the grid is valid), and both HTML `disabled` and `aria-disabled="true"` (when disabled) on the outer `data-slot="slider"` root.

Grabbing the thumb preserves the pointer's grip offset from the thumb center (even across rail resizes), pressing directly on the track jumps to the clicked position, and cancelling a drag (`Escape`) restores the press-time value. When focused and not dragging, `Left`/`Down` decrement by `step`, `Right`/`Up` increment by `step`, `PageDown`/`PageUp` move by `10` steps, `Home`/`End` jump to `min`/`max` (even when `max` falls between steps), and `EventType::SetRange` commits a snapped assistive-technology value directly.

Example (`Slider.inc`):

```cpp
#include "ui/components/slider.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("flex items-end gap-6 p-2",
      div("flex w-64 flex-col gap-3",
          div("flex flex-col gap-1",
              div("flex justify-between text-xs text-muted-foreground", txt("", "Volume"), txt("", "40%")),
              Slider(SliderProps{.default_value = 40, .label = "Volume"})),
          div("flex flex-col gap-1",
              div("flex justify-between text-xs text-muted-foreground", txt("", "Locked limit"), txt("", "70%")),
              Slider(SliderProps{.default_value = 70, .label = "Locked limit", .disabled = true}))),
      div("flex flex-col items-center gap-1",
          Slider(SliderProps{.default_value = 65, .label = "Gain", .orientation = Orientation::Vertical}),
          txt("text-xs text-muted-foreground", "Gain")));
}
```

Renders an active horizontal `Slider` (`default_value = 40`), a disabled horizontal `Slider` (`default_value = 70`, `disabled = true`), and an active vertical `Slider` (`default_value = 65`, `Orientation::Vertical`) side by side.
