Composite field that wraps an `Input` or `Textarea` together with leading,
trailing, header, or footer addons inside one bordered box. `InputGroup` draws
the outer border, focus-visible ring, and invalid border based on the child
with `data-slot="input-group-control"` (`InputGroupInput`,
`InputGroupTextarea`, or any custom control tagged with that slot), so invalid
or focused states on an addon do not turn the whole field red.

Place `InputGroupAddon` children after `InputGroupInput` or
`InputGroupTextarea` in code order so keyboard focus reaches the field first;
`InputGroupAlign` uses CSS `order-first` and `order-last` to position start
and end addons visually around the control. Including `input_group.h` also
brings in `ButtonVariant` (`ui/components/button.h`) and `InputProps`
(`ui/components/form.h`).

## InputGroupAlign

Where an `InputGroupAddon` sits relative to the group's control (written to
`data-align`):

- `InlineStart` (`"inline-start"`): leading edge beside the control
  (`order-first`, `ps-3`, negative start margin for buttons and `kbd`).
- `InlineEnd` (`"inline-end"`): trailing edge beside the control
  (`order-last`, `pe-3`, negative end margin for buttons and `kbd`).
- `BlockStart` (`"block-start"`): full-width header row above the control
  (`order-first`, switches the parent `InputGroup` to `h-auto flex-col`).
- `BlockEnd` (`"block-end"`): full-width footer row below the control
  (`order-last`, switches the parent `InputGroup` to `h-auto flex-col`).
- `Count`: sentinel enumerator (`4`) sizing internal class tables; not a valid
  alignment value.

## type_InputGroupAlign.inc

Assigns `InputGroupAlign::InlineStart` to a `constexpr` variable to select the
leading inline addon position (the default for `InputGroupAddonProps::align`),
which places the addon visually at the start edge via `order-first`.

## InputGroupButtonSize

Compact button sizes tailored to sit inside an `InputGroupAddon` (written to
`data-size`):

- `Xs` (`"xs"`): 24 px tall (`h-6`), 8 px horizontal padding, 4 px rounded
  corners (`calc(var(--radius) - 5px)` where `--radius` is 9 px), 14 px icons.
- `Sm` (`"sm"`): 32 px tall (`h-8`), 10 px horizontal padding, 7 px rounded
  corners (`rounded-md`).
- `IconXs` (`"icon-xs"`): 24x24 px square icon button (`size-6`), 4 px corners,
  zero padding.
- `IconSm` (`"icon-sm"`): 32x32 px square icon button (`size-8`), zero padding.
- `Count`: sentinel enumerator (`4`) sizing internal class tables; not a valid
  size value.

## type_InputGroupButtonSize.inc

Assigns `InputGroupButtonSize::Xs` to a `constexpr` variable to select the
compact 24 px text-and-icon button size (the default for
`InputGroupButtonProps::size`), suited for inline actions inside a 36 px input
group.

## InputGroupPartProps

Props shared by `InputGroup` and `InputGroupText`. Its single `classes` field
(default empty) appends utility classes after the part's built-in border,
layout, or typography classes so yours win on conflict. Pass `{}` for defaults
or `{.classes = "..."}` to customize width, spacing, or alignment.

## InputGroup

Outer container (`<div>`, `data-slot="input-group"`, `role="group"`, named
`group/input-group`) taking an `InputGroupPartProps` and children. It
draws one shared border (`rounded-md`, `h-9` 36 px for single-line inputs,
expanding to `h-auto` for textareas or block addons).
It shows a 2 px foreground ring when its `input-group-control` child matches
`:focus-visible` and a destructive border when that control sets
`aria-invalid="true"`. To dim addons when disabling a group, chain
`->data("disabled", "true")` on `InputGroup` alongside `.disabled = true` on
the control.

## InputGroup.inc alt="Three input groups stacked vertically: a search bar with a magnifying glass icon on the left, placeholder Search notes..., and 12 results on the right; an invalid group containing 99999 and trailing text port framed in a red border; and a disabled group containing dimmed readonly-token with a dimmed lock icon and Locked on the right" width=360

Demonstrates three `InputGroup` states stacked in a `div`: a search bar
with a leading `icons::Search` (`icon`) and trailing `"12 results"`
`InputGroupText`, an invalid input turning the group border destructive, and a
disabled group using `->data("disabled", "true")` so the lock icon and label
dim with the input.

## InputGroupAddonProps

Options for `InputGroupAddon`:

- `align` (`InputGroupAlign`, default `InlineStart`): edge where the addon
  sits (`InlineStart`, `InlineEnd`, `BlockStart`, or `BlockEnd`).
- `classes` (`Str`, default empty): extra utility classes merged after the
  alignment defaults (for example `"border-b"`, `"border-t"`, or
  `"justify-between"` on block addons).

## InputGroupAddon

Container (`<div>`, `role="group"`, `data-slot="input-group-addon"`,
`data-align`) for icons, `InputGroupText`, `Kbd`, or `InputGroupButton`
elements inside an `InputGroup`. Clicking anywhere on the addon that is not
inside a `<button>` focuses the first `<input>` in the parent `InputGroup`
(clicking an addon beside an `InputGroupTextarea` does not move focus). Addons
dim to 50% opacity when the parent `InputGroup` carries `data-disabled="true"`.

## type_InputGroupAddonProps.inc alt="Two input groups stacked vertically: an inline group with a globe icon on the left, placeholder workspace in the middle, and .example.com on the right; and a stacked block group with a top header Quick reply separated by a hairline, placeholder Write a quick note... in the middle, and a bottom footer Press Enter to send separated by a hairline" width=360

Shows all four `InputGroupAlign` values across two `InputGroup`s: `InlineStart`
(`icons::Globe`) and `InlineEnd` (`".example.com"`) in the top field, and
`BlockStart` (`"Quick reply"`, `border-b`) plus `BlockEnd` (`"Press Enter to
send"`, `border-t`) in the bottom field, which turns the group into a column.

## InputGroupButtonProps

Options for `InputGroupButton`:

- `variant` (`ButtonVariant`, default `ButtonVariant::Ghost`): visual button
  style from `ui/components/button.h`.
- `size` (`InputGroupButtonSize`, default `InputGroupButtonSize::Xs`): compact
  group button size (`Xs`, `Sm`, `IconXs`, or `IconSm`).
- `classes` (`Str`, default empty): utility classes merged last after the
  button and group-size classes.
- `disabled` (`bool`, default `false`): disables the button.
- `label` (`Str`, default empty): sets `aria-label` when non-empty (required
  for icon-only `IconXs` and `IconSm` buttons).
- `on_click` (`Fn<void()>`): click callback.

## InputGroupButton

Compact `<button type="button">` styled to fit inside an `InputGroupAddon`
without submitting an enclosing `<form>`. Combines `Button`'s base and variant
classes with `kInputGroupButton` and the chosen `InputGroupButtonSize`, setting
`data-size` to `"xs"`, `"sm"`, `"icon-xs"`, or `"icon-sm"`. Inside inline
addons, negative edge margins pull edge buttons slightly outward so they sit
flush against the group's rounded border.

## type_InputGroupButtonProps.inc alt="Two input groups stacked vertically: the first holds https://inkwell.example/doc with a compact ghost Copy button and copy icon on the right; the second holds placeholder Filter messages... with a compact X icon button and a small filled Go button on the right" width=360

Demonstrates `InputGroupButton` sizes and variants inside `InlineEnd` addons:
a default ghost `Xs` button with `icons::Copy` (`"Copy"`), an `IconXs` button
using `icons::X` with an accessible `label` (`"Clear filter"`), and a filled
`ButtonVariant::Default` `Sm` button (`"Go"`).

## InputGroupText

Renders a muted flex `<span>` (`kInputGroupText`, 14 px `text-muted-foreground`
with 8 px gap and `pointer-events-none` on default 16 px SVGs) for static
prefixes, suffixes, units, or status counters inside an `InputGroupAddon`.

## InputGroupText.inc alt="Two input groups stacked vertically: a numeric price field with $ on the left, placeholder 0.00 in the middle, and USD on the right; and a URL field with a link icon and https:// on the left and placeholder team-notes on the right" width=360

Shows `InputGroupText` used for static affixes inside `InputGroupAddon`:
currency prefix `"$"` and suffix `"USD"` flanking a numeric input, and an icon
(`icons::Link`) paired with `"https://"` at the start of a URL input.

## InputGroupInput

Single-line input helper taking `InputProps` (`ui/components/input.h`). It
delegates to `Input` after merging `kInputGroupInput` (removing border,
corners, background, shadow, and individual focus ring while adding `flex-1`)
and marks the `<input>` with `data-slot="input-group-control"` so the parent
`InputGroup` owns the border, focus ring, and invalid state.

## InputGroupInput.inc alt="A single-line search input group highlighted with a bold outer focus ring around the entire box, showing a magnifying glass icon on the left, focused placeholder Find in files... with a cursor in the middle, and 0 / 0 on the right" focus=#find-in-files width=360

Shows `InputGroupInput` focused inside an `InputGroup`: because the `<input>`
strips its own focus ring and carries `data-slot="input-group-control"`, the
outer `InputGroup` draws the 2 px foreground focus ring around the entire
field and both addons.

## InputGroupTextarea

Multi-line textarea helper taking `InputProps` (`ui/components/input.h`). It
delegates to `Textarea` (`ui/components/textarea.h`) after merging
`kInputGroupTextarea` (`flex-1 resize-none rounded-none border-0 bg-transparent
py-3 shadow-none focus-visible:ring-0`) and marks the `<textarea>` with
`data-slot="input-group-control"`, automatically switching the parent
`InputGroup` from `h-9` to `h-auto`.

## InputGroupTextarea.inc alt="A multi-line input group box with a top header Release notes separated by a hairline, a placeholder Write a release note... in the middle text area, and a bottom footer separated by a hairline showing 0 / 280 on the left and a compact filled Post button with a paper-plane icon on the right" width=360

Pairs `InputGroupTextarea` with `BlockStart` and `BlockEnd` addons inside one
`InputGroup`: a `"Release notes"` header above the auto-sizing textarea, and a
footer row using `"justify-between"` to place `"0 / 280"` on the left and a
compact filled `"Post"` `InputGroupButton` (`icons::Send`) on the right.
