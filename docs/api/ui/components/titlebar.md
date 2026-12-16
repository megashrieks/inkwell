# `ui/components/titlebar.h`

Custom window title bar drawn by the UI, with native-styled caption controls, hit-test area declarations, and automatic inset spacing.

`TitleBar` reads window state through `use_window_frame()` and registers layout hit regions through `use_window_areas()` (`ui/window.h`). When `platform::WindowFrame::title_bar` is `platform::TitleBar::Custom`, the bar marks itself as `platform::HitArea::Caption` (interactive children inside `children()` remain `platform::HitArea::Client` automatically), draws an optional start icon (`platform::HitArea::SystemMenu`), an optional title, any caller children, automatic inset spacers, and the caption buttons (when not fullscreen and `system_buttons` is empty). When `WindowFrame::title_bar` is `platform::TitleBar::System`, `TitleBar` renders only the `<header>` bar and `children()` with zero insets and no title, icon, or window buttons.

The bar publishes logical pixel insets on CSS variables `--titlebar-inset-start` and `--titlebar-inset-end` so overlaid content can avoid window controls (`pe-[var(--titlebar-inset-end)]`), mirrors cleanly under `dir="rtl"` (`rtl:right-auto rtl:left-0`), and handles high-contrast system colors (`WindowFrame::contrast_caption`, `contrast_caption_text`, `contrast_highlight`, `contrast_highlight_text`) and optional top-border hairlines (`WindowFrame::top_border`, `top_border_color`).

Public signatures share core UI and platform types `Node`, `Str`, `IconId` (`icons::None`), `Color`, `f32`, `Site`, and `platform::WindowFrame` (`ui/window.h`, `platform/platform.h`). The examples below also use `div`, `document`, `window_set_frame`, `icons::Folder`, `Button` (`ui/components/button.h`), `ButtonVariant`, and `ButtonSize`.

```cpp
struct TitleBarProps {
  Str title;
  IconId icon = icons::None;
  Str classes;
  Color button_color;
  Color symbol_color;
  bool operator==(const TitleBarProps&) const = default;
};
```

Configuration for `TitleBar`.

- `title` (`Str`, empty): text shown at the start of a custom title bar; dims to `text-muted-foreground` while `data-active="false"`. Omitted under `TitleBar::System`.
- `icon` (`IconId`, `icons::None`): optional `16px` (`size-4`) icon placed before `title` in a custom title bar and tagged `platform::HitArea::SystemMenu`.
- `classes` (`Str`, empty): merged after `kTitleBar` (`group/titlebar relative flex h-10 w-full shrink-0 items-center border-b bg-background text-foreground select-none`) to override bar height, colors, padding, or borders.
- `button_color` (`Color`, transparent): background override (`--caption-bg`) for the caption button strip. When alpha is `0`, the title bar background shows through.
- `symbol_color` (`Color`, transparent): glyph color override (`--caption-fg`) for the caption buttons. When alpha is `0`, glyphs inherit the bar's text color. High-contrast frame colors override both `button_color` and `symbol_color`.
- `operator==`: equality operator used for component prop memoization (comparing `title` and `classes` by pointer and length, and `icon`, `button_color`, and `symbol_color` by value).

Example (`type_TitleBarProps.inc`):

```cpp
#include "ui/components/button.h"
#include "ui/components/titlebar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  window_set_frame(document(), {.title_bar = platform::TitleBar::Custom, .active = true});
  return div(
      "w-full overflow-hidden rounded-md border",
      TitleBar({.title = "Files", .icon = icons::Folder},
           div("flex-1"),
           Button({.variant = ButtonVariant::Ghost, .size = ButtonSize::Sm}, "New")),
      div("bg-card px-3 py-2 text-xs text-muted-foreground", "Workspace"));
}
```

Sets an active custom `platform::WindowFrame` via `window_set_frame` and mounts `TitleBar` with `icons::Folder`, `"Files"`, a flexible spacer, and a small ghost `Button` above a `"Workspace"` card pane. The automatic end spacer keeps `"New"` clear of the `141px` caption button inset.

```cpp
// TitleBarProps member
bool operator==(const TitleBarProps&) const = default;
```

Memberwise equality comparing `title` and `classes` by pointer and length, and `icon`, `button_color`, and `symbol_color` by value. `TitleBar` relies on this comparison to skip redundant re-renders when props have not changed.

Example (`TitleBarProps_operator.inc`):

```cpp
#include "ui/components/titlebar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

decltype(auto) example(const TitleBarProps& self) {
  return self.operator==(TitleBarProps{});
}
```

Compares an existing `TitleBarProps` instance against a default-constructed `TitleBarProps{}` using memberwise equality. This returns `true` only when `title`, `icon`, `classes`, `button_color`, and `symbol_color` all hold their default values.

```cpp
struct TitleBarInsets {
  f32 start = 0, end = 0;
  bool operator==(const TitleBarInsets&) const = default;
};
```

Logical pixel insets reserved at the inline start and end of a custom title bar for window controls, matching the `--titlebar-inset-start` and `--titlebar-inset-end` CSS variables on `<header data-slot="titlebar">`.

- `start` (`f32`, `0`): start-edge inset in logical pixels (non-zero when `WindowFrame::system_buttons` occupies the start edge, equal to `system_buttons.x1 + 8`).
- `end` (`f32`, `0`): end-edge inset in logical pixels (equal to `3 * title_bar_button_width(f)` when the UI draws caption buttons at the end edge).
- `operator==`: defaulted memberwise equality comparing `start` and `end`.

```cpp
// TitleBarInsets member
bool operator==(const TitleBarInsets&) const = default;
```

Defaulted memberwise equality comparing the `start` and `end` logical pixel insets of two `TitleBarInsets` values so callers and memoized components can detect reservation changes after maximize, fullscreen, or display-scale updates.

Example (`type_TitleBarInsets.inc`):

```cpp
#include "ui/components/titlebar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

decltype(auto) example(const TitleBarInsets& self, const TitleBarInsets& arg0) {
  return self.operator==(arg0);
}
```

Compares two `TitleBarInsets` values with `operator==`. Comparing cached insets against `title_bar_insets(frame)` lets custom layout code avoid recomputing offsets when neither the start nor end reservation changed.

```cpp
inline f32 title_bar_button_width(const platform::WindowFrame& f);
```

Returns the logical pixel width of a single caption button for frame `f`: `46` when `f.caption_buttons == platform::CaptionButtons::Windows10`, and `47` otherwise (`platform::CaptionButtons::Windows11`). `title_bar_insets` multiplies this width by three for the end inset.

Example (`title_bar_button_width.inc`):

```cpp
#include "ui/components/titlebar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example(const platform::WindowFrame& f) {
  return title_bar_button_width(f);
}
```

Queries the single-button logical width for a `platform::WindowFrame`. Custom toolbar layouts that align items to individual caption button columns can multiply or subtract this width without hard-coding `46` or `47`.

```cpp
inline TitleBarInsets title_bar_insets(const platform::WindowFrame& f);
```

Computes the `TitleBarInsets` for frame `f`. Returns `{0, 0}` when `f.title_bar != platform::TitleBar::Custom` or `f.fullscreen` is `true`. Otherwise, sets `start = f.system_buttons.x1 + 8` when `!f.system_buttons.empty()`, or `end = 3 * title_bar_button_width(f)` when the UI draws its own three caption buttons.

Example (`title_bar_insets.inc`):

```cpp
#include "ui/components/titlebar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example(const platform::WindowFrame& f) {
  return title_bar_insets(f);
}
```

Computes `TitleBarInsets` from a `platform::WindowFrame` in C++ code. Use this when positioning elements outside `TitleBar`'s direct child flow that need the same numeric start and end reservations as `--titlebar-inset-start` and `--titlebar-inset-end`.

```cpp
struct TitleBarButtonsProps {
  Color button_color;
  Color symbol_color;
  bool interactive = true;  // false: their look only (no window areas, no commands), for previews
};
```

Configuration for `TitleBarButtons`:

- `button_color` (`Color`, transparent): background override (`--caption-bg`) for the caption button strip, matching `TitleBarProps::button_color`.
- `symbol_color` (`Color`, transparent): glyph color override (`--caption-fg`), matching `TitleBarProps::symbol_color`. High-contrast frame colors override both `button_color` and `symbol_color`.
- `interactive` (`bool`, default `true`): when `true`, registers `platform::HitArea` regions and fires `window_command` on click; pass `false` for static previews without hit areas or window commands.

```cpp
inline Node* TitleBarButtons(const platform::WindowFrame& f, const TitleBarButtonsProps& p, Site site = Site());
```

Hook-using helper (call directly without `component`; `Site` defaults to the call site's source location, so distinct call sites keep independent hook state and only a loop or shared wrapper needs an explicit distinct `site`) taking `f` and `TitleBarButtonsProps` and emitting `<div role="group" aria-label="Window">` positioned at `absolute inset-y-0 right-0 flex items-stretch rtl:right-auto rtl:left-0` with three `<div role="button">` controls: `"Minimize"`, `"Maximize"` (or `"Restore"` when `f.maximized` is `true`), and `"Close"`.

- Uses `47px` buttons with `#c42b1c` close hover/active under `CaptionButtons::Windows11` (`icons::CaptionMinimize`..`+3`), or `46px` buttons with `#e81123` close hover/active under `CaptionButtons::Windows10` (`icons::Caption10Minimize`..`+3`).
- Dims inactive window glyphs (`!f.active`) to `opacity-40` unless hovered or pressed; snaps transitions on the first activation (`DirtySnapTransitions`) and fades subsequent focus changes over `150ms`.
- When `p.interactive` is `true` (default), tags each button with its `platform::HitArea`, calls `prevent_default()` on pointer-down so clicks never steal keyboard focus, and invokes `window_command(doc, cmd)` on click. Pass `{.interactive = false}` for static previews without hit areas or window commands.

Example (`TitleBarButtons.inc`):

```cpp
#include "ui/components/titlebar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  platform::WindowFrame active_normal = {.title_bar = platform::TitleBar::Custom, .active = true};
  platform::WindowFrame inactive_max = {
      .title_bar = platform::TitleBar::Custom, .active = false, .maximized = true};
  return div(
      "flex w-full flex-col gap-2",
      div("relative flex h-10 items-center rounded-md border bg-background px-3 text-sm",
             "Active", TitleBarButtons(active_normal, {.interactive = false})),
      div("relative flex h-10 items-center rounded-md border bg-background px-3 text-sm text-muted-foreground",
             "Inactive, maximized", TitleBarButtons(inactive_max, {.interactive = false})));
}
```

Renders two non-interactive (`{.interactive = false}`) `TitleBarButtons` preview strips inside bordered `h-10` bars: an active normal frame with full-opacity `Minimize`, `Maximize`, and `Close` glyphs, and an inactive maximized frame whose glyphs dim to `40%` opacity and swap `Maximize` for `Restore`.

```cpp
template<typename... C> LibraryNode<detail::TitleBar> TitleBar(const TitleBarProps& p, C&&... children);
```

Direct-call component (`LibraryComponent`, call as `TitleBar(TitleBarProps{...}, children...)`) emitting `<header data-slot="titlebar">` with `data-active="true"|"false"`, `data-maximized="true"|"false"`, `--titlebar-inset-start`, and `--titlebar-inset-end`. In custom title-bar mode, inserts start and end inset spacers around `icon`, `title`, and `children()`, attaches `TitleBarButtons` unless fullscreen or `system_buttons` is non-empty, draws an optional top hairline when `f.top_border > 0`, and registers `platform::HitArea::Caption` via `use_window_areas`.

Example: `type_TitleBarProps.inc`, above.
