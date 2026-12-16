# `ui/components/trace.h`

Compact vertical activity and step traces (`Trace`, `TraceLine`, `TraceIcon`, `TraceTitle`, `TraceDescription`) with optional expandable detail sections (`TraceCollapsible`, `TraceCollapsibleTrigger`, `TraceCollapsibleContent`).

`Trace` arranges one or more `TraceLine` rows in a selectable vertical flex column (`gap-2`). Each `TraceLine` pairs an optional leading `TraceIcon`, a truncating `TraceTitle`, an optional non-shrinking `TraceDescription` (for durations, counts, or diff stats), and an optional trailing `TraceIcon`. Wrapping a `TraceLine` in an `<a>` or `<button>` automatically applies pointer cursor, hover brightening (`text-foreground`), rounded focus-ring styling (`*:has-[>[data-slot=trace-line]]`), and fit-content width.

For steps that carry expandable output or nested sub-steps, wrap a `TraceCollapsibleTrigger` (typically holding a `TraceLine`) and a `TraceCollapsibleContent` inside `TraceCollapsible`. The collapsible primitives build on `detail::collapsible_root`, `CollapsibleTrigger`, and `CollapsibleContent` (`ui/components/accordion.h`), adding an automatic trailing `icons::ChevronRight` chevron that rotates `90deg` when expanded and an indented left-bordered content panel that animates height over `200ms`.

Public signatures share core UI types `Node`, `Str`, `Fn`, and `u8`. The rendered examples below also use `el`, `Tag::A`, `Tag::Pre`, `icon`, and icons `icons::CircleCheck`, `icons::CircleAlert`, `icons::LoaderCircle`, `icons::Circle`, `icons::Terminal`, `icons::FileText`, `icons::Search`, `icons::Globe`, `icons::ArrowUpRight`, `icons::ChevronRight`, and `icons::GitBranch` (`ui/icons.h`).

```cpp
enum class TraceStatus : u8 {
  None, Running, Error, Pending
};
```

`u8` enum classifying a `TraceLine`'s visual state through `data-status`:

- `None`: omits `data-status`; renders in muted foreground (`text-muted-foreground`) and brightens to `text-foreground` on hover inside a link or button.
- `Running`: sets `data-status="running"`, applying a shimmer effect to child `TraceTitle` nodes (`motion-reduce:shimmer-none` disables the animation under reduced motion).
- `Error`: sets `data-status="error"`, coloring the line and any enclosing `TraceCollapsibleTrigger` with `text-destructive`.
- `Pending`: sets `data-status="pending"`, dimming the line to `opacity-60`.

Example (`type_TraceStatus.inc`):

```cpp
#include "ui/components/trace.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

constexpr auto example = TraceStatus::Running;
```

Selects `TraceStatus::Running` as a compile-time constant to pass in `TraceLineProps::status` when an operation is still in progress and its child `TraceTitle` should display the running shimmer style.

```cpp
struct TraceLineProps {
  TraceStatus status = TraceStatus::None;
  Str classes;
};
```

Configuration for `TraceLine`:

- `status` (`TraceStatus`, `TraceStatus::None`): optional status mapped to `data-status="running"|"error"|"pending"` (omitted for `None`).
- `classes` (`Str`, empty): extra utility classes merged after `kTraceLine` for spacing, typography, or color overrides.

Example (`type_TraceLineProps.inc`):

```cpp
#include "ui/components/trace.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return Trace({.classes = "max-w-sm"},
               TraceLine({}, TraceIcon({}, icon("", icons::CircleCheck)),
                         TraceTitle({}, "Compiled 12 translation units")),
               TraceLine({.status = TraceStatus::Error}, TraceIcon({}, icon("", icons::CircleAlert)),
                         TraceTitle({}, "Link failed: missing symbol")),
               TraceLine({.status = TraceStatus::Running}, TraceIcon({}, icon("", icons::LoaderCircle)),
                         TraceTitle({}, "Running integration suite")),
               TraceLine({.status = TraceStatus::Pending}, TraceIcon({}, icon("", icons::Circle)),
                         TraceTitle({}, "Publish release archive")));
}
```

Renders a `Trace` stack with four `TraceLine` rows demonstrating every `TraceStatus` value: default `None` (completed check), `Error` (destructive ink), `Running` (loader icon and shimmer title), and `Pending` (dimmed `opacity-60` step).

```cpp
struct TraceCollapsibleProps {
  bool default_open = false;
  overlay::Controlled<bool> open;
  bool disabled = false;
  Fn<void(bool open)> on_open_change;
  Str classes;
};
```

Configuration for `TraceCollapsible`:

- `open` (`overlay::Controlled<bool>`, default unset): assign `true` or `false` to control expanded state from parent state; leave unset for uncontrolled state.
- `default_open` (`bool`, `false`): initial expanded state at mount when `open` is unset.
- `disabled` (`bool`, `false`): sets `data-disabled=""` on the root and disables the `TraceCollapsibleTrigger` button.
- `on_open_change` (`Fn<void(bool open)>`, empty): invoked with the next open boolean whenever the trigger is clicked, in both controlled and uncontrolled modes.
- `classes` (`Str`, empty): extra utility classes merged after `kTraceCollapsible`.

Example (`type_TraceCollapsibleProps.inc`):

```cpp
#include "ui/components/trace.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return Trace({.classes = "max-w-sm"},
      TraceCollapsible({.default_open = true},
                       TraceCollapsibleTrigger({},
                                               TraceLine({}, TraceIcon({}, icon("", icons::Terminal)),
                                                         TraceTitle({}, "Ran build.bat tests"))),
                       TraceCollapsibleContent({},
                                               el(Tag::Pre, "rounded-md bg-muted p-3 text-xs", "42 passed, 0 failed (1.8s)"))),
      TraceCollapsible({},
                       TraceCollapsibleTrigger({},
                                               TraceLine({}, TraceIcon({}, icon("", icons::FileText)),
                                                         TraceTitle({}, "Inspected 3 log files"))),
                       TraceCollapsibleContent({}, "No warnings recorded.")));
}
```

Mounts two `TraceCollapsible` sections inside a `Trace` container: the first starts expanded (`default_open = true`) to reveal a `<pre>` test summary behind the left guide border, while the second remains collapsed until clicked.

```cpp
struct TracePartProps {
  Str classes;
};
```

Props shared by `Trace`, `TraceIcon`, `TraceTitle`, `TraceDescription`, `TraceCollapsibleTrigger`, and `TraceCollapsibleContent`. Its single `classes` field (default empty) appends utility classes after each part's built-in layout or typography classes so yours win on conflict. Pass `{}` for defaults or `{.classes = "..."}` to override weight, color, or spacing.

```cpp
template<typename... C> Node* Trace(const TracePartProps& p, C&&... children);
```

Variadic container (`template<typename... C>`) emitting `<div data-slot="trace">` with vertical `gap-2` layout, `select-text`, and focus-ring plus fit-width rules targeting any direct child element (such as an `<a>` or `<button>`) that wraps a `TraceLine`.

Example (`Trace.inc`):

```cpp
#include "ui/components/trace.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return Trace({.classes = "max-w-sm"},
      TraceLine({}, TraceIcon({}, icon("", icons::Search)),
                TraceTitle({}, "Searched workspace for layout_pass")),
      TraceLine({}, TraceIcon({}, icon("", icons::FileText)),
                TraceTitle({}, "Read ui/style.h")),
      el(Tag::A, "block",
            TraceLine({}, TraceIcon({}, icon("", icons::Globe)),
                      TraceTitle({}, "Style engine reference"),
                      TraceIcon({}, icon("", icons::ArrowUpRight))))
          ->attr("href", "#"));
}
```

Composes two static `TraceLine` entries alongside a clickable `<a>` link row inside `Trace`, showing how `Trace` stacks rows vertically with `gap-2` and automatically applies fit-width and focus-ring styles to direct link children wrapping a `TraceLine`.

```cpp
template<typename... C> Node* TraceLine(const TraceLineProps& p, C&&... children);
```

Variadic row (`template<typename... C>`) emitting `<span data-slot="trace-line">` (plus `data-status` when `p.status != TraceStatus::None`). Lays out `TraceIcon`, `TraceTitle`, and `TraceDescription` children horizontally with `gap-2` and `text-sm`, automatically enabling pointer cursor and hover contrast inside links and buttons.

Example: `type_TraceLineProps.inc`, above.

```cpp
template<typename... C> Node* TraceIcon(const TracePartProps& p, C&&... children);
```

Variadic decorative icon slot (`template<typename... C>`) emitting `<span data-slot="trace-icon" aria-hidden="true">` (`size-4 shrink-0`). Automatically sizes child SVG icons without an explicit `size-*` class to `16px` (`size-4`), and pulls trailing icons placed after a `TraceTitle` closer with `-ml-1`.

Example (`TraceIcon.inc`):

```cpp
#include "ui/components/trace.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return TraceLine({}, TraceIcon({}, icon("", icons::FileText)),
                   TraceTitle({}, "Opened docs/reference.md"),
                   TraceIcon({}, icon("", icons::ChevronRight)));
}
```

Places `TraceIcon` both before and after `TraceTitle` inside a single `TraceLine`, illustrating automatic `16px` SVG icon sizing, `aria-hidden="true"` decorative semantics, and the tighter `-ml-1` margin applied automatically to icons following a `TraceTitle`.

```cpp
template<typename... C> Node* TraceTitle(const TracePartProps& p, C&&... children);
```

Variadic primary text slot (`template<typename... C>`) emitting `<span data-slot="trace-title">` (`min-w-0 truncate motion-reduce:shimmer-none`). Keeps titles on a single non-wrapping line inside constrained containers while leaving sibling icons and descriptions visible, and receives the shimmer animation under `TraceStatus::Running`.

Example (`TraceTitle.inc`):

```cpp
#include "ui/components/trace.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return Trace({.classes = "max-w-sm"},
               TraceLine({}, TraceIcon({}, icon("", icons::FileText)),
                         TraceTitle({}, "Parsed consumer-api.json"),
                         TraceDescription({}, "112 headers")),
               TraceLine({}, TraceIcon({}, icon("", icons::CircleCheck)),
                         TraceTitle({.classes = "font-medium text-foreground"}, "Generated API reference"),
                         TraceDescription({}, "0.4s")));
}
```

Pairs a default muted `TraceTitle` (`"Parsed consumer-api.json"`) with a second `TraceTitle` passing `"font-medium text-foreground"` to emphasize the completed `"Generated API reference"` step alongside leading icons and `TraceDescription` metadata.

```cpp
template<typename... C> Node* TraceDescription(const TracePartProps& p, C&&... children);
```

Variadic metadata slot (`template<typename... C>`) emitting `<span data-slot="trace-description">` (`shrink-0 text-muted-foreground/70 tabular-nums`) for compact secondary values such as diff stats, timings, or match counts beside a `TraceTitle`.

Example (`TraceDescription.inc`):

```cpp
#include "ui/components/trace.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return Trace({.classes = "max-w-sm"},
               TraceLine({}, TraceIcon({}, icon("", icons::FileText)),
                         TraceTitle({}, "Edited layout_grid.cpp"),
                         TraceDescription({.classes = "font-mono"}, "+48 -12")),
               TraceLine({}, TraceIcon({}, icon("", icons::Terminal)),
                         TraceTitle({}, "Ran unit tests"),
                         TraceDescription({}, "14s")),
               TraceLine({}, TraceIcon({}, icon("", icons::Search)),
                         TraceTitle({}, "Matched symbols"),
                         TraceDescription({}, "8 results")));
}
```

Displays three `TraceLine` rows combining `TraceIcon`, `TraceTitle`, and `TraceDescription` with `shrink-0` and `tabular-nums` alignment for monospace diff line counts (`"+48 -12"`), elapsed test duration (`"14s"`), and search result counts (`"8 results"`).

```cpp
template<typename... C> Node* TraceCollapsible(const TraceCollapsibleProps& p, C&&... children);
```

Variadic helper (`template<typename... C>`) mounting the collapsible trace container via `component` on top of `detail::collapsible_root` (`ui/components/accordion.h`). Emits `<div data-slot="trace-collapsible" data-state="open|closed">` (and `data-disabled=""` when `disabled`) and provides collapsible context to `TraceCollapsibleTrigger` and `TraceCollapsibleContent`. Call `TraceCollapsible(...)` directly instead of wrapping it in `component`.

Example: `type_TraceCollapsibleProps.inc`, above.

```cpp
template<typename... C> Node* TraceCollapsibleTrigger(const TracePartProps& p, C&&... children);
```

Variadic helper (`template<typename... C>`) that wraps `children` (typically a `TraceLine`) and an automatic trailing `icons::ChevronRight` inside a `<button type="button" data-slot="trace-collapsible-trigger">` wired through `CollapsibleTrigger` (`aria-expanded`, `aria-controls`, `data-state`). Rotates the chevron `90deg` when expanded and inherits `text-destructive` if any descendant carries `data-status="error"`. Must be rendered inside a `TraceCollapsible`.

Example (`TraceCollapsibleTrigger.inc`):

```cpp
#include "ui/components/trace.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return Trace({.classes = "max-w-sm"},
      TraceCollapsible({},
                       TraceCollapsibleTrigger({},
                                               TraceLine({}, TraceIcon({}, icon("", icons::Terminal)),
                                                         TraceTitle({}, "Show compiler diagnostics"))),
                       TraceCollapsibleContent({}, "0 errors, 0 warnings")),
      TraceCollapsible({},
                       TraceCollapsibleTrigger({},
                                               TraceLine({.status = TraceStatus::Error},
                                                         TraceIcon({}, icon("", icons::CircleAlert)),
                                                         TraceTitle({}, "Failed to verify checksums"))),
                       TraceCollapsibleContent({}, "SHA-256 mismatch in archive.zip")));
}
```

Shows two `TraceCollapsibleTrigger` buttons inside `TraceCollapsible` wrappers: a neutral diagnostics trigger with its automatic trailing `icons::ChevronRight`, and an error trigger whose child `TraceStatus::Error` line tints both the label and chevron with `text-destructive`.

```cpp
template<typename... C> Node* TraceCollapsibleContent(const TracePartProps& p, C&&... children);
```

Variadic helper (`template<typename... C>`) that wraps `children` inside `<div data-slot="trace-collapsible-content-inner">` (with a left guide border, `pl-4` indentation, and `leading-relaxed wrap-break-word`) and mounts `CollapsibleContent` (`data-slot="trace-collapsible-content"`) animating height over `200ms`. Always returns a non-null component `Node*` via `component(detail::trace_collapsible_content, inner)`; its mounted component renders nothing (returns `nullptr` during reconciliation) while closed and unmounted, and must be rendered inside a `TraceCollapsible`.

Example (`TraceCollapsibleContent.inc`):

```cpp
#include "ui/components/trace.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return TraceCollapsible({.default_open = true},
      TraceCollapsibleTrigger({},
                              TraceLine({}, TraceIcon({}, icon("", icons::GitBranch)),
                                        TraceTitle({}, "Committed build configuration"))),
      TraceCollapsibleContent({},
          Trace({},
                TraceLine({}, TraceTitle({}, "Added config.toml"), TraceDescription({.classes = "font-mono"}, "+18")),
                TraceLine({}, TraceTitle({}, "Updated build.bat"), TraceDescription({.classes = "font-mono"}, "+4 -2")))));
}
```

Expands a `TraceCollapsibleContent` panel (`default_open = true`) containing a nested `Trace` of two modified files, demonstrating the indented left guide border (`border-l pl-4`) and height-animated content container beneath `TraceCollapsibleTrigger`.
