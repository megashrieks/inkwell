# `ui/components/form.h`

Two stateful toggle controls: `Checkbox` for ticking an option on or off (or
showing a mixed partial selection), and `Switch` for flipping a setting
immediately with a sliding thumb. Including `ui/components/form.h` also
re-exports `Input` (`ui/components/input.h`), `Textarea`
(`ui/components/textarea.h`) and `Label` (`ui/components/label.h`) so a form
can include one header.

Unlike plain element builders, `Checkbox` and `Switch` mount a stateful
component internally, so they return `const Node*` rather than `Node*`. You cannot chain
element modifiers such as `->data(...)` or `->aria(...)` on their return
value; pass `id`, `label`, `classes`, `disabled`, `invalid` and `required`
through `CheckboxProps` or `SwitchProps` instead. Both render `<button
type="button">`, so pressing them inside a `<form>` toggles the control rather
than submitting the form, and both carry the `peer` class so an adjacent
`Label` dims automatically when the control is disabled.

Both support uncontrolled and controlled state through
`overlay::Controlled<bool>` (`ui/overlay.h`): leave `checked` unset and the
control owns its own state starting from `default_checked` (updating on each
click and reporting the new value to `on_checked_change`); assign
`.checked = on` and the parent owns the value, so a click calls
`on_checked_change` without changing what is drawn until the parent passes the
updated bool back.

```cpp
struct CheckboxProps {
  overlay::Controlled<bool> checked;
  bool default_checked = false;
  bool indeterminate = false;
  bool disabled = false;
  bool invalid = false;
  bool required = false;
  Str id;
  Str label;
  Str classes;
  Fn<void(bool checked)> on_checked_change{};
  bool operator==(const CheckboxProps& o) const;
};
```

Options for `Checkbox`:

- `checked` (`overlay::Controlled<bool>`, default unset): assign `true` or
  `false` to control the checkbox from parent state; leave unset for
  uncontrolled state.
- `default_checked` (`bool`, default `false`): initial checked state at mount
  when `checked` is unset (ignored if `indeterminate` is `true` at mount).
- `indeterminate` (`bool`, default `false`): shows the mixed state
  (`data-state="indeterminate"`, `aria-checked="mixed"`, a dash icon without
  the primary fill). When controlled, `indeterminate = true` overrides
  `checked.value`; when uncontrolled, it sets the mount state, and the next
  click checks the box (`on_checked_change(true)`).
- `disabled` (`bool`, default `false`): disables the button and sets
  `data-disabled=""` on the button and indicator.
- `invalid` (`bool`, default `false`): sets `aria-invalid="true"`, turning
  the border and focus ring destructive.
- `required` (`bool`, default `false`): sets `aria-required="true"`.
- `id` (`Str`, default empty): sets the element's `id` so a `Label` or
  `FieldLabel` with matching `for_id` activates it.
- `label` (`Str`, default empty): sets `aria-label` when no visible `Label`
  names the checkbox (such as in a table column).
- `classes` (`Str`, default empty): extra classes merged after the checkbox's
  defaults.
- `on_checked_change` (`Fn<void(bool checked)>`): called on each click with
  the state the press leads to (`true` from unchecked or indeterminate,
  `false` from checked).

Example (`type_CheckboxProps.inc`):

```cpp
#include "ui/components/form.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return div(
      "flex flex-col gap-3",
      div("flex items-center gap-3", Checkbox({.default_checked = true, .id = "cb-sync"}),
             Label({.for_id = "cb-sync"}, "Sync folders automatically")),
      div("flex items-center gap-3", Checkbox({.id = "cb-digest"}),
             Label({.for_id = "cb-digest"}, "Send weekly summary")),
      div("flex items-center gap-3", Checkbox({.indeterminate = true, .id = "cb-some"}),
             Label({.for_id = "cb-some"}, "Select all notes (2 of 5)")),
      div("flex items-center gap-3", Checkbox({.invalid = true, .id = "cb-terms"}),
             Label({.for_id = "cb-terms"}, "Accept license terms")),
      div("flex items-center gap-3", Checkbox({.default_checked = true, .disabled = true, .id = "cb-lock"}),
             Label({.for_id = "cb-lock"}, "Encrypt backups (required)")));
}
```

Shows all visual states of `Checkbox` paired with `Label` (re-exported from
`ui/components/label.h`) in `div` rows: checked (`default_checked = true`),
unchecked, mixed (`indeterminate = true`, showing a dash without the primary
fill), invalid (`invalid = true`, red border), and disabled (`disabled = true`,
dimming both the box and its following `peer` `Label`).

```cpp
// CheckboxProps member
bool operator==(const CheckboxProps& o) const;
```

Compares every field of two `CheckboxProps` values, including `checked`
(`overlay::Controlled<bool>`) and `on_checked_change` (by raw function and
capture bytes via `detail::callbacks_equal` in `ui/components/common.h`). The
UI tree's component memo calls `operator==` to skip re-rendering a `Checkbox`
whose props did not change between parent renders.

Example (`CheckboxProps_operator.inc`):

```cpp
#include "ui/components/form.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

decltype(auto) example(const CheckboxProps& self) {
  return self.operator==(CheckboxProps{});
}
```

Compares an existing `CheckboxProps` value against a default-initialized
`CheckboxProps{}` using `operator==`. It returns `true` only when every field
and `on_checked_change` callback matches, which is the same equality check the
UI tree uses to avoid unnecessary re-renders.

```cpp
enum class SwitchSize : u8 {
  Default, Sm
};
```

Track and thumb size preset for `Switch` (written to `data-size`):

- `Default` (`"default"`): standard 32 px wide by 18.4 px (`1.15rem`) tall
  track with a 16 px (`size-4`) sliding thumb.
- `Sm` (`"sm"`): compact 24 px wide by 14 px (`h-3.5`) tall track with a
  12 px (`size-3`) sliding thumb for dense toolbars and sidebars.

Example (`type_SwitchSize.inc`):

```cpp
#include "ui/components/form.h"
#include "ui/components/label.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div(
      "flex flex-col gap-3",
      div("flex items-center gap-2",
             Switch({.default_checked = true, .size = SwitchSize::Default, .id = "sw-default"}),
             Label({.for_id = "sw-default"}, "Default (32 x 18 px)")),
      div("flex items-center gap-2",
             Switch({.default_checked = true, .size = SwitchSize::Sm, .id = "sw-sm"}),
             Label({.for_id = "sw-sm"}, "Small (24 x 14 px)")));
}
```

Compares `SwitchSize::Default` and `SwitchSize::Sm` side by side in checked
state, paired with `Label` captions using `{.for_id = ...}` so clicking either
caption toggles its switch.

```cpp
struct SwitchProps {
  overlay::Controlled<bool> checked;
  bool default_checked = false;
  bool disabled = false;
  bool invalid = false;
  bool required = false;
  SwitchSize size = SwitchSize::Default;
  Str id;
  Str label;
  Str classes;
  Fn<void(bool checked)> on_checked_change{};
  bool operator==(const SwitchProps& o) const;
};
```

Options for `Switch`:

- `checked` (`overlay::Controlled<bool>`, default unset): assign `true` or
  `false` to control the switch from parent state; leave unset for
  uncontrolled state.
- `default_checked` (`bool`, default `false`): initial on/off state at mount
  when `checked` is unset.
- `disabled` (`bool`, default `false`): disables the button and sets
  `data-disabled=""` on both the track and thumb.
- `invalid` (`bool`, default `false`): sets `aria-invalid="true"`, turning
  the track border destructive.
- `required` (`bool`, default `false`): sets `aria-required="true"`.
- `size` (`SwitchSize`, default `SwitchSize::Default`): selects `data-size`
  between `"default"` (32 px wide, ~18.4 px tall, 16 px thumb) and `"sm"`
  (24 px wide, 14 px tall, 12 px thumb).
- `id` (`Str`, default empty): sets the element's `id` so a `Label` or
  `FieldLabel` with matching `for_id` activates it.
- `label` (`Str`, default empty): sets `aria-label` when no visible `Label`
  names the switch.
- `classes` (`Str`, default empty): extra classes merged after the switch's
  defaults.
- `on_checked_change` (`Fn<void(bool checked)>`): called on each press with
  the new boolean state.

Example (`type_SwitchProps.inc`):

```cpp
#include "ui/components/form.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

SwitchProps example() { return {.id = "updates"}; }
```

Constructs a `SwitchProps` with `.id = "updates"` and all other fields left at
their defaults (uncontrolled, initially off, `SwitchSize::Default`, enabled).
Pass it to `Switch(props)` and pair it with
`Label({.for_id = "updates"}, ...)` so clicking the text flips the switch.

```cpp
// SwitchProps member
bool operator==(const SwitchProps& o) const;
```

Compares every field of two `SwitchProps` values, including `checked`, `size`,
and `on_checked_change` (compared by raw function and capture bytes via
`detail::callbacks_equal` in `ui/components/common.h`). The UI tree uses this
comparison to skip re-rendering a `Switch` when its props are unchanged.

Example (`SwitchProps_operator.inc`):

```cpp
#include "ui/components/form.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

decltype(auto) example(const SwitchProps& self) {
  return self.operator==(SwitchProps{.id = "updates"});
}
```

Compares an existing `SwitchProps` value against `SwitchProps{.id = "updates"}`
using `operator==`. It returns `true` only when every field and callback
matches, matching the equality check performed during component
reconciliation.

```cpp
inline const Node* Checkbox(const CheckboxProps& p);
```

Renders a `role="checkbox"` toggle component (`const Node*`,
`data-slot="checkbox"`) as a 16 px square button (`size-4`, 4 px rounded
corners) and returns its component node. Pressing Space or clicking toggles
it; pressing Enter is ignored (`e.prevent_default()`) per WAI-ARIA checkbox
keyboard rules. When checked, the box fills with `bg-primary` and draws a
14 px checkmark (`icons::Check`); when indeterminate, it stays unfilled and
draws a 14 px dash (`icons::Minus`).

Example: `type_CheckboxProps.inc`, above.

```cpp
inline const Node* Switch(const SwitchProps& p);
```

Renders a `role="switch"` toggle component (`const Node*`,
`data-slot="switch"`) as a pill track holding a round sliding thumb
(`data-slot="switch-thumb"`), and returns its component node. Both Space and
Enter toggle it when focused, and clicking flips it and calls
`on_checked_change`. In right-to-left layouts (`rtl:`), the checked thumb
slides to the left end of the track instead of the right.

Example (`Switch.inc`):

```cpp
#include "ui/components/form.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return div(
      "flex flex-col gap-3",
      div("flex items-center gap-3", Switch({.default_checked = true, .id = "sw-auto"}),
             Label({.for_id = "sw-auto"}, "Auto-save drafts")),
      div("flex items-center gap-3", Switch({.id = "sw-offline"}),
             Label({.for_id = "sw-offline"}, "Offline mode")),
      div("flex items-center gap-3", Switch({.default_checked = true, .size = SwitchSize::Sm, .id = "sw-compact"}),
             Label({.for_id = "sw-compact"}, "Compact sidebar (small)")),
      div("flex items-center gap-3", Switch({.invalid = true, .id = "sw-alerts"}),
             Label({.for_id = "sw-alerts"}, "Desktop alerts")),
      div("flex items-center gap-3", Switch({.disabled = true, .id = "sw-policy"}),
             Label({.for_id = "sw-policy"}, "Share telemetry (locked)")));
}
```

Shows `Switch` across its states and sizes paired with `Label` in `div`
rows: default size on (`default_checked = true`), default size off, compact
size on (`size = SwitchSize::Sm`), invalid (`invalid = true`, destructive
border), and disabled (`disabled = true`, dimming both the track and its
adjacent `peer` `Label`).
