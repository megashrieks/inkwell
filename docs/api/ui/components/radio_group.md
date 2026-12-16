# `ui/components/radio_group.h`

Single-choice radio button group with roving keyboard focus.

`RadioGroup` manages one checked string value among its descendant `RadioGroupItem` buttons, either internally from `default_value` or externally by assigning `value` (`overlay::Controlled<Str>`) and handling `on_value_change` (copy the callback's `Str` into an owning `String` to retain it). Tab treats the whole group as a single tab stop: entering from the keyboard focuses the checked item (else the last focused item, else the first enabled item). Unmodified arrow keys move between enabled items and immediately check the item they reach (`click_on_arrow = true`); `Home`/`PageUp` and `End`/`PageDown` move focus to the first or last enabled item without checking it; `Space` checks the focused item; `Enter` calls `e.prevent_default()` and does nothing.

Call `RadioGroup` and `RadioGroupItem` directly with their props and children. The UI example below also uses `div` and `Label` (`ui/components/label.h`).

```cpp
struct RadioGroupProps {
  Str default_value;
  overlay::Controlled<Str> value;
  bool disabled = false;
  bool required = false;
  Orientation orientation = Orientation::Unset;
  bool loop = true;
  bool rtl = false;
  Str classes;
  Str label;
  Fn<void(Str value)> on_value_change;  // valid during the call only: copy it to keep it, e.g. [s](Str v) { s.set(String(v)); }
  void own();  // component() calls it: copies a String value (overlay::Controlled)
};
```

Configuration for `RadioGroup`:

- `default_value`: initial checked value in uncontrolled mode (empty string by default, meaning no item is checked).
- `value`: `overlay::Controlled<Str>` (unset by default). Leave unset for uncontrolled state; assign a string to control the checked value externally so user activation invokes `on_value_change` without mutating internal state. Setting `value` without `on_value_change` (when not `disabled`) is flagged in debug builds.
- `disabled`: disables the entire group, adding `data-disabled=""` to the group and disabling every `RadioGroupItem` (`false` by default).
- `required`: adds `aria-required="true"` to the group (`false` by default).
- `orientation`: `Orientation` (`Orientation::Unset` by default). `Horizontal` restricts arrow movement to Left/Right, `Vertical` to Up/Down, and `Unset` accepts all four arrows. When not `Unset`, sets `aria-orientation` on the group and `data-orientation` on both the group and every item.
- `loop`: wraps arrow navigation from the last enabled item back to the first and vice versa (`true` by default).
- `rtl`: sets `dir="rtl"` on the group and swaps Left/Right arrow direction (`false` by default; an inherited `dir="rtl"` from an ancestor also swaps Left/Right).
- `classes`: utility classes merged after `kRadioGroup` (`grid gap-2`) on the group container.
- `label`: accessible name applied as `aria-label` on the group element when non-empty.
- `on_value_change`: `Fn<void(Str value)>` called when the user selects a different item. The `Str` argument is valid only during the callback; copy it into a `String` to retain it.

```cpp
struct RadioGroupItemProps {
  Str value;
  Str id;
  bool disabled = false;
  bool invalid = false;
  Str label;
  Str classes;
  bool operator==(const RadioGroupItemProps& o) const;
};
```

Configuration for `RadioGroupItem`:

- `value`: unique non-empty value identifying this option within the enclosing `RadioGroup`. An empty `value` never matches as checked.
- `id`: optional element `id` for associating an external `Label` via `html_for`.
- `disabled`: disables this individual item in addition to any group-level `disabled` flag (`false` by default).
- `invalid`: adds `aria-invalid="true"` to the radio button (`false` by default).
- `label`: optional `aria-label` applied directly to the radio button when no visible `Label` names it.
- `classes`: utility classes merged after `kRadioGroupItem` (plus `border-primary` when checked or `border-muted-foreground` when unchecked).

Example (`type_RadioGroupProps.inc`):

```cpp
#include "ui/components/label.h"
#include "ui/components/radio_group.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return RadioGroup({.default_value = "comfortable", .label = "Density"},
      div("flex items-center gap-3",
          RadioGroupItem({.value = "comfortable", .id = "rg-comfortable"}),
          Label({.for_id = "rg-comfortable"}, "Comfortable")),
      div("flex items-center gap-3",
          RadioGroupItem({.value = "compact", .id = "rg-compact"}),
          Label({.for_id = "rg-compact"}, "Compact")),
      div("flex items-center gap-3",
          RadioGroupItem({.value = "archive", .id = "rg-archive", .disabled = true}),
          Label({.for_id = "rg-archive"}, "Archive")));
}
```

Mounts an uncontrolled `RadioGroup` (`default_value = "comfortable"`) with three `RadioGroupItem` medallions paired with `Label` elements, showing the checked inner-dot state, the unchecked idle border, and a disabled third item.

```cpp
// RadioGroupItemProps member
bool operator==(const RadioGroupItemProps& o) const;
```

Value equality operator comparing all six fields of `RadioGroupItemProps` (`value`, `id`, `disabled`, `invalid`, `label`, and `classes`, with string views compared by pointer and length) so `RadioGroupItem` can skip reconciling unchanged radio items during parent re-renders.

Example (`RadioGroupItemProps_operator.inc`):

```cpp
#include "ui/components/radio_group.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

decltype(auto) example(const RadioGroupItemProps& self) {
  return self.operator==(RadioGroupItemProps{.value = "weekly"});
}
```

Compares an existing `RadioGroupItemProps` against a freshly constructed `RadioGroupItemProps{.value = "weekly"}` using `operator==`, illustrating the exact six-field comparison used by component memoization to skip redundant re-renders.

```cpp
template<typename... C> LibraryNode<detail::RadioGroup> RadioGroup(const RadioGroupProps& p, C&&... children);
```

Context provider and roving focus container (`RadioGroup({...}, ...)`). Emits `<div role="radiogroup" data-slot="radio-group">` styled with `kRadioGroup` merged with `classes`, optionally attaching `aria-required="true"`, `aria-label`, `aria-orientation`, `data-orientation`, `data-disabled=""`, and `dir="rtl"`. Supplies checked state and roving-focus tracking to descendant `RadioGroupItem` components.

```cpp
template<typename... C> LibraryNode<detail::RadioGroupItem> RadioGroupItem(const RadioGroupItemProps& p, C&&... children);
```

Radio button (`RadioGroupItem({...})`) consuming the enclosing `RadioGroup` context. Emits `<button type="button" role="radio" data-slot="radio-group-item" value="..." aria-checked="true"|"false" data-state="checked"|"unchecked">` styled with `kRadioGroupItem` (`size-[22px]` circular medallion) plus `border-primary` when checked or `border-muted-foreground` when unchecked.

While checked, mounts `<span data-slot="radio-group-indicator" data-state="checked">` containing `icons::Circle` (`kRadioGroupIndicatorIcon = "size-full fill-primary"`). When disabled (from either the group or the item), attaches `data-disabled=""` and the `disabled` attribute on the button (and `data-disabled=""` on the indicator when checked) and skips binding a click handler. Clicking an already-checked item does nothing.

Example: `type_RadioGroupProps.inc`, above.
