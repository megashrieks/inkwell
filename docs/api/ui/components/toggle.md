# `ui/components/toggle.h`

Two-state toggle button (`Toggle`) styled with `ToggleVariant` and `ToggleSize` via `toggle_classes`.

`Toggle` renders a `<button type="button" data-slot="toggle">` with `aria-pressed="true"|"false"` and `data-state="on"|"off"`. Pressing fills the button face with the primary color (`bg-primary text-primary-foreground`), hovering applies the secondary surface, and keyboard focus draws an offset outer ring (`focus-visible:ring-2 focus-visible:ring-foreground focus-visible:ring-offset-2`). Child SVG icons (such as `icon` with `icons::Bold`, `icons::Italic`, `icons::Bookmark`, or `icons::Underline` from `ui/icons.h`) automatically size to `16px` (`size-4`) unless they carry an explicit `size-*` class.

Uncontrolled by default starting from `ToggleProps::default_pressed`, `Toggle` switches to controlled mode when `ToggleProps::pressed` (`overlay::Controlled<bool>` from `ui/overlay.h`) is set, calling `on_pressed_change` without mutating internal state. Two rapid presses before a re-render toggle against the live state slot rather than a stale render snapshot.

Public signatures share core UI types `Node`, `Str`, `Fn`, `u8`, and `overlay::Controlled`. The rendered example also uses `div` and `icon`.

```cpp
enum class ToggleVariant : u8 {
  Default, Outline, Count
};
```

`u8` enum selecting the unpressed face style for `ToggleProps::variant` and `toggle_classes`:

- `Default`: transparent background (`bg-transparent text-foreground`) with secondary hover highlight and primary active fill.
- `Outline`: bordered card surface (`border border-input bg-card text-card-foreground`) with secondary hover highlight and primary active fill.
- `Count`: sentinel equal to the number of variants (`2`); do not pass `Count` to `toggle_classes` or `ToggleProps::variant`.

```cpp
enum class ToggleSize : u8 {
  Default, Sm, Lg, Count
};
```

`u8` enum selecting button height, minimum width, and horizontal padding for `ToggleProps::size` and `toggle_classes`:

- `Default`: `h-9 min-w-9 px-2.5` (`36px` tall).
- `Sm`: `h-8 min-w-8 px-2` (`32px` tall).
- `Lg`: `h-10 min-w-10 px-3` (`40px` tall).
- `Count`: sentinel equal to the number of sizes (`3`); do not pass `Count` to `toggle_classes` or `ToggleProps::size`.

```cpp
inline constexpr Str toggle_classes(ToggleVariant v, ToggleSize s);
```

Compile-time lookup returning the complete utility class string for a `(ToggleVariant, ToggleSize)` pair by indexing the pre-merged variant/size table. Combines base layout, focus ring, `aria-invalid` ring, disabled opacity (`opacity-60`), automatic `16px` icon sizing, variant surface classes, and size dimensions. Pass only valid enum values strictly less than `ToggleVariant::Count` and `ToggleSize::Count`.

Example (`type_ToggleVariant.inc`):

```cpp
#include "ui/components/toggle.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return toggle_classes(ToggleVariant::Outline, ToggleSize::Sm);
}
```

Calls `toggle_classes(ToggleVariant::Outline, ToggleSize::Sm)` to obtain the compile-time class string for a small bordered toggle (`32px` tall, `border border-input bg-card`). Custom controls can pass this string directly to `el(Tag::Button, ...)` when matching `Toggle` appearance without using its state hook.

```cpp
struct ToggleProps {
  overlay::Controlled<bool> pressed;
  bool default_pressed = false;
  bool disabled = false;
  bool invalid = false;
  ToggleVariant variant = ToggleVariant::Default;
  ToggleSize size = ToggleSize::Default;
  Str label;
  Str classes;
  Fn<void(bool pressed)> on_pressed_change;
};
```

Configuration for `Toggle`:

- `pressed` (`overlay::Controlled<bool>`, unset): when set, controls the pressed state externally; clicks call `on_pressed_change` only.
- `default_pressed` (`bool`, `false`): initial pressed state at mount when `pressed` is unset.
- `disabled` (`bool`, `false`): sets `data-disabled=""` and the `disabled` attribute, blocking pointer and keyboard activation and dimming to `opacity-60`.
- `invalid` (`bool`, `false`): sets `aria-invalid="true"`, adding a `2px` destructive ring (`ring-destructive`).
- `variant` (`ToggleVariant`, `ToggleVariant::Default`): selects transparent (`Default`) or bordered (`Outline`) appearance.
- `size` (`ToggleSize`, `ToggleSize::Default`): selects `Default` (`36px`), `Sm` (`32px`), or `Lg` (`40px`) height and horizontal padding.
- `label` (`Str`, empty): sets `aria-label` when non-empty; supply a descriptive label on icon-only toggles.
- `classes` (`Str`, empty): additional utility classes merged over `toggle_classes(variant, size)`.
- `on_pressed_change` (`Fn<void(bool pressed)>`, empty): invoked with the new pressed state on every click in both uncontrolled and controlled modes.

```cpp
template<typename... C> Node* Toggle(const ToggleProps& p, C&&... children);
```

Variadic helper (`template<typename... C>`) that mounts the internal toggle component via `component`, forwarding `ToggleProps` and all `children` (icons, text labels, or both). Call `Toggle(ToggleProps{...}, children...)` directly rather than wrapping `Toggle` in `component`. Emits `<button type="button" data-slot="toggle" aria-pressed="true|false" data-state="on|off">` and applies `data-disabled=""`, `disabled`, `aria-invalid="true"`, and `aria-label` according to `p`.

Example (`type_ToggleProps.inc`):

```cpp
#include "ui/components/toggle.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return div("flex flex-wrap items-center gap-2",
                Toggle({.default_pressed = true}, icon("", icons::Bold), "Bold"),
                Toggle({.variant = ToggleVariant::Outline}, icon("", icons::Italic), "Italic"),
                Toggle({.default_pressed = true, .variant = ToggleVariant::Outline, .size = ToggleSize::Sm, .label = "Bookmark"},
                       icon("", icons::Bookmark)),
                Toggle({.disabled = true, .variant = ToggleVariant::Outline, .label = "Underline"},
                       icon("", icons::Underline)));
}
```

Renders four `Toggle` configurations side by side in a flex row: a pressed default toggle with `icons::Bold` and `"Bold"`, an unpressed `ToggleVariant::Outline` toggle with `icons::Italic` and `"Italic"`, a small pressed outlined icon-only `Bookmark` toggle, and a disabled outlined icon-only `Underline` toggle.
