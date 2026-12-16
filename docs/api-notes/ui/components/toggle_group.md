Coordinated group of toggle buttons (`ToggleGroup` and `ToggleGroupItem`) sharing selection state, visual variant, size, spacing, and roving keyboard focus.

Call `ToggleGroup({...}, ...)` with `ToggleGroupItem({...}, ...)` children. By default (`multiple = false`), at most one item is pressed at a time and clicking the currently pressed item clears the selection; items expose `role="radio"` and `aria-checked="true"|"false"`. With `multiple = true`, each item toggles independently in a space-separated list (preserving selection order even for unmounted values), and items expose `aria-pressed="true"|"false"`.

Each item subscribes to its own boolean slot through internal context, so toggling one item re-renders only the affected item or items rather than the whole group. `ToggleGroup` sets `data-slot="toggle-group"`, `data-variant`, `data-size`, `data-spacing`, and `--gap` on the group `<div role="group">`. With `spacing = 0` (the default), items join tightly with rounded outer corners and collapsed inner start borders for `ToggleVariant::Outline`; non-zero `spacing` separates items by `spacing` spacing units (`gap-[--spacing(var(--gap))]`). Pressed items render with `data-state="on"` (`bg-accent text-accent-foreground`).

By default (`roving_focus = true`), `ToggleGroup` installs `roving_group` (`ui/components/roving_focus.h`), making the group a single `Tab` stop: keyboard focus enters the first pressed item, else the last focused item, else the first enabled item. Arrow keys move between enabled items (skipping disabled ones; `Orientation::Horizontal` uses Left/Right, `Orientation::Vertical` uses Up/Down, `Orientation::Unset` accepts both), `Home`/`PageUp` jump to the first item, `End`/`PageDown` jump to the last, `loop` wraps at the ends, and `rtl` swaps Left and Right.

Public signatures share core UI types `Node`, `Str`, `Fn`, `u8`, `overlay::Controlled` (`ui/overlay.h`), `Orientation` (`ui/components/common.h`, included via `ui/components/roving_focus.h`), `ToggleVariant`, and `ToggleSize` (`ui/components/toggle.h`); callers copy the transient `Str` passed to `on_value_change` into a `String` to retain it. The rendered example below also uses `div`, `icon`, and icons `icons::Bold`, `icons::Italic`, `icons::Underline`, `icons::Star`, `icons::Heart`, and `icons::Bookmark` (`ui/icons.h`).

## ToggleGroupProps

Configuration for `ToggleGroup`:

- `multiple` (`bool`, `false`): `false` selects at most one item (pressing the active item releases it; items use `role="radio"` and `aria-checked`); `true` allows multiple space-separated values (items use `aria-pressed`).
- `default_value` (`Str`, empty): initial pressed value (or space-separated values when `multiple` is `true`) applied once at mount when `value` is unset.
- `value` (`overlay::Controlled<Str>`, unset): leave unset for uncontrolled state; assign a pressed value (or space-separated values when `multiple` is `true`, including `""` for none) to control selection externally so `ToggleGroup` reconciles from `value` whenever controlled state, `multiple`, or `value` changes and presses invoke `on_value_change` without mutating internal state.
- `disabled` (`bool`, `false`): disables every item in the group (`data-disabled=""`, `disabled`) and removes the group from keyboard roving focus.
- `roving_focus` (`bool`, `true`): when `true`, the group is one `Tab` stop with arrow-key navigation; when `false`, every enabled item is a separate `Tab` stop and arrow keys do nothing.
- `orientation` (`Orientation`, `Orientation::Unset`): sets `data-orientation="horizontal"|"vertical"` when `roving_focus` is `true` and constrains arrow navigation to that axis (`Unset` accepts both axes). For vertical visual stacking, also pass `classes = "flex-col"`.
- `loop` (`bool`, `true`): wraps arrow navigation from the last enabled item back to the first and vice versa when `roving_focus` is `true`.
- `rtl` (`bool`, `false`): sets `dir="rtl"` on the group and swaps Left/Right arrow navigation.
- `variant` (`ToggleVariant`, `ToggleVariant::Default`): visual style inherited by every child `ToggleGroupItem` (`Default` or `Outline`).
- `size` (`ToggleSize`, `ToggleSize::Default`): button size inherited by every child `ToggleGroupItem` (`Default` `36px`, `Sm` `32px`, `Lg` `40px`).
- `spacing` (`u8`, `0`): gap between items in spacing units (`data-spacing` and `--gap`); `0` joins items into a segmented bar with shared borders.
- `classes` (`Str`, empty): extra utility classes merged onto the group container (for example `"flex-col"` for a vertical stack).
- `label` (`Str`, empty): sets `aria-label` on the group `<div role="group">` when non-empty.
- `on_value_change` (`Fn<void(Str value)>`, empty): invoked on press with the next value (or space-separated values when `multiple` is `true`). The `Str` slice points into an internal reusable buffer and is valid only during the callback; copy it with `String(v)` to keep it.

## ToggleGroupItemProps

Configuration for `ToggleGroupItem`:

- `value` (`Str`, empty): non-empty identifier unique within its enclosing `ToggleGroup`; must not contain spaces because spaces delimit values in `multiple` mode.
- `disabled` (`bool`, `false`): disables this individual item in addition to any group-level `ToggleGroupProps::disabled`, setting `data-disabled=""` and `disabled` and skipping it during roving focus.
- `label` (`Str`, empty): sets `aria-label` on the item `<button>` when non-empty; provide it for icon-only items.
- `classes` (`Str`, empty): extra utility classes merged onto the item `<button>` after the inherited variant, size, and spacing classes.

## type_ToggleGroupProps.inc alt="Two outlined toggle groups side by side: a joined multi-select formatting bar with Bold and Italic active and Underline off, beside a spaced small single-select bar with Star active, Heart unpressed, and Save dimmed and disabled"

Mounts two outlined `ToggleGroup` instances side by side: a joined (`spacing = 0`) multi-select text-style group with `"bold italic"` initially active, and a spaced (`spacing = 2`) small single-select reaction group with `"star"` active, `"heart"` unpressed, and `"save"` disabled.

## ToggleGroupItemProps::operator==

Member equality comparison checking `value`, `disabled`, `label`, and `classes` field by field (with string views compared by pointer and length). `ToggleGroupItem` uses this operator during reconciliation to skip re-rendering items whose props did not change when a parent component re-renders.

## ToggleGroupItemProps_operator.inc

Compares an existing `ToggleGroupItemProps` value against `{.value = "bold", .label = "Bold"}` using `operator==`, illustrating the field-wise equality check that `ToggleGroupItem` performs to decide whether it needs to re-render.

## ToggleGroup

Stateful component (`ToggleGroup({...}, items...)`) that owns selection membership (`ToggleMembers`), roving-focus state, and `ToggleGroupContext`. Emits `<div role="group" data-slot="toggle-group" data-variant="..." data-size="..." data-spacing="...">` with `--gap` set to `spacing`, optional `dir="rtl"` and `aria-label`, and provides group configuration to descendant `ToggleGroupItem` components.

## ToggleGroupItem

Stateful component (`ToggleGroupItem({...}, children...)`) inside a `ToggleGroup`. Reads group variant, size, spacing, selection mode, disabled state, and roving-focus state from context, subscribes to its own selection slot for O(1) updates, and emits `<button type="button" data-slot="toggle-group-item" data-state="on|off">` with either `role="radio"` and `aria-checked` (single mode) or `aria-pressed` (multiple mode).
