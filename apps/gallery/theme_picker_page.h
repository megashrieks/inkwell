#pragma once
#include "example.h"
#include "ui/components/theme_picker.h"

namespace gallery {

inline Node* ThemePickerPage() {
  auto saved = use_state(Str("None"));
  // A real app writes r.id and theme_mode_name(mode) to its settings; the page shows the theme it would save.
  ThemePickerProps props{.on_value_change = [saved](const ThemeRow& r) { saved.set(cstr(r.name)); }};
  Str last = saved.get();
  return page(section("Theme Picker",
                          "Type to filter themes. The arrow keys preview a theme in the window, Enter or a click "
                          "keeps it and Escape puts the kept theme back.",
      div(kExampleList,
             example("Window theme", div("w-full max-w-md", ThemePicker(props))->test_id("theme-picker")),
             el(Tag::P, "text-sm text-muted-foreground", fmt("Last saved: %.*s", (int)last.len(), last.ptr))
                 ->aria("live", "polite"))));
}

}  // namespace gallery
