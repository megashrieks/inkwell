# `ui/components/native_select.h`

Select-only ARIA combobox (`role="combobox"`, `aria-haspopup="listbox"`, `aria-activedescendant`) anchored on the overlay primitives (`ui/overlay.h`). Its sharp-cornered (`rounded-none`), full-border trigger (transparent border at rest that reveals a `border-foreground/50` border on hover or focus) measures the widest option so the field never jumps horizontally when the selection changes, and its top-layer popup virtualizes long option lists while keeping keyboard focus on the trigger.

Closed and focused, Space, F4, and Alt+Up/Alt+Down open the popup; on desktop platforms where arrows change a closed select directly, ArrowUp, ArrowDown, Home, End, and 1-second type-ahead (repeated letters cycle) update the choice immediately, while platforms whose native selects open on arrows open the popup instead. Once open, arrows, Home, End, PageUp, PageDown, and type-ahead move the highlight (skipping disabled options), Enter, Space, F4, Alt+Up/Alt+Down, and Tab confirm the highlighted option (Tab also advances focus), and Escape or an outside pointer press cancels without changing the value. Call `NativeSelect({...})` directly rather than through `component`: the wrapper function snapshots the caller's option slice and strings into region memory before returning. The examples below use `div`, `use_state`, `String`, `Str`, `Slice` (`base/array.h`), `u64`, `Site`, and `IW_COUNT`.

```cpp
enum class NativeSelectSize : u8 {
  Default, Sm
};
```

Trigger height preset passed to `NativeSelectProps::size`:

- `NativeSelectSize::Default`: standard 32 px (`h-8`) trigger (`data-size="default"`), suitable for regular form fields and dialogs.
- `NativeSelectSize::Sm`: compact 28 px (`h-7`) trigger (`data-size="sm"`), sized to align with dense toolbars and table headers.

Example (`type_NativeSelectSize.inc`):

```cpp
#include "ui/components/native_select.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

constexpr auto example = NativeSelectSize::Sm;
```

Assigns `NativeSelectSize::Sm` to configure a compact 28 px (`h-7`) trigger height inside dense toolbars or table headers, contrasting with the standard 32 px (`h-8`) `NativeSelectSize::Default` trigger preset used in regular forms.

```cpp
struct NativeSelectOption {
  Str value;
  Str label;
  Str group;
  bool disabled = false;
  IconId icon = icons::None;
};
```

Single option entry passed in `NativeSelectProps::options`:

- `value`: machine value matched against `value` / `default_value` and reported to `on_value_change`.
- `label`: visible option text; falls back to `value` when empty.
- `group`: optgroup heading text; consecutive options sharing the same non-empty `group` are wrapped in one `role="group"` container with a `kNativeSelectGroupLabel` header. Leave empty for ungrouped options.
- `disabled`: marks the option non-interactive (`aria-disabled="true"`, `data-disabled=""`, `opacity-50`) and skips it during keyboard and type-ahead navigation (`false` by default).
- `icon`: optional `IconId` (`ui/icons.h`, `icons::None` by default). When not `icons::None`, renders a decorative 16 px leading icon in both the option row and the trigger while selected, and adds 24 px to widest-option trigger width measurement.

```cpp
struct NativeSelectProps {
  Slice<const NativeSelectOption> options;
  overlay::Controlled<Str> value;
  Str default_value;
  NativeSelectSize size = NativeSelectSize::Default;
  bool disabled = false;
  bool invalid = false;
  Str id;
  Str label;
  Str classes;
  Fn<void(Str value)> on_value_change;  // valid during the call only: copy it to keep it, e.g. [s](Str v) { s.set(String(v)); }
  u64 options_revision = 0;
  u64 key = 0;
  Site site = {__builtin_FILE(), __builtin_LINE(), __builtin_COLUMN()};
};
```

Configuration for `NativeSelect`:

- `options`: `Slice<const NativeSelectOption>` snapshotted (rows plus `value`, `label`, and `group` strings) before `NativeSelect(...)` returns.
- `value`: `overlay::Controlled<Str>` (unset by default). Leave unset for uncontrolled state; assign a value to drive selection externally (with no automatic fallback if absent), so `NativeSelect` never mutates internal selection state.
- `default_value`: initial value when `value` is unset; falls back to the first enabled option if no option matches.
- `size`: `NativeSelectSize` controlling trigger height (`NativeSelectSize::Default`, 32 px, by default).
- `disabled`: disables the trigger (`disabled` attribute, switching the trigger to `disabled:bg-muted disabled:border-transparent disabled:text-muted-foreground`; `false` by default).
- `invalid`: sets `aria-invalid="true"`, coloring the full trigger border `border-destructive` with a 1 px `ring-destructive` focus-visible ring (`false` by default).
- `id`: element ID attached to the trigger so a `<label htmlFor>` can name and focus it.
- `label`: sets `aria-label` when no external `<label>` names the combobox.
- `classes`: utility classes merged last onto the trigger after `kNativeSelect`.
- `on_value_change`: callback receiving the newly selected `Str` value. The view is valid only during the call; copy it into a `String` (for example `[s](Str v) { s.set(String(v)); }`) if you keep it.
- `options_revision`: monotonic `u64` revision (`0` by default). When `0`, every caller render scans all option strings to detect in-place edits; pass a nonzero model revision and increment it on edits for an O(1) check in release builds (debug builds warn once if bytes change without bumping the revision).
- `key`: optional nonzero `u64` node key supplied before option capture (`0` uses positional identity). Must be unique at that call site within one rendering component instance.
- `site`: `Site` automatically captured at aggregate initialization for call-site identity; leave defaulted.

```cpp
inline Node* NativeSelect(const NativeSelectProps& p);
```

Wrapper function invoked directly as `NativeSelect(props)` (without `component`) so local `options` arrays and strings are hashed and snapshotted into region memory while still alive, before mounting the internal component (`component(detail::native_select, ...)` with optional `->key(p.key)`). Renders a `group/native-select` wrapper containing the trigger (`data-slot="native-select"`), a trailing `ChevronDown` icon (`data-slot="native-select-icon"`), and when open a virtualized `role="listbox"` top-layer popup that mounts only visible rows plus a two-row buffer (pinning offscreen active descendants at their real offset for assistive technology).

Example (`type_NativeSelectOption.inc`):

```cpp
#include "ui/components/native_select.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  static constexpr NativeSelectOption choices[] = {
      {.value = "draft", .label = "Draft", .group = "Workflow"},
      {.value = "review", .label = "In review", .group = "Workflow"},
      {.value = "ready", .label = "Ready", .group = "Workflow"},
      {.value = "published", .label = "Published", .group = "Archive"},
      {.value = "deprecated", .label = "Deprecated", .group = "Archive", .disabled = true},
  };
  auto status = use_state(String("review"));
  return div("pt-4 pl-6",
      NativeSelect({
          .options = {choices, IW_COUNT(choices)},
          .value = status.get().str(),
          .label = "Status",
          .on_value_change = [status](Str v) { status.set(String(v)); },
      }));
}
```

Builds a controlled `NativeSelect` with two optgroups (`Workflow` and `Archive`) and one disabled entry (`Deprecated`), opening the top-layer listbox to show grouped headers, the checkmark on `In review`, and `on_value_change` copying the borrowed `Str` into `String` state.
