# `ui/components/theme_picker.h`

Searchable theme and appearance-mode picker wired directly to the active `Runtime` theme controller (`use_theme`, `ui/runtime.h`).

`ThemePicker` lists all 206 themes from `themes()` (`ui/theme.h`) under three group headers: `Light and dark (43)`, `Dark only (105)`, and `Light only (58)`. Typing in the search input filters by ASCII case-folded substring on `ThemeRow::name` and hides empty groups. Each theme row shows three color swatches (`background`, `primary`, and `foreground` from the palette row the theme displays under the current mode) beside the theme name, plus a checkmark and `aria-current="true"` on the committed row. Moving the highlight (`Up`, `Down`, `Home`, `End`) previews that theme immediately on the window via `Theme::set_row` while keeping keyboard focus in the search input; `Enter` or clicking a row commits it and calls `on_value_change`, while `Escape` (left unprevented so an enclosing `Dialog` still closes) or unmounting restores the previously committed theme. If code outside the picker calls `Theme::set_row`, the picker adopts that theme as committed.

The `Light`, `Dark`, and `System` toggle bar sets `Theme::set_mode` immediately and fires `on_mode_change`; re-clicking the active mode is ignored. Under a single-mode theme (`ThemeGroup::DarkOnly` or `ThemeGroup::LightOnly`), the mode bar is disabled beside a hint naming the theme's only mode. A `Ui` with no `Runtime` renders nothing (debug builds log a warning). Unity builds that include `ui/components/theme_picker.h` must also compile `ui/virtual_list.cpp`.

Public signatures share core types `Node`, `Fn`, `ThemeRow` (`ui/theme.h`), and `ThemeMode` (`ui/runtime.h`); settings persistence pairs them with `theme_mode_name` alongside the `theme_find` and `theme_mode_parse` helpers mentioned in the props example below.

```cpp
struct ThemePickerProps {
  Fn<void(const ThemeRow&)> on_value_change;  // committed (Enter or a click): save row.id
  Fn<void(ThemeMode)> on_mode_change;         // the mode control: save theme_mode_name(mode)
};
```

Callbacks invoked when the user commits a theme or changes the appearance mode.

- `on_value_change` (`Fn<void(const ThemeRow&)>`, empty): called after `Enter` or a row click commits the previewed theme; invoked last so the handler may safely unmount a dialog containing the picker. Persist `ThemeRow::id` rather than a table index, because regenerated tables can reorder rows.
- `on_mode_change` (`Fn<void(ThemeMode)>`, empty): called after the `Light`, `Dark`, or `System` toggle bar switches `Theme::set_mode`. Persist `theme_mode_name(mode)` and reload with `theme_mode_parse`.

Example (`type_ThemePickerProps.inc`):

```cpp
#include "ui/components/theme_picker.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

struct Settings {
  const char* theme_id = "inkwell";
  ThemeMode mode = ThemeMode::System;
};

ThemePickerProps example(Settings* s) {
  // Save the id ("graphite-lime") and the mode; load them with theme_find and theme_mode_parse.
  return {.on_value_change = [s](const ThemeRow& r) { s->theme_id = r.id; },
          .on_mode_change = [s](ThemeMode mode) { s->mode = mode; }};
}
```

Wires `on_value_change` and `on_mode_change` to store the committed `ThemeRow::id` and `ThemeMode` into an application `Settings` struct. Store the string identifier rather than a numeric index so saved preferences stay stable across theme table updates, and reload them at startup with `theme_find` and `theme_mode_parse`.

```cpp
inline Node* ThemePicker(const ThemePickerProps& p);
```

Wrapper builder (call directly without `component`; mounts `detail::theme_picker_view` internally) emitting `<div data-slot="theme-picker">` with a `role="combobox"` search `Input`, a `ToggleGroup` mode bar (`Light`, `Dark`, `System`), and a `h-96` (`384px`) `VirtualList` of `32px` rows (`data-slot="theme-picker-item"`, pinned group headers, and a `role="status"` `"No themes match"` empty state). Always returns a non-null component `Node*` via `component(detail::theme_picker_view, p)`; its mounted `detail::theme_picker_view` renders nothing (returns `nullptr` during reconciliation) when `use_theme()` is null.

Example (`ThemePicker.inc`):

```cpp
#include "ui/components/theme_picker.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  // A dialog or settings page: the window previews while the user browses.
  return ThemePicker({});
}
```

Mounts `ThemePicker` with default empty props (constrained to `380px` width by the preview viewport). The search input, three-button appearance mode bar, pinned `Light and dark (43)` header, and three-swatch theme rows render directly from the active `Runtime` theme state, with the committed `Inkwell` row selected and checked.
