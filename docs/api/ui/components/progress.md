# `ui/components/progress.h`

Horizontal progress bar built from a shallow rail and a translated indicator fill.

`Progress` renders a determinate bar for known fractions (`loading` while below `max`, `complete` at `max`) and a dashed-outline rail for unknown progress (`indeterminate`), without requiring continuous animation. It validates `max` and `value` before computing percentages, sets the `progressbar` role and ARIA range attributes, and publishes `data-state`, `data-value`, and `data-max` on both the track and the indicator.

Call `Progress` directly without `component`. Because `kProgress` includes `w-full`, give the bar or its parent a width via `classes` or a surrounding layout container. The example below also uses `div` and `txt`.

```cpp
struct ProgressProps {
  f32 value = 0;
  f32 max = 100;
  bool indeterminate = false;
  Str classes;
};
```

Configuration for `Progress`:

- `value`: current completion amount (`0` by default). Values outside `[0, max]` or non-finite values are treated as unknown, putting the bar into the `indeterminate` state.
- `max`: upper bound of the bar (`100` by default). Non-finite values and values `<= 0` fall back to `100`.
- `indeterminate`: when `true`, marks the progress as unknown regardless of `value` (`false` by default).
- `classes`: utility classes merged after `kProgress` (or the dashed indeterminate track classes) on the root track element.

Example (`type_ProgressProps.inc`):

```cpp
#include "ui/components/progress.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

ProgressProps example() { return {.value = 65}; }
```

Constructs a `ProgressProps` value with a determinate `value` of `65` against the default `max` of `100` and `indeterminate` left `false`, suitable for passing directly to `Progress` inside a sized container.

```cpp
inline Node* Progress(const ProgressProps& p);
```

Plain builder (call directly without `component`) emitting `<div data-slot="progress" role="progressbar" aria-valuemin="0" aria-valuemax="<max>">` with a child `<div data-slot="progress-indicator">`.

- **Determinate (`loading` / `complete`)**: when `indeterminate` is `false` and `value` is finite within `[0, max]`, `data-state` is `"complete"` if `value == max` and `"loading"` otherwise. Both elements receive `data-state`, `data-max`, and `data-value`; the root also sets `aria-valuenow` (formatted with `%g`) and `aria-valuetext` (rounded whole percent, such as `"65%"`). The track uses `kProgress` (`relative w-full h-2 overflow-hidden rounded-full bg-muted`), and the indicator uses `kProgressIndicator` (`h-full w-full bg-primary transition-transform`) plus `translate-x-(--progress-x)` shifted by `-(100 - value / max * 100)%`.
- **Indeterminate**: when `indeterminate` is `true` or `value` is invalid, `data-state` is `"indeterminate"` and `aria-valuenow`, `aria-valuetext`, and `data-value` are omitted from both parts. The track adds `border border-dashed border-primary`, while the indicator drops its fill color and stays shifted to `-100%`.

Example (`Progress.inc`):

```cpp
#include "ui/components/progress.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  auto row = [&](Str label, Str status, ProgressProps props) {
    return div("flex flex-col gap-1.5",
        div("flex justify-between text-sm",
            txt("font-medium", label),
            txt("text-muted-foreground", status)),
        Progress(props));
  };
  return div("flex w-80 flex-col gap-4",
      row("Indexing workspace", "65%", {.value = 65}),
      row("Export complete", "100%", {.value = 60, .max = 60}),
      row("Waiting for server", "Unknown", {.indeterminate = true}));
}
```

Stacks three `Progress` bars inside a fixed-width column to demonstrate the `loading` state (`65` of `100`), the `complete` state with a custom `max` (`60` of `60`), and the dashed `indeterminate` rail (`indeterminate = true`).
