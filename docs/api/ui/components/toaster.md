# `ui/components/toaster.h`

Corner-stacked toast notification host (`Toaster`) and imperative UI-thread dispatch functions (`toast`, `toast_success`, `toast_info`, `toast_warning`, `toast_error`, `toast_loading`, `toast_promise`, and `toast_dismiss`).

Mount one `Toaster` (typically near the application root) by calling `Toaster({...})`. Calling any dispatch function pushes or updates a toast across every currently mounted `Toaster` (without a mounted `Toaster`, dispatch still allocates and returns an ID, and nothing renders). Toasts stack newest-first up to `visible_toasts`, peeking behind the front toast when collapsed (`scale = 1 - 0.05 * index`), and expand into a vertical list on hover, `Alt+T`, or when `ToasterProps::expand` is `true`. Pressing `Escape` while focus is inside the stack or moving focus outside collapses it (unless hovered or pressed).

Each non-loading toast closes automatically after its duration (`4000` ms by default; pass a negative duration such as `kToastForever = -1` to keep a toast open indefinitely). Timers track visible window time via `use_window_visible` and `window_shown_time` (`ui/window.h`) and pause while the stack is interactively expanded (hovered or toggled via `Alt+T`, not merely because `ToasterProps::expand` is `true`), pointer-pressed, keyboard-focused, or while the window is minimized or occluded. Dismissible non-loading toasts can also be swiped toward the active corner's edges (`use_drag`, `ui/gesture.h`): dragging past `45px` or faster than `0.11px/ms` flings the toast out (`200ms` exit transition), while opposite directions resist with damped spring-back. All functions in this header are UI-thread only and not thread-safe.

Public signatures share core UI types `Node`, `Str`, `Fn`, `Event`, `u8`, `u32`, `f32`, and `f64`, along with the constant `kToastForever` (`-1`). The rendered example below also uses `use_effect`.

```cpp
enum class ToastType : u8 {
  Default, Success, Info, Warning, Error, Loading
};
```

`u8` enum classifying a toast's icon, `data-type` attribute, timer eligibility, and rich-color tint:

- `Default`: plain toast with no icon and no `data-type` attribute.
- `Success`: `icons::CircleCheck`, `data-type="success"`, green palette when `rich_colors` is `true`.
- `Info`: `icons::Info`, `data-type="info"`, blue palette when `rich_colors` is `true`.
- `Warning`: `icons::TriangleAlert`, `data-type="warning"`, amber palette when `rich_colors` is `true`.
- `Error`: `icons::OctagonX`, `data-type="error"`, red palette when `rich_colors` is `true`.
- `Loading`: spinning `icons::Loader2`, `data-type="loading"`, no auto-close timer, no swipe gesture, no close button, and no rich-color tint. Updating a loading toast to `Success`, `Info`, `Warning`, or `Error` crossfades the spinner out and the new icon in over `200ms` (updating to `Default` drops the icon slot immediately without crossfading).

Example (`type_ToastType.inc`):

```cpp
#include "ui/components/toaster.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

constexpr auto example = ToastType::Success;
```

Selects `ToastType::Success` as a compile-time constant. Callers normally pick a type implicitly through `toast`, `toast_success`, `toast_info`, `toast_warning`, `toast_error`, or `toast_loading` rather than constructing internal records directly.

```cpp
enum class ToastPosition : u8 {
  TopLeft, TopCenter, TopRight, BottomLeft, BottomCenter, BottomRight
};
```

`u8` enum choosing the fixed viewport corner or horizontal center edge for `ToasterProps::position`: `TopLeft`, `TopCenter`, `TopRight`, `BottomLeft`, `BottomCenter`, and `BottomRight`. Controls `data-y-position` (`"top"` or `"bottom"`), `data-x-position` (`"left"`, `"center"`, or `"right"`), stack expansion direction, and allowed swipe-dismiss edges (`Top`/`Bottom` plus `Left` or `Right` for corner positions; vertical only for center positions).

Example (`type_ToastPosition.inc`):

```cpp
#include "ui/components/toaster.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

constexpr auto example = ToastPosition::TopLeft;
```

Selects `ToastPosition::TopLeft` as a compile-time constant to pass in `ToasterProps::position`. Top positions expand downward from the top edge and allow upward (plus left or right corner) swipe-to-dismiss gestures.

```cpp
struct ToastButton {
  Str label;
  Fn<void(Event&)> on_click;
};
```

Configuration for an action or cancel button rendered inside a toast:

- `label` (`Str`, empty): button text; an empty string omits the button.
- `on_click` (`Fn<void(Event&)>`, empty): callback invoked on click before the toast starts closing. For `ToastOptions::action`, calling `e.prevent_default()` keeps the toast open; otherwise the toast closes immediately (even if `dismissible` is `false`). For `ToastOptions::cancel`, clicks are ignored when `dismissible` is `false`.

Example (`type_ToastButton.inc`):

```cpp
#include "ui/components/toaster.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

ToastButton example() {
  return {.label = "Undo", .on_click = [](Event& e) { e.prevent_default(); }};
}
```

Constructs a `ToastButton` labeled `"Undo"` whose `on_click` handler calls `e.prevent_default()`. When passed as `ToastOptions::action`, preventing default keeps the toast visible after the handler runs instead of closing it automatically.

```cpp
struct ToastOptions {
  u32 id = 0;
  Str description;
  ToastButton action;
  ToastButton cancel;
  f64 duration = 0;
  bool dismissible = true;
  Str test_id;
  Fn<void(u32 id)> on_dismiss;
  Fn<void(u32 id)> on_auto_close;
};
```

Per-toast options passed to `toast*` and `toast_promise`:

- `id` (`u32`, `0`): `0` allocates a fresh sequential ID; a non-zero ID updates an existing toast in place (or creates a new record with that ID, bumping its internal generation key if an exiting toast still occupies that ID).
- `description` (`Str`, empty): optional secondary text rendered below the title in `<div data-description="">`.
- `action` (`ToastButton`, empty): primary button (`<button data-button="" data-action="">`) rendered last.
- `cancel` (`ToastButton`, empty): secondary button (`<button data-button="" data-cancel="">`) rendered before `action`.
- `duration` (`f64`, `0`): auto-close timeout in milliseconds (`0` inherits `ToasterProps::duration`; any negative value such as `kToastForever` disables auto-close; ignored while `ToastType::Loading`).
- `dismissible` (`bool`, `true`): sets `data-dismissible="true"|"false"`. Setting `false` disables swipe gestures, close-button clicks, and cancel-button clicks, while programmatic `toast_dismiss` and `action` clicks can still close the toast.
- `test_id` (`Str`, empty): sets `data-testid` on the `<li data-toast="">` element when non-empty.
- `on_dismiss` (`Fn<void(u32 id)>`, empty): invoked with the toast ID when closed by swipe fling, the close button, or `toast_dismiss` (not on auto-close or action/cancel clicks).
- `on_auto_close` (`Fn<void(u32 id)>`, empty): invoked with the toast ID after the auto-close timer starts removal, so the callback may safely reuse `id`.

Example (`type_ToastOptions.inc`):

```cpp
#include "ui/components/toaster.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

ToastOptions example() {
  return {
      .description = "Daily snapshot at 02:00 UTC.",
      .action = {.label = "Undo", .on_click = [](Event&) {}},
      .duration = 5000,
  };
}
```

Builds a `ToastOptions` struct combining a descriptive secondary line, an `"Undo"` action button, and a `5000` ms auto-close timeout that overrides the host `ToasterProps::duration` for that toast.

```cpp
struct ToasterProps {
  ToastPosition position = ToastPosition::BottomRight;
  bool expand = false;
  bool close_button = false;
  bool rich_colors = false;
  f64 duration = 4000;
  u32 visible_toasts = 3;
  f32 gap = 14;
  f32 offset = 24;
  Str classes;
};
```

Configuration for `Toaster`:

- `position` (`ToastPosition`, `ToastPosition::BottomRight`): fixed edge placement of the toast stack.
- `expand` (`bool`, `false`): when `true`, renders mounted toasts expanded by default using natural auto heights instead of collapsed into a peeking stack.
- `close_button` (`bool`, `false`): when `true`, renders a circular top-left `<button aria-label="Close toast" data-close-button="">` on every non-loading toast.
- `rich_colors` (`bool`, `false`): when `true`, tints `Success`, `Info`, `Warning`, and `Error` toasts with dedicated light and dark surface, border, and foreground palettes.
- `duration` (`f64`, `4000`): default auto-close timeout in milliseconds for toasts whose `ToastOptions::duration` is `0` (negative values such as `kToastForever` disable default auto-close).
- `visible_toasts` (`u32`, `3`): maximum number of simultaneously visible toasts; older toasts receive `data-visible="false"`, `opacity: 0`, `pointer-events-none`, `tabindex="-1"`, and `aria-hidden="true"`.
- `gap` (`f32`, `14`): vertical spacing in pixels between expanded toasts and peek step between collapsed toasts (`--gap`).
- `offset` (`f32`, `24`): distance in pixels from the viewport edges (`--offset`).
- `classes` (`Str`, empty): extra utility classes appended onto `<ol data-toaster="">`.

Example (`type_ToasterProps.inc`):

```cpp
#include "ui/components/toaster.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  use_effect([] {
    toast("Backup scheduled",
          {.description = "Daily snapshot at 02:00 UTC.",
           .action = {.label = "Undo", .on_click = [](Event&) {}}});
    toast_success("Release published", {.description = "Version 1.4.2 is live."});
    toast_warning("Disk space low", {.description = "Less than 2 GB free on volume."});
  });
  return Toaster({
                           .position = ToastPosition::BottomRight,
                           .expand = true,
                           .close_button = true,
                           .rich_colors = true,
                           .duration = kToastForever,
                           .gap = 12,
                           .offset = 16,
                       });
}
```

Mounts `Toaster` at `ToastPosition::BottomRight` with `expand = true`, `close_button = true`, `rich_colors = true`, `duration = kToastForever`, `gap = 12`, and `offset = 16`, then dispatches a default toast with an `"Undo"` action, a `toast_success`, and a `toast_warning` inside `use_effect`.

```cpp
inline u32 toast(Str title, const ToastOptions& o = {});
```

Dispatches a `ToastType::Default` toast (no icon, no `data-type` attribute) with `title` and optional `ToastOptions`, updating an existing toast in place when `o.id` is non-zero. Returns the toast's `u32` ID for later updates or `toast_dismiss`.

Example (`toast.inc`):

```cpp
#include "ui/components/toaster.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return toast("Draft saved", {.description = "Synced 2 files to workspace."});
}
```

Dispatches a neutral default toast titled `"Draft saved"` with a secondary description line and returns its assigned `u32` ID, which callers can retain to update or dismiss the notification later.

```cpp
inline u32 toast_success(Str title, const ToastOptions& o = {});
```

Dispatches a `ToastType::Success` toast (`icons::CircleCheck`, `data-type="success"`, green palette under `rich_colors = true`) with `title` and optional `ToastOptions`, returning its `u32` ID. Pass an existing `o.id` to transition a loading or default toast into a success state in place.

Example (`toast_success.inc`):

```cpp
#include "ui/components/toaster.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return toast_success("Release published", {.description = "Version 1.4.2 is live."});
}
```

Dispatches a `ToastType::Success` notification confirming `"Release published"` with version details in `description`. Passing a prior toast ID in `ToastOptions::id` would instead update that existing toast in place.

```cpp
inline u32 toast_info(Str title, const ToastOptions& o = {});
```

Dispatches a `ToastType::Info` toast (`icons::Info`, `data-type="info"`, blue palette under `rich_colors = true`) with `title` and optional `ToastOptions`, updating an existing toast in place when `o.id` is non-zero and returning its `u32` ID.

Example (`toast_info.inc`):

```cpp
#include "ui/components/toaster.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return toast_info("Update ready", {.description = "Restart to install 1.5.0."});
}
```

Dispatches an informational toast titled `"Update ready"` with restart guidance in `description` and returns its assigned `u32` ID. When `ToasterProps::rich_colors` is enabled, the card uses the blue informational palette.

```cpp
inline u32 toast_warning(Str title, const ToastOptions& o = {});
```

Dispatches a `ToastType::Warning` toast (`icons::TriangleAlert`, `data-type="warning"`, amber palette under `rich_colors = true`) with `title` and optional `ToastOptions`, updating an existing toast in place when `o.id` is non-zero and returning its `u32` ID.

Example (`toast_warning.inc`):

```cpp
#include "ui/components/toaster.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return toast_warning("Disk space low", {.description = "Less than 2 GB free."});
}
```

Dispatches a warning toast titled `"Disk space low"` with a remaining-capacity description and returns its `u32` ID. Under `rich_colors = true`, warning toasts render with amber surface, border, and ink colors.

```cpp
inline u32 toast_error(Str title, const ToastOptions& o = {});
```

Dispatches a `ToastType::Error` toast (`icons::OctagonX`, `data-type="error"`, red palette under `rich_colors = true`) with `title` and optional `ToastOptions`, updating an existing toast in place when `o.id` is non-zero and returning its `u32` ID.

Example (`toast_error.inc`):

```cpp
#include "ui/components/toaster.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return toast_error("Upload failed", {.description = "Connection timed out after 30 s."});
}
```

Dispatches an error toast titled `"Upload failed"` with timeout details in `description` and returns its `u32` ID. Under `rich_colors = true`, error toasts switch to the red surface, border, and ink palette.

```cpp
inline u32 toast_loading(Str title, const ToastOptions& o = {});
```

Dispatches a `ToastType::Loading` toast (`icons::Loader2` spinner, `data-type="loading"`) with `title` and optional `ToastOptions`, returning its `u32` ID. Loading toasts never auto-close, cannot be swiped, and omit the close button until updated to another type (via `o.id`) or closed with `toast_dismiss`.

Example (`toast_loading.inc`):

```cpp
#include "ui/components/toaster.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return toast_loading("Uploading backup...");
}
```

Dispatches a persistent loading toast showing `"Uploading backup..."` beside a spinning loader icon and returns its `u32` ID so the caller can later update it with `toast_success(..., {.id = id})` or close it with `toast_dismiss(id)`.

```cpp
template<typename Start> u32 toast_promise(Str loading, Start&& start, const ToastOptions& o = {});
```

Creates a `ToastType::Loading` toast tagged with an internal monotonic promise serial, synchronously invokes `start(ToastCompletion)` without allocating or polling, and returns the toast's `u32` ID. `start` may settle the `ToastCompletion` synchronously or copy the lightweight handle into an asynchronous UI-thread callback (such as `current_ui().set_timeout`).

Example (`toast_promise.inc`):

```cpp
#include "ui/components/toaster.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

u32 example() {
  return toast_promise("Saving changes...", [](ToastCompletion done) { done.success("Changes saved"); });
}
```

Starts a loading toast labeled `"Saving changes..."` and passes a `ToastCompletion` handle to the starter lambda, which settles the toast to `ToastType::Success` (`"Changes saved"`) and returns the toast ID.

```cpp
class ToastCompletion {
 public:
  void success(Str title) const;
  void error(Str title) const;
};
```

Lightweight copyable settlement handle handed to `toast_promise`'s `start` callable. Calling `success` or `error` on the UI thread updates only the matching toast's `type` and `title` (preserving its `description`, buttons, `test_id`, callbacks, and `duration`) and starts its auto-close timer. Only the first settlement on a still-live `ToastType::Loading` toast with the same promise serial takes effect; subsequent calls or calls after dismissal, removal, or manual `o.id` replacement are no-ops.

Example (`type_ToastCompletion.inc`):

```cpp
#include "ui/components/toaster.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

u32 example() {
  return toast_promise("Sending report...", [](ToastCompletion done) { done.success("Report sent"); });
}
```

Demonstrates receiving a `ToastCompletion` parameter inside `toast_promise` and settling the loading toast to `"Report sent"` via `done.success(...)`. Real tasks typically copy `done` into a UI-thread completion callback.

```cpp
// ToastCompletion member
void success(Str title) const;
```

Transitions the associated still-live loading toast to `ToastType::Success`, crossfading the spinner into `icons::CircleCheck`, replacing its title with `title`, and starting the auto-close timer. No-op if the toast already settled, was dismissed, or was replaced.

Example (`ToastCompletion_success.inc`):

```cpp
#include "ui/components/toaster.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

decltype(auto) example(const ToastCompletion& self) {
  return self.success("Backup complete");
}
```

Calls `self.success("Backup complete")` on a `ToastCompletion` handle to transition its loading toast into a `ToastType::Success` notification, crossfading the spinner into a check icon while preserving any description or options supplied to `toast_promise`.

```cpp
// ToastCompletion member
void error(Str title) const;
```

Transitions the associated still-live loading toast to `ToastType::Error`, crossfading the spinner into `icons::OctagonX`, replacing its title with `title`, and starting the auto-close timer. No-op if the toast already settled, was dismissed, or was replaced.

Example (`ToastCompletion_error.inc`):

```cpp
#include "ui/components/toaster.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

decltype(auto) example(const ToastCompletion& self) {
  return self.error("Backup failed");
}
```

Calls `self.error("Backup failed")` on a `ToastCompletion` handle to transition its loading toast into a `ToastType::Error` notification, crossfading the spinner into an error icon while preserving the original options and starting its auto-close countdown.

```cpp
inline void toast_dismiss(u32 id = 0);
```

Marks one toast (`id != 0`) or every toast (`id == 0`, the default) across all mounted `Toaster` instances for dismissal. On the next render, each marked toast begins its exit animation (`delete_toast`) and invokes its `ToastOptions::on_dismiss(id)` callback once.

Example (`toast_dismiss.inc`):

```cpp
#include "ui/components/toaster.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

void example(u32 toast_id) { toast_dismiss(toast_id); }
```

Calls `toast_dismiss(toast_id)` to animate out and remove the toast identified by `toast_id` across every mounted `Toaster`, triggering its `on_dismiss` callback. Pass `0` (or omit the argument) to dismiss all active toasts.

```cpp
template<typename... C> LibraryNode<detail::Toaster> Toaster(const ToasterProps& p, C&&... children);
```

Stateful component (`Toaster({...})`) that portals `<section aria-label="Notifications alt+T" tabindex="-1" aria-live="polite" aria-relevant="additions text" aria-atomic="false">` to the top overlay layer. When empty, renders only the empty live region with zero per-frame work; when toasts are present, renders `<ol data-toaster="" tabindex="-1">` (`fixed z-[999999999]`, `--width: 356px`, `--gap`, `--offset`, `--front-toast-height`) holding `<li data-toast="" data-styled="true">` items with pointer hover/press pause, `Alt+T` focus/expand, `Escape` collapse, swipe gestures, and window-visibility-aware timers.

Example: `type_ToasterProps.inc`, above.
