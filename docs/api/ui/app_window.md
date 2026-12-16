# `ui/app_window.h`

Platform window host binding a `Runtime` (`ui/runtime.h`) to a native `platform::Window` (`platform/platform.h`) and `gpu::Surface` (`gpu/surface.h`) in `namespace iw::ui`. Public signatures share `u32` and `f32` (`base/core.h`); `V2` (`base/math.h`); `Str` (`base/str.h`); `Fn` (`base/fn.h`); `platform::App`, `platform::Window`, `platform::WindowDesc`, `platform::Event`, `platform::Cursor`, and `platform::ShowTiming` (`platform/platform.h`); `gpu::Surface` and `gpu::SurfaceOptions` (`gpu/surface.h`); `Runtime` and `RuntimeOptions` (`ui/runtime.h`); and `WindowCommand` (`ui/window.h`).

`AppWindow` drives on-demand frames from startup to close: the first frame renders on the CPU rasterizer while the GPU device initializes asynchronously, then switches seamlessly to the GPU surface when ready. Idle windows use zero CPU and trim the scratch arena (`arena_trim`), while animating windows pace against vsync (falling back to `Runtime::wake_at()` if three consecutive frames start within `2 ms`) and pause animation frames while hidden or occluded when `follow_visibility` is `true`. All calls run on the UI thread.

```cpp
struct AppWindow final : platform::App {
  Runtime rt;
  platform::Window* window = nullptr;
  gpu::Surface* surface = nullptr;
  platform::Cursor cursor = platform::Cursor::Arrow;
  Fn<bool(const platform::Event&)> on_event_first;
  bool follow_visibility = true;
  explicit AppWindow(const RuntimeOptions& o = {});
  ~AppWindow();
  bool open(const platform::WindowDesc& desc, const gpu::SurfaceOptions& surface = {});
  void show(platform::ShowTiming* timing = nullptr);
  void close();
  void schedule();
  void set_scale_override(f32 scale);
  bool trace_frames(Str path, u32 frames);
  void command(WindowCommand c, V2 at = {});
};
```

Final, non-copyable `platform::App` subclass owning a `Runtime rt` and managing `window`, `surface`, and `cursor` (`platform::Cursor::Arrow` default). The constructor `AppWindow(const RuntimeOptions& o = {})` wires frame requests, window chrome updates, hit regions, IME caret rects, window commands, and the image-decoder waker; the destructor calls `close()`. Assign `on_event_first` to intercept platform events in UI logical pixels before `rt.input` runs (returning `true` consumes the event and calls `schedule()`), or set `follow_visibility = false` to keep animations ticking while occluded (useful in benchmarks).

Example (`type_AppWindow.inc`):

```cpp
#include "ui/app_window.h"

using namespace iw;
using namespace iw::ui;

bool example(AppWindow& app) {
  if (!app.open({.title = "Notes", .width = 720, .height = 480})) return false;
  app.show();
  return true;
}
```

Opens an `AppWindow` titled `"Notes"` at `720x480` logical pixels via `app.open(...)`, returning `false` if native window creation fails, then invokes `app.show()` to render the first frame and make the window visible.

```cpp
// AppWindow member
bool open(const platform::WindowDesc& desc, const gpu::SurfaceOptions& surface = {});
```

Creates the native `platform::Window` via `platform::window_create(desc, this)` and returns `false` on failure. Otherwise creates `surface` with a `changed` callback that triggers `rt.backend_changed()` and a full redraw on GPU takeover or device-loss fallback, wires clipboard, IME, and native file-dialog hooks onto `rt.text_input.host`, publishes the platform accessibility bridge (`access_window_open`), and sizes `rt` and `surface` to the window. Mount the root UI (`rt.mount(...)`) after `open` and before `show`.

Example (`AppWindow_open.inc`):

```cpp
#include "ui/app_window.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(AppWindow& self, const platform::WindowDesc& desc) {
  return self.open(desc);
}
```

Forwards a `platform::WindowDesc` to `self.open(desc)` using default `gpu::SurfaceOptions` and returns the `bool` creation status. Check this return value before mounting or showing the window so startup failures degrade cleanly.

```cpp
// AppWindow member
void show(platform::ShowTiming* timing = nullptr);
```

Applies the current `platform::system_theme()`, syncs window frame state (including eager chrome update on Linux before X11 maps the window), notifies `rt.doc.focus_changed` with `nullptr` so minimized launches do not leave text-input focus active, and calls `platform::window_show(window, timing)`. No-op if `window` is null. Pass a non-null `platform::ShowTiming*` to capture first-frame startup timing metrics.

Example (`AppWindow_show.inc`):

```cpp
#include "ui/app_window.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(AppWindow& self) {
  return self.show();
}
```

Calls `self.show()` with the default null `ShowTiming*` after opening and mounting the window, presenting the native window with resolved theme chrome (rendering the initial frame before presentation on Windows and macOS, while on Linux/X11 chrome resolves before mapping and the first frame renders after mapping).

```cpp
// AppWindow member
void close();
```

Idempotently tears down the active native window and GPU surface (safe to call repeatedly or re-entrantly from an event handler inside `on_frame`). Flushes any active frame trace, cancels pending file-input dialogs, closes the accessibility bridge, clears `surface` and `window` pointers before detaching the backend and destroying `surface` ahead of `window`, and stops occlusion tracking. `rt` and its mounted UI stay alive until `~AppWindow()`.

Example (`AppWindow_close.inc`):

```cpp
#include "ui/app_window.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(AppWindow& self) {
  return self.close();
}
```

Explicitly closes an open `AppWindow` via `self.close()`, releasing its `gpu::Surface` and native `platform::Window` immediately while keeping the `AppWindow` object and its `Runtime` valid until destruction.

```cpp
// AppWindow member
void schedule();
```

Asks `rt.schedule_work()` to request an immediate frame when the runtime has pending work or arm the host wake timer for the next animation, timer, or caret-blink deadline (no-op when `window` is null; on Linux also flushes pending AT-SPI input updates when no frame is queued). Call after modifying state or requesting updates outside a normal input or frame callback.

Example (`AppWindow_schedule.inc`):

```cpp
#include "ui/app_window.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(AppWindow& self) {
  return self.schedule();
}
```

Invokes `self.schedule()` to wake the platform event loop when application state changes outside standard input dispatch, avoiding unnecessary frames if the runtime reports no pending work or wake deadline.

```cpp
// AppWindow member
void set_scale_override(f32 scale);
```

Overrides the UI rendering device scale to `scale`, or restores the native window DPI when `scale <= 0` or non-finite. Returns early if the normalized override is unchanged; when `window` is null, stores the normalized override and returns early so it applies on `open()`. Otherwise computes the effective scale `effective` (`scale` when positive and finite, else native `window_scale`, falling back to `1` if non-positive), rescales custom title-bar hit regions, clears the cached IME rectangle, resizes `rt` in UI logical pixels (`px / effective`) while keeping `surface` at physical pixel size, and requests a frame. Platform pointer coordinates are scaled automatically by `window_scale / effective` so UI code continues receiving logical pixels.

Example (`AppWindow_set_scale_override.inc`):

```cpp
#include "ui/app_window.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(AppWindow& self) {
  return self.set_scale_override(1.f);
}
```

Sets an explicit `1.f` scale override via `self.set_scale_override(1.f)` so the UI renders at 1:1 device scale regardless of monitor DPI; pass `0.f` later to return to native window DPI scaling.

```cpp
// AppWindow member
bool trace_frames(Str path, u32 frames);
```

Starts a profiler capture (`base/profile.h`) spanning the next `frames` completed `on_frame` callbacks and writes the resulting Trace Event JSON to `path` once the final callback finishes or when `close()` is called early. Returns `false` if this window is already tracing, `frames == 0`, or global profiling is already active (`profile_begin()` fails). Labels the UI thread `"ui"`, stops and exports automatically, logs the outcome, and resets the profiler afterward.

Example (`AppWindow_trace_frames.inc`):

```cpp
#include "ui/app_window.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(AppWindow& self, Str path) {
  return self.trace_frames(path, 1);
}
```

Starts a single-frame profiler capture to `path` via `self.trace_frames(path, 1)` and returns `bool` indicating whether recording began. Increase `frames` to capture multi-frame animations or interaction sequences.

```cpp
// AppWindow member
void command(WindowCommand c, V2 at = {});
```

Executes a `WindowCommand` (`ui/window.h`) on the open native window (no-op when `window` is null): maps `Minimize`, `Maximize`, `Restore`, `Close` (`platform::window_request_close`), `SystemMenu` (`platform::window_show_system_menu` with `at` converted from UI logical pixels back to native window logical pixels using the active scale-override ratio), `Fullscreen`, `ExitFullscreen`, `SystemTitleBar`, and `AppTitleBar`. Also bound automatically to `rt.on_window_command` so custom title bars drive native window actions directly.

Example (`AppWindow_command.inc`):

```cpp
#include "ui/app_window.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(AppWindow& self) {
  return self.command(WindowCommand::Minimize);
}
```

Dispatches `WindowCommand::Minimize` through `self.command(WindowCommand::Minimize)`, minimizing the native window through the same entry point that `AppWindow` wires to `Runtime::on_window_command` for `TitleBar` caption buttons and keyboard shortcuts.
