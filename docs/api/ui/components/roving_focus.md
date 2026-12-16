# `ui/components/roving_focus.h`

Shared axis enum and attribute-name helper used by roving-focus groups and directional controls.

Components that treat a set of items as a single Tab stop (`RadioGroup`, `ToggleGroup`, and `Tabs`) as well as directional layout and range components (`Slider` and `ResizablePanelGroup`) take an `Orientation` value to control arrow-key axes and ARIA/data orientation attributes. Inside a roving-focus group, keyboard entry focuses the first active item (else the last focused item, else the first enabled item), unmodified arrow keys move along the configured axis (swapping `Left` and `Right` under `dir="rtl"`), and `Home`/`PageUp` and `End`/`PageDown` jump to the first or last enabled item.

```cpp
// in ui/components/common.h, which every component header includes
enum class Orientation : u8 {
  Unset, Horizontal, Vertical
};
```

Axis selector (`u8`-backed enum) shared across roving-focus groups and oriented controls:

- `Unset`: no explicit axis. Roving-focus groups accept all four arrow keys (`Left`, `Right`, `Up`, and `Down`) and omit `aria-orientation` and `data-orientation`. Controls that require a concrete layout axis (such as `ResizablePanelGroup`) fall back to horizontal layout.
- `Horizontal`: restricts roving-focus arrow keys to `Left` and `Right` (swapped when `rtl` is enabled or an ancestor sets `dir="rtl"`), publishing `"horizontal"` via `orientation_name`.
- `Vertical`: restricts roving-focus arrow keys to `Up` and `Down`, publishing `"vertical"` via `orientation_name`.

```cpp
// in ui/components/common.h
inline Str orientation_name(Orientation o);
```

Maps an `Orientation` value to the attribute string expected by `aria-orientation` and `data-orientation`: returns `Str("horizontal")` for `Orientation::Horizontal`, `Str("vertical")` for `Orientation::Vertical`, and an empty `Str()` for `Orientation::Unset`. Guard attribute writes with `o != Orientation::Unset` (or `orientation_name(o).len()`) so unset groups omit the attribute rather than writing an empty value.

Example (`type_Orientation.inc`):

```cpp
#include "ui/components/roving_focus.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return orientation_name(Orientation::Horizontal);
}
```

Calls `orientation_name(Orientation::Horizontal)` and returns `Str("horizontal")`, demonstrating the conversion used by roving-focus groups and directional controls when setting `aria-orientation` and `data-orientation` attributes while omitting them for `Orientation::Unset`.
