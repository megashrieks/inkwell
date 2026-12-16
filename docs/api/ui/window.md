# `ui/window.h`

Component-facing hooks, hit-area attribute helpers, and window commands for custom title bars and visibility-aware widgets in `namespace iw::ui`. Public signatures share `u8` (`base/core.h`); `Str` (`base/str.h`); `V2` (`base/math.h`); `platform::WindowFrame` and `platform::HitArea` (`platform/platform.h`); `Document` and `Element` (`ui/dom.h`); and `Ref` and `Site` (`ui/tree.h`).

Components read host window state through `use_window_frame` and `use_window_visible`, register subtrees that declare custom title-bar hit areas through `use_window_areas`, and invoke host window actions (minimize, maximize, close, fullscreen, system menu, title-bar mode switches) through `window_command`.

```cpp
const platform::WindowFrame& use_window_frame(Site site = Site());
```

Hook returning a `const platform::WindowFrame&` with the host's latest window state (active, maximized, fullscreen, title-bar ownership, and frame metadata), or a default-constructed `platform::WindowFrame` (inactive, system title bar) until the host reports state. Subscribes in an effect (catching any state change between render and effect mount), re-renders the calling component only when the reported `WindowFrame` changes, and unsubscribes automatically on unmount.

Example (`use_window_frame.inc`):

```cpp
#include "ui/window.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  return use_window_frame();
}
```

Calls `use_window_frame()` inside a component render function to read the latest `platform::WindowFrame` and subscribe the component to re-render whenever active, maximized, fullscreen, or title-bar ownership state changes on the host window.

```cpp
bool use_window_visible(Site site = Site());
```

Hook returning `true` while the host window is visible (the initial default) and `false` while it is minimized or, when the host tracks occlusion, covered by other windows. Subscribes in an effect (syncing any transition between render and mount), re-renders when visibility flips, and signals to the runtime that at least one component watches visibility so the host keeps occlusion tracking active until the last watcher unmounts.

Example (`use_window_visible.inc`):

```cpp
#include "ui/window.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  return use_window_visible();
}
```

Calls `use_window_visible()` inside a component render function to query whether the window is currently shown so widgets such as toast timers or live animations can pause while hidden or occluded.

```cpp
Ref<Element*> use_window_areas(Site site = Site());
```

Hook returning a `Ref<Element*>` (initially `nullptr`) to attach via `->ref(areas)` on the root of a subtree whose elements mark custom window hit areas with `Node::window_area` (the `data-window-area` attribute). Preserves mount registration order across multiple subtrees and walks only registered, displayed subtrees after paint. Inside a `Caption` region, interactive elements (focusable nodes, `tab_index >= 0`, `Button`, `Input`, `TextArea`, `A` with `href`, or elements with pointer, click, double-click, or context-menu handlers) automatically emit `HitArea::Client` unless explicitly marked; elements with `display: contents`, non-visible `visibility`, or non-`Auto` `pointer-events` emit no region themselves while still passing their area down to descendants. Regions follow tree order (last match wins; uncovered points default to `Client`), clipped to each element's border box and clip rectangle.

Example (`use_window_areas.inc`):

```cpp
#include "ui/window.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  return use_window_areas();
}
```

Calls `use_window_areas()` inside a custom title-bar component to allocate and register a subtree root `Ref<Element*>` for hit-region collection, ready to attach via `->ref(...)` to the title-bar container element.

```cpp
Str window_area_name(platform::HitArea a);
```

Returns the static lowercase `data-window-area` attribute string for `platform::HitArea a`: `"client"`, `"caption"`, `"minimize"`, `"maximize"`, `"close"`, or `"system-menu"`. Any out-of-range enumerator falls back to `"client"` with zero allocation; `Node::window_area` uses this mapping so utility selectors such as `data-[window-area=close]:hover:bg-...` match reliably.

Example (`window_area_name.inc`):

```cpp
#include "ui/window.h"

using namespace iw;
using namespace iw::ui;

auto example(platform::HitArea a) {
  return window_area_name(a);
}
```

Calls `window_area_name(a)` to convert a `platform::HitArea` enumerator into its static lowercase `data-window-area` attribute string (`"client"`, `"caption"`, `"minimize"`, `"maximize"`, `"close"`, or `"system-menu"`) without allocating, falling back to `"client"` for out-of-range values.

```cpp
platform::HitArea window_area_parse(Str s);
```

Parses a `data-window-area` attribute string into the corresponding `platform::HitArea` using exact case-sensitive matching against `"client"`, `"caption"`, `"minimize"`, `"maximize"`, `"close"`, and `"system-menu"`. Returns `platform::HitArea::Client` for any unrecognized, uppercase, or empty input.

Example (`window_area_parse.inc`):

```cpp
#include "ui/window.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  return window_area_parse("caption");
}
```

Calls `window_area_parse("caption")` to parse the lowercase `"caption"` attribute string into `platform::HitArea::Caption`, illustrating the exact case-sensitive inverse of `window_area_name` that defaults to `platform::HitArea::Client` on any unknown, uppercase, or empty input.

```cpp
enum class WindowCommand : u8 {
  Minimize, Maximize, Restore, Close, SystemMenu, Fullscreen, ExitFullscreen, SystemTitleBar,
  AppTitleBar
};
```

Scoped `u8` enum of actions the UI requests from its host window: `Minimize`, `Maximize`, `Restore` (from maximized back to normal bounds), `Close` (requests close; the host decides whether to close), `SystemMenu` (opens the system window menu at `at` in UI logical pixels), `Fullscreen`, `ExitFullscreen`, `SystemTitleBar` (switch to system-drawn chrome), and `AppTitleBar` (switch to UI-drawn title-bar chrome).

```cpp
void window_command(Document* doc, WindowCommand c, V2 at = {});
```

Dispatches `WindowCommand c` (with optional UI logical-pixel position `at`, used by `WindowCommand::SystemMenu`) synchronously to the command handler installed on non-null `Document* doc`. Safe no-op when `doc` has no window state or no command handler installed; under `AppWindow`, the runtime forwards each command to the matching `platform::window_*` call, converting `at` to native window logical pixels when a scale override is active.

Example (`type_WindowCommand.inc`):

```cpp
#include "ui/window.h"

using namespace iw;
using namespace iw::ui;

auto example(Document* doc) {
  return window_command(doc, WindowCommand::Minimize);
}
```

Calls `window_command(doc, WindowCommand::Minimize)` on `Document* doc` to request minimizing the host window from an event handler (such as a custom title-bar minimize button's `on_click` callback).
