# `ui/components/multi_select.h`

Pill-based multi-select combobox with inline search, Backspace pill removal, optional custom tag creation, and selection caps in `namespace iw::ui::components`.

`MultiSelect` renders a wrapping bordered input container (`data-slot="multi-select"`) holding removable pills for each active value beside an inline `role="combobox"` `<input>`. When focused or clicked, it mounts a top-layer `role="listbox"` (`aria-multiselectable="true"`) anchored beneath the control via `overlay::Portal`, `overlay::use_dismissable_layer`, and `overlay::AnchoredContent` (`ui/overlay.h`). All options, active values, and string props are snapshotted into the frame arena before `MultiSelect` returns, so stack-allocated option arrays (sized with `IW_COUNT` from `base/core.h`) and temporary strings are safe. Call `MultiSelect` directly without `component`. For single-value selection, see [`Select`](select.md) or [`NativeSelect`](native_select.md).

Public signatures share `u32` (`base/core.h`), `Str` (`base/str.h`), `Slice` (`base/array.h`), `Fn` (`base/fn.h`), `Node` and `Site` (`ui/tree.h`), and `overlay::Controlled` (`ui/overlay.h`).

```cpp
struct MultiSelectOption {
  Str value;
  Str label;
  bool disabled = false;
};
```

One selectable entry in `MultiSelectProps::options`:

| Field | What it does | Default |
|---|---|---|
| `value` | Unique non-empty selection value stored in the active selection and passed to `on_value_change`. Empty strings are ignored in selections | empty (`""`) |
| `label` | Text shown in the listbox row and on the corresponding pill; falls back to `value` when empty | empty (`""`) |
| `disabled` | Marks the row `data-disabled=""` and `aria-disabled="true"`, skips it during keyboard navigation, and rejects selection via click, `Enter`, or comma creation (even when `creatable` is `true`) | `false` |

Filtering matches ASCII case-insensitive substrings against both `label` and `value`. When `creatable` is `true`, typed tokens are matched ASCII case-insensitively against `value` first, then `label`, canonicalizing matches to the option's `value` and blocking matches against disabled options.

```cpp
struct MultiSelectProps {
  Slice<const MultiSelectOption> options;
  overlay::Controlled<Slice<const Str>> value;
  Slice<const Str> default_value;
  bool creatable = false;
  bool disabled = false;
  bool invalid = false;
  u32 max_selected = 0;
  Str placeholder = "Select items...";
  Str empty = "No matching items.";
  Str label;
  Str id;
  Str classes;
  Fn<void(Slice<const Str>)> on_value_change;  // valid during the call only: copy strings to keep them
  Site site = {__builtin_FILE(), __builtin_LINE(), __builtin_COLUMN()};
};
```

Configuration struct passed to `MultiSelect`:

| Field | What it does | Default |
|---|---|---|
| `options` | `Slice<const MultiSelectOption>` of predefined choices; snapshotted with all strings before `MultiSelect` returns | empty |
| `value` | `overlay::Controlled<Slice<const Str>>`. Unset runs uncontrolled internal state; set runs controlled mode, deduplicating and skipping empty entries each render (caller-supplied values are not truncated to `max_selected`). In debug builds (`IW_DEBUG`), setting `value` without `on_value_change` while `!disabled` logs a one-time warning | unset |
| `default_value` | Initial uncontrolled selection read only on mount; skips empty strings, deduplicates preserving order, and stops once `max_selected` items are collected when `max_selected > 0` | empty |
| `creatable` | When `true`, typing trimmed text that does not ASCII-case-insensitively equal an existing option's `value` or `label` and is not already selected appends a `Create "<text>"` row with `icons::Plus`; pressing `Enter` (even after `Escape` closes the popup) or typing `,` commits tokens | `false` |
| `disabled` | Disables the input, pill remove buttons, and control clicks; adds `data-disabled=""` to the outer control and keeps the popup closed | `false` |
| `invalid` | Sets `aria-invalid="true"` on both the outer `data-slot="multi-select"` container and the `<input>` | `false` |
| `max_selected` | Maximum number of selected values; `0` means unlimited. Once `selected.len >= max_selected`, unselected rows and any `Create` row become disabled while already-selected items can still be toggled off | `0` |
| `placeholder` | Hint text on `<input>`, shown only when no pills are selected; also used as fallback `aria-label` when `label` is empty (falling back further to `"Multi-select"`) | `"Select items..."` |
| `empty` | Status message rendered inside `<div role="status">` when no rows match the current query | `"No matching items."` |
| `label` | Explicit `aria-label` applied to both the combobox `<input>` and the open `role="listbox"` | empty (`""`) |
| `id` | Element `id` attached to `<input>` so an external [`Label`](label.md) can target it via `for_id` | empty (`""`) |
| `classes` | Extra utility classes merged onto the outer `data-slot="multi-select"` container after the default control styling | empty (`""`) |
| `on_value_change` | `Fn<void(Slice<const Str>)>` fired whenever selection changes. The slice and its `Str` elements are valid only during the callback; copy strings to retain them. Synchronously unmounting `MultiSelect` inside the callback is safe | empty |
| `site` | Call-site `Site` token defaulted via compiler builtins (`__builtin_FILE`, `__builtin_LINE`, `__builtin_COLUMN`) | current call site |

```cpp
inline Node* MultiSelect(const MultiSelectProps& p);
```

Plain wrapper function (call directly without `component`) that validates controlled props in debug builds, snapshots `options`, `value`, `default_value`, and string fields into the frame arena, and mounts the stateful multi-select combobox.

- **DOM and ARIA structure**: emits `<div data-slot="multi-select-root" class="relative w-full">` holding the outer control `<div data-slot="multi-select">` and, while open, a portalled popup. Each active item renders `<span data-slot="multi-select-pill">` (showing the matching option's `label`, or the raw value for custom tags, keyed by `hash_of(value) | 1`) with `<button type="button" data-slot="multi-select-remove" aria-label="Remove <label>">` containing a decorative `icons::X` (`aria-hidden="true"`). The inline `<input type="text" role="combobox" data-slot="multi-select-input">` sets `aria-expanded` (`"true"` / `"false"`), `aria-autocomplete="list"`, and while open adds `aria-controls` and `aria-activedescendant`.
- **Popup placement and dismissal**: unmounted while closed. While open, `overlay::Portal` (`slot = "multi-select-portal"`) and `overlay::AnchoredContent` (`align = Start`, `side_offset = 4`, `collision_padding = 8`, `name = "multi-select"`) position `<div role="listbox" aria-multiselectable="true" data-slot="multi-select-content" data-state="open">` matching at least `--ui-multi-select-trigger-width` and bounded by `--ui-multi-select-content-available-height`. Pointer presses inside the outer control keep the popup open; outside interactions dismiss it via `overlay::use_dismissable_layer`. Clicking a listbox option prevents focus loss, toggles selection without closing the popup, and clears the query if non-empty or if the row was a `Create` action.
- **Keyboard and IME handling**: active IME composition (`ime.active`) suppresses keydown interception. Focusing or left-clicking the control opens the popup and highlights the first enabled row. `ArrowDown` and `ArrowUp` open the popup when closed or step between enabled rows without wrapping; `Home` and `End` jump to the first or last enabled row while open; `Enter` and `KpEnter` toggle the highlighted row (or commit trimmed text when `creatable` is `true` and the popup is closed or has no enabled match) and clear any non-empty query; `Backspace` on an empty query removes the last pill; `Escape` closes an open popup without clearing the query. When `creatable` is `true`, pasting or typing commas splits each segment before `,` into trimmed, canonicalized tokens up to `max_selected` and leaves the trailing segment in the input.

Example (`tags.inc`):

```cpp
#include "ui/components/multi_select.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  static constexpr MultiSelectOption tags[] = {
      {"ui", "UI"}, {"layout", "Layout"}, {"paint", "Paint"}};
  static constexpr Str initial[] = {"ui"};
  return MultiSelect({.options = {tags, IW_COUNT(tags)},
                          .default_value = {initial, IW_COUNT(initial)},
                          .creatable = true,
                          .placeholder = "Add tags...",
                          .label = "Tags"});
}
```

Mounts an uncontrolled, creatable `MultiSelect` with three predefined `MultiSelectOption` entries (`"ui"` / `"UI"`, `"layout"` / `"Layout"`, `"paint"` / `"Paint"`) sized via `IW_COUNT`, `"ui"` preselected via `default_value`, `placeholder = "Add tags..."`, and `label = "Tags"`. Opening the combobox reveals the selected `UI` pill inside the control and the anchored listbox below with `UI` checked and highlighted.
