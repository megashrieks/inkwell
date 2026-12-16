# `ui/components/select.h`

Custom-styled dropdown listbox control with item-aligned or anchored popup placement.

`Select` displays a combobox trigger button and, only while open, mounts a modal top-layer listbox populated from a `Slice<const NativeSelectOption>` (`ui/components/native_select.h`). All option strings and prop strings are snapshotted before `Select` returns, so stack-allocated option arrays and temporary strings are safe. Both uncontrolled (`default_value`) and controlled (assigning `value` as an `overlay::Controlled<Str>` with `on_value_change`, copying the callback's `Str` into a `String`) patterns are supported, alongside an optional hidden `<input>` for form submission. For selecting multiple values with removable pills, inline search, and optional custom tags, see [`MultiSelect`](multi_select.md).

Call `Select` directly without `component`; its `SelectProps::site` field captures a `Site` token automatically, and `SelectContentProps` defaults anchored placement to `SideBottom` and `overlay::AnchoredAlign::Start`. The example below also uses `use_state_with`.

```cpp
enum class SelectPosition : u8 {
  ItemAligned, Anchored
};
```

Controls how `Select` places its open listbox relative to the trigger button:

- `ItemAligned`: default placement. After layout and revealing the selected row inside the viewport, aligns the selected option's vertical center with the trigger's center (clamped to the viewport bounds) and compensates viewport scroll when clamped.
- `Anchored`: places the listbox beside the trigger through `overlay::AnchoredContent` using `SelectContentProps::side`, `align`, `side_offset`, and `align_offset`, with collision flipping and shifting.

```cpp
struct SelectContentProps {
  SelectPosition position = SelectPosition::ItemAligned;
  Side side = SideBottom;
  overlay::AnchoredAlign align = overlay::AnchoredAlign::Start;
  f32 side_offset = 4;
  f32 align_offset = 0;
  Str classes;
  bool operator==(const SelectContentProps&) const = default;
};
```

Popup positioning and styling options stored in `SelectProps::content`:

- `position`: `SelectPosition::ItemAligned` (default) or `SelectPosition::Anchored`.
- `side`: preferred side of the trigger when `position == SelectPosition::Anchored` (`SideBottom` by default).
- `align`: alignment along the trigger edge when `Anchored` (`overlay::AnchoredAlign::Start` by default).
- `side_offset`: gap in px between trigger and listbox when `Anchored` (`4` by default).
- `align_offset`: shift in px along the alignment axis when `Anchored` (`0` by default).
- `classes`: utility classes merged after `kSelectContent` (`relative z-50 min-w-[8rem] overflow-hidden rounded-none border border-border bg-popover text-popover-foreground shadow-lg`, including both `data-[state=open]:animate-in` / `fade-in-0` / `zoom-in-95` and `data-[state=closed]:animate-out` / `fade-out-0` / `zoom-out-95`).
- `operator==`: defaulted member-wise equality (`= default`) used for memoizing popup props.

```cpp
enum class SelectVariant : u8 {
  Default, Inline, Icon
};
```

Visual trigger presentation passed to `SelectProps::variant`:

- `Default`: standard `h-8` (`32px`) trigger (`data-variant="default"`) showing the optional active option icon (`16px`), selected label or placeholder (`select-value`), and trailing `icons::ChevronDown`.
- `Inline`: compact borderless inline trigger (`data-variant="inline"`, `h-auto`, `font-medium`, `14px` leading icon and chevron) suitable for toolbar and prose-aligned controls.
- `Icon`: `size-8` (`32px` square) bordered icon-only trigger (`data-variant="icon"`) displaying the active option's `icon`, falling back to `SelectProps::trigger_icon`, then `icons::ChevronDown`. When `SelectProps::label` is empty, `aria-label` falls back to the active option label or placeholder text.

```cpp
struct SelectProps {
  Slice<const NativeSelectOption> options;
  overlay::Controlled<Str> value;
  Str default_value;
  bool disabled = false, required = false, invalid = false;
  Str name, id, label, placeholder, classes;
  Fn<void(Str)> on_value_change;  // valid during the call only: copy it to keep it, e.g. [s](Str v) { s.set(String(v)); }
  SelectContentProps content;
  SelectVariant variant = SelectVariant::Default;
  IconId trigger_icon = icons::None;
  u64 options_revision = 0;
  u64 key = 0;
  Site site = {__builtin_FILE(), __builtin_LINE(), __builtin_COLUMN()};
};
```

Configuration for `Select`:

- `options`: `Slice<const NativeSelectOption>` listing selectable rows (`value`, `label`, `group`, `disabled`, `icon`). Consecutive options sharing a non-empty `group` name are rendered inside one labeled `role="group"` block.
- `value`: `overlay::Controlled<Str>` (unset by default). Leave unset for uncontrolled state; assign a string to display `value` and invoke `on_value_change` without mutating local state.
- `default_value`: initial selected option value when `value` is unset (empty by default).
- `disabled`: disables the trigger (and hidden form field, if named) and closes any open popup (`false` by default).
- `required`: sets `aria-required="true"` on the trigger (`false` by default).
- `invalid`: sets `aria-invalid="true"` on the trigger, applying `aria-invalid:border-destructive` (`false` by default).
- `name`: when non-empty, mounts a hidden `<input type="hidden" name="..." value="..." aria-hidden="true">` (also marked `disabled` when `disabled = true`).
- `id`: explicit `id` for the trigger button; when empty, an auto-generated id is used.
- `label`: optional `aria-label` for the trigger button (when empty and `variant == SelectVariant::Icon`, falls back to the active option text or placeholder).
- `placeholder`: fallback text shown inside `select-value` when no option matches the current value, attaching `data-placeholder=""` on the trigger.
- `classes`: utility classes merged after the active variant's trigger classes (`kSelectTrigger`, `kSelectTriggerInline`, or `kSelectTriggerIcon`) on the trigger button.
- `on_value_change`: `Fn<void(Str value)>` invoked when the user selects a different enabled option. The `Str` argument is valid only during the callback; copy it into a `String` to retain it.
- `content`: `SelectContentProps` configuring popup placement and styling.
- `variant`: `SelectVariant` selecting the trigger presentation (`SelectVariant::Default` by default).
- `trigger_icon`: fallback `IconId` (`ui/icons.h`, `icons::None` by default) shown by `SelectVariant::Icon` when the active option has no `icon` (falls back to `icons::ChevronDown` when also `icons::None`).
- `options_revision`: optional non-zero revision counter (`0` by default). When `0`, `Select` hashes `options` to detect changes; when non-zero, increment it after mutating `options` (debug builds validate that unchanged revisions match the content hash).
- `key`: stable key applied to the returned node when non-zero, for keyed lists (`0` by default).
- `site`: `Site` call-site token defaulted via compiler builtins.

```cpp
inline Node* Select(const SelectProps& p);
```

Plain wrapper (call directly without `component`) that copies string props and snapshots `options` before mounting its stateful root.

- **Trigger**: renders `<button type="button" role="combobox" data-slot="select-trigger" data-variant="default"|"inline"|"icon" aria-haspopup="listbox" aria-expanded="true"|"false" data-state="open"|"closed">`. `Default` and `Inline` render an optional leading decorative option icon, `<span data-slot="select-value">`, and a trailing `icons::ChevronDown`; `Icon` renders a single square icon button (`active option icon`, else `trigger_icon`, else `icons::ChevronDown`). Adds `aria-controls` only while open, `data-placeholder=""` when no option matches, `data-disabled=""` and `disabled` when disabled, and `aria-label` (explicit `label`, or displayed text for `SelectVariant::Icon`), `aria-required="true"`, or `aria-invalid="true"` when set. While closed, printable keys run type-ahead selection without opening (`Space` continues an active type-ahead sequence); otherwise `Enter`, `Space`, `ArrowDown`, and `ArrowUp` open the listbox.
- **Listbox popup**: unmounted while closed. When open (or animating out via `use_presence`), renders inside `select-portal` as a modal `<div role="listbox" aria-orientation="vertical" data-slot="select-content" data-state="open"|"closed">` wrapping `<div data-slot="select-viewport" data-select-viewport="" class="max-h-[45vh] overflow-y-auto p-1">`. Overflowing lists show hover/click scroll overlays (`select-scroll-up-button` and `select-scroll-down-button`). Groups emit `<div role="group" aria-label="..." data-slot="select-group">` with `<div data-slot="select-label" aria-hidden="true">`. Each row is `<div role="option" data-slot="select-item" aria-selected="true"|"false" data-state="checked"|"unchecked">` (with `data-disabled=""` and `aria-disabled="true"` when disabled), showing an optional leading `16px` decorative `icon` before its label; the selected row renders `<span data-slot="select-item-indicator" aria-hidden="true">` containing `icons::Check`. Opening focuses the selected option (else the first enabled option), pointer and arrow navigation move focus directly without rebuilding the list, and closing returns focus to the trigger.

Example (`edition.inc`):

```cpp
#include "ui/components/select.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  constexpr NativeSelectOption editions[] = {{"paper", "Paperback"}, {"cloth", "Hardcover"}};
  auto edition = use_state_with([] { return String(); });
  // v is valid only during the call: copy it into a String to keep it.
  return Select({.options = {editions, 2}, .value = edition.get().str(),
                     .required = true, .invalid = edition.get().str().empty(), .name = "edition",
                     .label = "Book edition", .placeholder = "Choose an edition",
                     .on_value_change = [edition](Str v) { edition.set(String(v)); },
                     .content = {.position = SelectPosition::Anchored}});
}
```

Mounts a controlled, required `Select` with `SelectPosition::Anchored` and an empty initial `String` state, so `invalid = true` highlights the trigger border in the destructive color while displaying the `"Choose an edition"` placeholder.
