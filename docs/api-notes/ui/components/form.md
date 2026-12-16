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

## CheckboxProps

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

## type_CheckboxProps.inc alt="Five checkbox rows stacked vertically: Sync folders automatically (checked with a filled primary box and checkmark), Send weekly summary (unchecked), Select all notes (2 of 5) (unfilled box showing a horizontal dash), Accept license terms (unchecked with a red border), and Encrypt backups (required) (dimmed checked box beside a dimmed label)" width=340

Shows all visual states of `Checkbox` paired with `Label` (re-exported from
`ui/components/label.h`) in `div` rows: checked (`default_checked = true`),
unchecked, mixed (`indeterminate = true`, showing a dash without the primary
fill), invalid (`invalid = true`, red border), and disabled (`disabled = true`,
dimming both the box and its following `peer` `Label`).

## CheckboxProps::operator==

Compares every field of two `CheckboxProps` values, including `checked`
(`overlay::Controlled<bool>`) and `on_checked_change` (by raw function and
capture bytes via `detail::callbacks_equal` in `ui/components/common.h`). The
UI tree's component memo calls `operator==` to skip re-rendering a `Checkbox`
whose props did not change between parent renders.

## CheckboxProps_operator.inc

Compares an existing `CheckboxProps` value against a default-initialized
`CheckboxProps{}` using `operator==`. It returns `true` only when every field
and `on_checked_change` callback matches, which is the same equality check the
UI tree uses to avoid unnecessary re-renders.

## SwitchSize

Track and thumb size preset for `Switch` (written to `data-size`):

- `Default` (`"default"`): standard 32 px wide by 18.4 px (`1.15rem`) tall
  track with a 16 px (`size-4`) sliding thumb.
- `Sm` (`"sm"`): compact 24 px wide by 14 px (`h-3.5`) tall track with a
  12 px (`size-3`) sliding thumb for dense toolbars and sidebars.

## type_SwitchSize.inc alt="Two checked switches stacked vertically: Default (32 x 18 px) on top with the standard pill track, and Small (24 x 14 px) below with the compact track" width=260

Compares `SwitchSize::Default` and `SwitchSize::Sm` side by side in checked
state, paired with `Label` captions using `{.for_id = ...}` so clicking either
caption toggles its switch.

## SwitchProps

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

## type_SwitchProps.inc

Constructs a `SwitchProps` with `.id = "updates"` and all other fields left at
their defaults (uncontrolled, initially off, `SwitchSize::Default`, enabled).
Pass it to `Switch(props)` and pair it with
`Label({.for_id = "updates"}, ...)` so clicking the text flips the switch.

## SwitchProps::operator==

Compares every field of two `SwitchProps` values, including `checked`, `size`,
and `on_checked_change` (compared by raw function and capture bytes via
`detail::callbacks_equal` in `ui/components/common.h`). The UI tree uses this
comparison to skip re-rendering a `Switch` when its props are unchanged.

## SwitchProps_operator.inc

Compares an existing `SwitchProps` value against `SwitchProps{.id = "updates"}`
using `operator==`. It returns `true` only when every field and callback
matches, matching the equality check performed during component
reconciliation.

## Checkbox

Renders a `role="checkbox"` toggle component (`const Node*`,
`data-slot="checkbox"`) as a 16 px square button (`size-4`, 4 px rounded
corners) and returns its component node. Pressing Space or clicking toggles
it; pressing Enter is ignored (`e.prevent_default()`) per WAI-ARIA checkbox
keyboard rules. When checked, the box fills with `bg-primary` and draws a
14 px checkmark (`icons::Check`); when indeterminate, it stays unfilled and
draws a 14 px dash (`icons::Minus`).

## Switch

Renders a `role="switch"` toggle component (`const Node*`,
`data-slot="switch"`) as a pill track holding a round sliding thumb
(`data-slot="switch-thumb"`), and returns its component node. Both Space and
Enter toggle it when focused, and clicking flips it and calls
`on_checked_change`. In right-to-left layouts (`rtl:`), the checked thumb
slides to the left end of the track instead of the right.

## Switch.inc alt="Five switch rows stacked vertically: Auto-save drafts (default size, on, primary fill with thumb on the right), Offline mode (default size, off, muted track with thumb on the left), Compact sidebar (small) (smaller track, on), Desktop alerts (off, red border around the track), and Share telemetry (locked) (dimmed off switch beside a dimmed label)" width=340

Shows `Switch` across its states and sizes paired with `Label` in `div`
rows: default size on (`default_checked = true`), default size off, compact
size on (`size = SwitchSize::Sm`), invalid (`invalid = true`, destructive
border), and disabled (`disabled = true`, dimming both the track and its
adjacent `peer` `Label`).
