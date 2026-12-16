# `ui/components/sidebar.h`

Responsive application navigation for desktop panels and narrow-viewport modal sheets. Mount `SidebarProvider` around one `Sidebar` and a sibling `SidebarInset` main area; stateful sidebar parts read context from that provider, while stateless helpers wrap `Input` (`InputProps`) and `Separator`, navigation links optionally call `use_navigate`, and `SidebarTrigger` renders `icons::PanelLeft`. On viewports narrower than `768px` (`48rem`), a collapsible sidebar automatically renders inside a modal `SheetContent` drawer without altering the persisted desktop preference, and `Ctrl+B` toggles the active panel from anywhere outside `<input>`, `<textarea>`, `contenteditable`, or a nested provider.

Public signatures share core UI types `Node`, `Str`, `Fn`, `Tag`, and `u8`. Call every sidebar component and builder directly without `component`; the rendered examples below also use `el`, `div`, `txt`, `icon`, and `icons` (`Mail`, `FileText`), plus `component` for a custom component calling `use_sidebar`.

```cpp
enum class SidebarSide : u8 {
  Left, Right
};
```

`u8` enum choosing which horizontal edge of `SidebarProvider` the `Sidebar` panel attaches to (`Left` or `Right`). `SidebarProvider` exposes the registered side as `data-side="left"` or `data-side="right"`, flipping its flex row via `data-[side=right]:flex-row-reverse`, while `Sidebar` moves its dividing border to `border-r` or `border-l` and `SidebarRail` moves to the inner edge. On viewports below `768px`, the mobile `SheetContent` slides from the matching edge.

Example (`type_SidebarSide.inc`):

```cpp
#include "ui/components/sidebar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

constexpr auto example = SidebarSide::Left;
```

Selects `SidebarSide::Left` as a compile-time constant. Pass `SidebarSide::Left` (the default) or `SidebarSide::Right` in `SidebarProps::side` to dock the desktop panel and mobile sheet on the corresponding edge.

```cpp
enum class SidebarVariant : u8 {
  Sidebar, Floating, Inset
};
```

`u8` enum selecting the visual surface treatment of `Sidebar` and its sibling `SidebarInset`: `Sidebar` (default flush panel with a border along the inner edge), `Floating` (detached panel with `m-2`, `rounded-lg`, full `border`, and `shadow-sm`), or `Inset` (borderless panel on `bg-sidebar` while `SidebarProvider` sets `--sidebar-inset-margin`, `--sidebar-inset-radius`, and `--sidebar-inset-shadow-color` so `SidebarInset` renders as an elevated rounded card).

Example (`type_SidebarVariant.inc`):

```cpp
#include "ui/components/sidebar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

constexpr auto example = SidebarVariant::Sidebar;
```

Selects `SidebarVariant::Sidebar` as a compile-time constant. Pass `SidebarVariant::Sidebar`, `SidebarVariant::Floating`, or `SidebarVariant::Inset` in `SidebarProps::variant` to choose between flush inner-bordered, detached floating, and elevated inset-card layouts inside `SidebarProvider`.

```cpp
enum class SidebarCollapsible : u8 {
  Offcanvas, Icon, None
};
```

`u8` enum controlling how `Sidebar` behaves when collapsed on desktop and whether it switches to a mobile sheet below `768px`: `Offcanvas` (default; shrinks to a `w-2` strip hiding every child except `data-slot="sidebar-rail"`), `Icon` (shrinks from `w-64` to `w-12` while icon-mode utility classes hide labels, badges, actions, and submenus), or `None` (always expanded on every viewport, disabling `Ctrl+B`, hiding `SidebarTrigger` and `SidebarRail`, and keeping the inline panel even below `768px`).

Example (`type_SidebarCollapsible.inc`):

```cpp
#include "ui/components/sidebar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

constexpr auto example = SidebarCollapsible::Offcanvas;
```

Selects `SidebarCollapsible::Offcanvas` as a compile-time constant. Pass `Offcanvas`, `Icon`, or `None` in `SidebarProps::collapsible` to choose thin-strip offcanvas collapse, icon-only rail collapse, or a permanently expanded sidebar that also stays inline below `768px`.

```cpp
struct SidebarProviderProps {
  bool default_open = true;
  overlay::Controlled<bool> open;
  Fn<void(bool)> on_open_change;
  Str classes;
};
```

Configuration passed to `SidebarProvider(props, ...)`. Controls whether the desktop open preference is managed internally or by the caller, notifies when the desktop preference changes, and appends extra utility classes to the root flex container.

- `default_open` (`bool`, default `true`): initial desktop expanded state when `open` is unset; ignored once mounted unless the provider remounts.
- `open` (`overlay::Controlled<bool>`, default unset): leave unset for uncontrolled desktop state; assign `true` or `false` so `SidebarProvider` reads `open` directly and never mutates internal desktop state on toggle or `set_open`, only invoking `on_open_change(next)` with the requested value.
- `on_open_change` (`Fn<void(bool)>`): optional callback fired after an uncontrolled desktop state update or when a controlled provider requests a new desktop `open` value; mobile sheet toggles do not invoke it.
- `classes` (`Str`): extra utility classes merged onto the `data-slot="sidebar-provider"` flex root `<div>`.

```cpp
struct SidebarProps {
  SidebarSide side = SidebarSide::Left;
  SidebarVariant variant = SidebarVariant::Sidebar;
  SidebarCollapsible collapsible = SidebarCollapsible::Offcanvas;
  Str label = "Navigation";
  Str classes;
};
```

Configuration passed to `Sidebar(props, ...)`. Registers the panel's side, visual variant, and collapse mode with the enclosing `SidebarProvider` during a layout effect so the provider, `SidebarTrigger`, `SidebarRail`, and `SidebarInset` stay synchronized.

- `side` (`SidebarSide`, default `SidebarSide::Left`): horizontal edge where the desktop `<nav>` and mobile `SheetContent` attach.
- `variant` (`SidebarVariant`, default `SidebarVariant::Sidebar`): visual framing (`Sidebar`, `Floating`, or `Inset`), written to `data-variant` on both the provider and `<nav>`.
- `collapsible` (`SidebarCollapsible`, default `SidebarCollapsible::Offcanvas`): collapse strategy (`Offcanvas`, `Icon`, or `None`), controlling desktop collapse styling, `Ctrl+B`, trigger/rail availability, and mobile sheet switching.
- `label` (`Str`, default `"Navigation"`): accessible name applied to `aria-label` on the `<nav>` landmark and to the `sr-only` `SheetTitle` when rendered as a mobile drawer.
- `classes` (`Str`): extra utility classes merged onto the `<nav data-slot="sidebar">` element in both desktop and mobile modes.

```cpp
struct SidebarPartProps {
  Str classes;
};
```

Shared props struct used by `SidebarTrigger`, `SidebarRail`, `SidebarSeparator`, and all structural sidebar builders (`SidebarHeader`, `SidebarContent`, `SidebarFooter`, `SidebarInset`, `SidebarGroup`, `SidebarGroupLabel`, `SidebarGroupContent`, `SidebarMenu`, `SidebarMenuItem`, `SidebarMenuSub`, `SidebarMenuSubItem`, and `SidebarMenuBadge`). Holds a single `classes` (`Str`) field merged after the part's built-in utility classes.

```cpp
template<typename... C> LibraryNode<detail::SidebarProvider> SidebarProvider(const SidebarProviderProps& p, C&&... children);
```

Stateful context root (`SidebarProvider(props, ...)`) that owns desktop open state, transient mobile sheet state (`mobile_open`, reset to `false` whenever the viewport widens to `768px` or above), and the registered `Sidebar` configuration. Renders a `<div data-slot="sidebar-provider">` with `tabindex="-1"`, `data-side`, `data-variant`, and `--sidebar-inset-*` CSS variables, and attaches the `Ctrl+B` keyboard shortcut handler (ignoring repeated, prevented, or modified keys and events inside `<input>`, `<textarea>`, `contenteditable` other than `"false"`, or nested providers).

```cpp
template<typename... C> LibraryNode<detail::Sidebar> Sidebar(const SidebarProps& p, C&&... children);
```

Responsive `<nav data-slot="sidebar">` landmark (`Sidebar(props, ...)`) inside a `SidebarProvider`. Only one `Sidebar` may claim a given provider: a second `Sidebar` returns `nullptr` (logging once in debug builds), and mounting outside a provider triggers `IW_PANIC` in debug builds. On desktop, renders a `w-64` panel with `data-state="expanded"|"collapsed"` and `data-collapsible=""|"icon"|"offcanvas"`, restoring focus to `SidebarRail`, `SidebarTrigger`, another non-editor tabbable descendant, or the provider root if collapsing hides the focused descendant. Below `768px` with `collapsible != None`, renders inside a modal `SheetContent` drawer with screen-reader `SheetTitle` and `SheetDescription`.

```cpp
template<typename... C> LibraryNode<detail::SidebarTrigger> SidebarTrigger(const SidebarPartProps& p, C&&... children);
```

Toggle button (`SidebarTrigger(props)`) inside `SidebarProvider`. Renders a `size-7` `<button type="button" data-slot="sidebar-trigger">` containing `icons::PanelLeft`, `aria-label="Toggle sidebar"`, and `aria-expanded="true"|"false"` tracking the active desktop or mobile state. Sets `aria-controls` to the sidebar ID on desktop and while the mobile sheet is open, adds `aria-haspopup="dialog"` in mobile mode, and returns `nullptr` when `collapsible == SidebarCollapsible::None` (or before a `Sidebar` registers).

```cpp
template<typename... C> LibraryNode<detail::SidebarRail> SidebarRail(const SidebarPartProps& p, C&&... children);
```

Thin `w-2` interactive edge strip (`SidebarRail(props)`) inside `Sidebar`. Positioned at `inset-y-0` along the panel's inner edge (`right-0` when `side == Left`, `left-0` when `side == Right`), it renders a `<button type="button" data-slot="sidebar-rail">` with `aria-label="Toggle sidebar rail"`, `aria-expanded`, and `aria-controls`. Clicking toggles the desktop sidebar, and the rail remains visible when `collapsible == Offcanvas` collapses every other child. Returns `nullptr` when `collapsible == None` or in mobile mode.

Example (`type_SidebarProviderProps.inc`):

```cpp
#include "ui/components/sidebar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("flex h-56 w-[520px] overflow-hidden rounded-lg border border-border",
      SidebarProvider({},
          Sidebar({.collapsible = SidebarCollapsible::Icon, .label = "Workspace"},
              SidebarHeader({}, txt("px-2 py-1 text-sm font-semibold", "Studio")),
              SidebarContent({},
                  SidebarGroup({},
                      SidebarGroupLabel({}, "Sections"),
                      SidebarGroupContent({},
                          SidebarMenu({},
                              SidebarMenuItem({},
                                  SidebarMenuButton({.active = true, .label = "Inbox"},
                                      icon("", icons::Mail), "Inbox")),
                              SidebarMenuItem({},
                                  SidebarMenuButton({.label = "Notes"},
                                      icon("", icons::FileText), "Notes")))))),
              SidebarRail({})),
          SidebarInset({.classes = "gap-2 p-4"},
              div("flex items-center gap-2",
                  SidebarTrigger({}),
                  txt("text-sm font-medium", "Inbox")),
              txt("text-sm text-muted-foreground", "Select a section from the sidebar."))));
}
```

Mounts a complete `SidebarProvider` workspace pairing an icon-collapsible `Sidebar` (`SidebarHeader`, `SidebarContent`, `SidebarGroup`, `SidebarGroupLabel`, `SidebarGroupContent`, `SidebarMenu`, `SidebarMenuItem`, `SidebarMenuButton`, and `SidebarRail`) beside a `SidebarInset` main area holding `SidebarTrigger` and page content.

```cpp
template<typename... C> Node* SidebarHeader(const SidebarPartProps& p, C&&... children);
```

Plain builder returning `<header data-slot="sidebar-header">` with `flex flex-col gap-2 p-2` plus optional `SidebarPartProps::classes` and variadic children. Place workspace switchers, brand titles, or `SidebarInput` search controls here so they stay pinned above the scrollable `SidebarContent` region.

Example (`SidebarHeader.inc`):

```cpp
#include "ui/components/sidebar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("w-60 rounded-md border border-sidebar-border bg-sidebar text-sidebar-foreground",
      SidebarHeader({.classes = "gap-0.5"},
          txt("px-2 text-sm font-semibold", "Studio Docs"),
          txt("px-2 text-xs text-sidebar-foreground/70", "Workspace v2.4")));
}
```

Renders `SidebarHeader` inside a bordered `w-60` sidebar surface with a workspace title and version subtitle, using `gap-0.5` to tighten the vertical spacing between the two lines.

```cpp
template<typename... C> Node* SidebarContent(const SidebarPartProps& p, C&&... children);
```

Plain builder returning `<div data-slot="sidebar-content">` with `flex min-h-0 flex-1 flex-col gap-2 overflow-auto` and `group-data-[collapsible=icon]/sidebar:overflow-hidden`. Holds one or more `SidebarGroup` sections between `SidebarHeader` and `SidebarFooter` so navigation scrolls independently when items exceed the panel height.

Example: `type_SidebarProviderProps.inc`, above.

```cpp
template<typename... C> Node* SidebarFooter(const SidebarPartProps& p, C&&... children);
```

Plain builder returning `<footer data-slot="sidebar-footer">` with `flex flex-col gap-2 p-2` plus optional `SidebarPartProps::classes` and variadic children. Place signed-in account summaries, quick status badges, or settings triggers here so they stay anchored at the bottom of `Sidebar`.

Example (`SidebarFooter.inc`):

```cpp
#include "ui/components/sidebar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("w-60 rounded-md border border-sidebar-border bg-sidebar text-sidebar-foreground",
      SidebarFooter({.classes = "gap-0.5"},
          txt("px-2 text-sm font-medium", "Maya Lin"),
          txt("px-2 text-xs text-sidebar-foreground/70", "maya@example.com")));
}
```

Renders `SidebarFooter` inside a bordered `w-60` sidebar surface showing a compact two-line account summary (`Maya Lin` and `maya@example.com`), passing `gap-0.5` to override the default `gap-2` vertical stack spacing.

```cpp
template<typename... C> Node* SidebarInset(const SidebarPartProps& p, C&&... children);
```

Plain builder returning `<main data-slot="sidebar-inset">` with `relative flex min-w-0 flex-1 flex-col bg-background` that consumes `--sidebar-inset-margin`, `--sidebar-inset-radius`, and `--sidebar-inset-shadow-color` from `SidebarProvider`. Renders flush for `Sidebar` and `Floating` variants and as a rounded, elevated surface when `SidebarVariant::Inset` is active.

Example: `type_SidebarProviderProps.inc`, above.

```cpp
template<typename... C> Node* SidebarGroup(const SidebarPartProps& p, C&&... children);
```

Plain builder returning `<div data-slot="sidebar-group">` with `relative flex w-full min-w-0 flex-col p-2`. Groups a `SidebarGroupLabel`, optional `SidebarGroupAction`, and `SidebarGroupContent` or `SidebarMenu` into one logical navigation section inside `SidebarContent`.

Example (`SidebarGroup.inc`):

```cpp
#include "ui/components/sidebar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("w-60 rounded-md border border-sidebar-border bg-sidebar text-sidebar-foreground",
      SidebarGroup({},
          SidebarGroupLabel({}, "Workspace"),
          SidebarGroupContent({},
              SidebarMenu({},
                  SidebarMenuItem({}, SidebarMenuButton({.active = true}, "Overview")),
                  SidebarMenuItem({}, SidebarMenuButton({}, "Activity"))))));
}
```

Combines `SidebarGroup`, `SidebarGroupLabel`, `SidebarGroupContent`, `SidebarMenu`, `SidebarMenuItem`, and `SidebarMenuButton` on a bordered `w-60` sidebar surface to display a `Workspace` section containing an active `Overview` row above an inactive `Activity` row.

```cpp
template<typename... C> Node* SidebarGroupLabel(const SidebarPartProps& p, C&&... children);
```

Plain builder returning `<div data-slot="sidebar-group-label">` with `flex h-8 shrink-0 items-center rounded-md px-2 text-xs font-medium text-sidebar-foreground/70`. Place it as the heading of a `SidebarGroup`; it automatically hides when its enclosing `Sidebar` collapses to icons (`group-data-[collapsible=icon]/sidebar:hidden`).

Example (`SidebarGroupLabel.inc`):

```cpp
#include "ui/components/sidebar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("w-60 rounded-md border border-sidebar-border bg-sidebar text-sidebar-foreground",
      SidebarGroup({},
          SidebarGroupLabel({}, "Projects"),
          SidebarMenu({},
              SidebarMenuItem({}, SidebarMenuButton({}, "Roadmap")))));
}
```

Displays `SidebarGroupLabel` (`"Projects"`) inside a `SidebarGroup` above a `Roadmap` `SidebarMenuButton` on a `w-60` sidebar surface so the muted `text-xs font-medium` section heading visually separates from regular `text-sm` menu rows.

```cpp
template<typename... C> Node* SidebarGroupContent(const SidebarPartProps& p, C&&... children);
```

Plain builder returning `<div data-slot="sidebar-group-content">` with `w-full text-sm` plus optional `SidebarPartProps::classes` and variadic children. Wraps a group's `SidebarMenu` or custom widgets beneath `SidebarGroupLabel` so section body text inherits `text-sm`.

Example (`SidebarGroupContent.inc`):

```cpp
#include "ui/components/sidebar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("w-60 rounded-md border border-sidebar-border bg-sidebar text-sidebar-foreground",
      SidebarGroup({},
          SidebarGroupLabel({}, "Library"),
          SidebarGroupContent({},
              SidebarMenu({},
                  SidebarMenuItem({}, SidebarMenuButton({}, "Documents")),
                  SidebarMenuItem({}, SidebarMenuButton({}, "Templates"))))));
}
```

Wraps a two-item `SidebarMenu` (`Documents` and `Templates`) inside `SidebarGroupContent` beneath a `Library` `SidebarGroupLabel` on a bordered `w-60` sidebar surface so section body items share `w-full text-sm` layout and typography.

```cpp
template<typename... C> Node* SidebarMenu(const SidebarPartProps& p, C&&... children);
```

Plain builder returning `<ul data-slot="sidebar-menu">` with `flex w-full min-w-0 flex-col gap-1`. Holds `SidebarMenuItem` entries and provides consistent `gap-1` vertical spacing across primary navigation items inside a `SidebarGroup` or `SidebarGroupContent`.

```cpp
template<typename... C> Node* SidebarMenuItem(const SidebarPartProps& p, C&&... children);
```

Plain builder returning `<li data-slot="sidebar-menu-item">` with `group/menu-item relative`. Establishes the positioning context and hover/focus group scope used by sibling `SidebarMenuButton`, `SidebarMenuAction`, `SidebarMenuBadge`, and nested `SidebarMenuSub` elements.

Example: `type_SidebarProviderProps.inc`, above.

```cpp
template<typename... C> Node* SidebarMenuSub(const SidebarPartProps& p, C&&... children);
```

Plain builder returning `<ul data-slot="sidebar-menu-sub">` with `mx-3.5 flex min-w-0 flex-col gap-1 border-s border-sidebar-border px-2.5 py-0.5`. Indents nested `SidebarMenuSubItem` entries beside a start-edge hairline and hides completely when the sidebar collapses to icons (`group-data-[collapsible=icon]/sidebar:hidden`).

Example (`SidebarMenuSub.inc`):

```cpp
#include "ui/components/sidebar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("w-60 rounded-md border border-sidebar-border bg-sidebar p-2 text-sidebar-foreground",
      SidebarMenu({},
          SidebarMenuItem({},
              SidebarMenuButton({}, "Guides"),
              SidebarMenuSub({},
                  SidebarMenuSubItem({}, SidebarMenuSubButton({.active = true}, "Getting started")),
                  SidebarMenuSubItem({}, SidebarMenuSubButton({}, "Themes"))))));
}
```

Nests `SidebarMenuSub` inside a `SidebarMenuItem` beneath a top-level `Guides` `SidebarMenuButton`, displaying two `SidebarMenuSubButton` rows (`Getting started` active and `Themes` inactive) beside the indented `border-s border-sidebar-border` guide line.

```cpp
template<typename... C> Node* SidebarMenuSubItem(const SidebarPartProps& p, C&&... children);
```

Plain builder returning `<li data-slot="sidebar-menu-sub-item">` with `group/menu-sub-item relative`. Wraps each `SidebarMenuSubButton` inside a `SidebarMenuSub` list to maintain valid list semantics, relative positioning for overlays, and a named group scope for custom item styling.

Example (`SidebarMenuSubItem.inc`):

```cpp
#include "ui/components/sidebar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("w-60 rounded-md border border-sidebar-border bg-sidebar p-2 text-sidebar-foreground",
      SidebarMenuSub({},
          SidebarMenuSubItem({}, SidebarMenuSubButton({.active = true}, "Components")),
          SidebarMenuSubItem({}, SidebarMenuSubButton({}, "Icons"))));
}
```

Renders two `SidebarMenuSubItem` rows (`Components` highlighted with `active = true` and `Icons` in default style) inside a `SidebarMenuSub` on a bordered `w-60` sidebar surface to demonstrate nested list item layout.

```cpp
template<typename... C> Node* SidebarMenuBadge(const SidebarPartProps& p, C&&... children);
```

Plain builder returning `<span data-slot="sidebar-menu-badge">` with `pointer-events-none absolute end-1 top-1 flex h-5 min-w-5 items-center justify-center rounded-md px-1 text-xs`. Renders non-interactive count or status pills aligned to the trailing edge of a `SidebarMenuItem` and hides in icon-collapsed mode (`group-data-[collapsible=icon]/sidebar:hidden`).

Example (`SidebarMenuBadge.inc`):

```cpp
#include "ui/components/sidebar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("w-60 rounded-md border border-sidebar-border bg-sidebar p-2 text-sidebar-foreground",
      SidebarMenu({},
          SidebarMenuItem({},
              SidebarMenuButton({.active = true}, icon("", icons::Mail), "Inbox"),
              SidebarMenuBadge({}, "12")),
          SidebarMenuItem({},
              SidebarMenuButton({}, icon("", icons::FileText), "Drafts"),
              SidebarMenuBadge({}, "3"))));
}
```

Pairs `SidebarMenuBadge` (`"12"` and `"3"`) with `SidebarMenuButton` rows inside `SidebarMenuItem` so each counter stays right-aligned over the trailing end of its row without intercepting pointer clicks.

```cpp
enum class SidebarMenuButtonVariant : u8 {
  Default, Outline
};
```

`u8` enum choosing the visual border and surface of `SidebarMenuButton`: `Default` (borderless row that highlights with `bg-sidebar-accent` on hover or `active = true`) or `Outline` (`border border-sidebar-border bg-background` framing the row as a distinct button).

Example (`type_SidebarMenuButtonVariant.inc`):

```cpp
#include "ui/components/sidebar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

constexpr auto example = SidebarMenuButtonVariant::Outline;
```

Selects `SidebarMenuButtonVariant::Outline` as a compile-time constant. Pass `SidebarMenuButtonVariant::Default` or `SidebarMenuButtonVariant::Outline` in `SidebarMenuButtonProps::variant` to choose between borderless sidebar rows and bordered `bg-background` buttons inside `SidebarMenu` items.

```cpp
enum class SidebarMenuButtonSize : u8 {
  Sm, Default, Lg
};
```

`u8` enum selecting the height and typography of `SidebarMenuButton`: `Sm` (`h-7 text-xs`, `data-size="sm"`), `Default` (`h-8 text-sm`, `data-size="default"`), or `Lg` (`h-12 text-sm`, `data-size="lg"`). Sibling `SidebarMenuAction` buttons read `peer-data-[size=*]/menu-button` to align vertically with the chosen size.

Example (`type_SidebarMenuButtonSize.inc`):

```cpp
#include "ui/components/sidebar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

constexpr auto example = SidebarMenuButtonSize::Sm;
```

Selects `SidebarMenuButtonSize::Sm` as a compile-time constant. Pass `SidebarMenuButtonSize::Sm`, `SidebarMenuButtonSize::Default`, or `SidebarMenuButtonSize::Lg` in `SidebarMenuButtonProps::size` to choose compact `h-7`, standard `h-8`, or tall `h-12` navigation rows inside `SidebarMenu`.

```cpp
struct SidebarMenuButtonProps {
  SidebarMenuButtonVariant variant = SidebarMenuButtonVariant::Default;
  SidebarMenuButtonSize size = SidebarMenuButtonSize::Default;
  bool active = false;
  bool disabled = false;
  Str label;
  Str href;
  Fn<void()> on_click;
  Str classes;
};
```

Configuration passed to `SidebarMenuButton`. Controls variant, size, active/disabled states, optional link target, activation callback, and extra classes.

- `variant` (`SidebarMenuButtonVariant`, default `SidebarMenuButtonVariant::Default`): borderless or `Outline` styling.
- `size` (`SidebarMenuButtonSize`, default `SidebarMenuButtonSize::Default`): row height and text scale (`Sm`, `Default`, or `Lg`).
- `active` (`bool`, default `false`): sets `data-active="true"` (highlighting with `bg-sidebar-accent` and `font-medium`), and sets `aria-current="page"` when `href` is non-empty.
- `disabled` (`bool`, default `false`): applies the `disabled` attribute (`disabled:opacity-50`) and skips click handling; when `href` is non-empty, omits the `href` attribute and adds `role="link"` and `aria-disabled="true"`.
- `label` (`Str`): optional `aria-label` (especially useful when collapsing to `SidebarCollapsible::Icon` hides visible text).
- `href` (`Str`): when non-empty, renders `<a data-slot="sidebar-menu-button">` via an internal `component` link component that routes through `use_navigate` unless `on_click` overrides activation; when empty, renders `<button type="button">`.
- `on_click` (`Fn<void()>`): activation callback; ignored when `disabled = true`, and takes precedence over router navigation when `href` is also set.
- `classes` (`Str`): extra utility classes merged onto the button or anchor element.

Example (`type_SidebarMenuButtonProps.inc`):

```cpp
#include "ui/components/sidebar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example(const SidebarMenuButtonProps& value) { return value.variant; }
```

Reads `SidebarMenuButtonProps::variant` from a `const SidebarMenuButtonProps&` parameter, illustrating how wrapper functions can inspect a caller's button props (whose default variant is `SidebarMenuButtonVariant::Default`) before forwarding them to `SidebarMenuButton`.

```cpp
template<typename... C> Node* SidebarMenuButton(const SidebarMenuButtonProps& p, C&&... children);
```

Primary interactive navigation row builder inside `SidebarMenuItem`. Emits `<a data-slot="sidebar-menu-button">` (through an internal memoized component comparing `label`, `href`, and `classes` views by pointer and length) when `p.href` is non-empty, or `<button type="button" data-slot="sidebar-menu-button">` otherwise. Marks itself as `peer/menu-button` with `data-size` (`"sm"`, `"default"`, `"lg"`) and `data-active` (`"true"` or `"false"`), shrinks to `size-8` in `SidebarCollapsible::Icon` mode, and styles direct `<svg>` children at `size-4 shrink-0`. Note that `aria-current="page"` and `aria-disabled="true"` are emitted on the `href` link branch, while the `<button>` branch uses `data-active` and the native `disabled` attribute.

Example: `type_SidebarProviderProps.inc`, above.

```cpp
struct SidebarMenuSkeletonProps {
  bool show_icon = false;
  Str classes;
};
```

Configuration passed to `SidebarMenuSkeleton`. Holds two fields: `show_icon` (`bool`, default `false`) to include a `size-4 shrink-0 rounded-md bg-sidebar-accent` leading square alongside the text placeholder bar, and `classes` (`Str`) merged onto the outer `flex h-8 items-center gap-2 rounded-md px-2` container.

```cpp
template<typename... C> LibraryNode<detail::SidebarMenuSkeleton> SidebarMenuSkeleton(const SidebarMenuSkeletonProps& p, C&&... children);
```

Non-interactive placeholder row (`aria-hidden="true"`, `data-slot="sidebar-menu-skeleton"`) representing a loading navigation entry. Renders an optional `size-4` icon box (`p.show_icon = true`) and an `h-4 w-2/3 rounded-md bg-sidebar-accent` bar inside an `h-8` flex row. Give the enclosing container an explicit width (such as `Sidebar`'s `w-64`) so `w-2/3` resolves to a visible bar.

Example (`type_SidebarMenuSkeletonProps.inc`):

```cpp
#include "ui/components/sidebar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("flex w-60 flex-col gap-1 rounded-md border border-sidebar-border bg-sidebar p-2",
      SidebarMenuSkeleton({.show_icon = true}),
      SidebarMenuSkeleton({}));
}
```

Mounts two `SidebarMenuSkeleton` placeholders inside a bordered `w-60` sidebar surface, comparing `.show_icon = true` (leading square plus `w-2/3` bar) on the first row against the default bar-only layout on the second.

```cpp
struct SidebarHandle {
  bool open = false;
  bool open_mobile = false;
  bool mobile = false;
  void toggle() const;
  void set_open(bool open) const;
  void set_open_mobile(bool open) const;
};
```

Value returned by `use_sidebar()` exposing the enclosing `SidebarProvider`'s state and imperative controls for custom triggers, status indicators, and programmatic drawer dismissal.

- `open` (`bool`, default `false`): current desktop expanded preference (preserved even while `mobile == true`).
- `open_mobile` (`bool`, default `false`): whether the narrow-viewport modal sheet is currently open.
- `mobile` (`bool`, default `false`): `true` when the viewport is narrower than `768px` and the registered `Sidebar` has `collapsible != SidebarCollapsible::None`.
- `toggle()` (`void toggle() const`): matches `Ctrl+B` by toggling `open_mobile` while `mobile` is `true` and the desktop preference otherwise; does nothing when `collapsible == None`.
- `set_open(bool open)` (`void set_open(bool) const`): updates the desktop preference (or invokes `on_open_change` when controlled) if the value differs from the current desktop state.
- `set_open_mobile(bool open)` (`void set_open_mobile(bool) const`): sets the transient mobile sheet open state directly.

```cpp
inline SidebarHandle use_sidebar();
```

Hook returning a `SidebarHandle` snapshot for the nearest enclosing `SidebarProvider`. Triggers `IW_PANIC` in debug builds if called outside a `SidebarProvider`, and subscribes the calling component to changes in desktop `open`, `open_mobile`, `mobile`, and registration state so custom controls re-render whenever any sidebar preference changes.

Example (`toggle.inc`):

```cpp
#include "ui/components/sidebar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* toggle_panel() {
  SidebarHandle panel = use_sidebar();
  return el(Tag::Button,
      "inline-flex h-8 w-fit items-center rounded-md border border-border bg-background px-3 text-sm font-medium",
      panel.open ? Str("Collapse sidebar") : Str("Expand sidebar"))
      ->attr("type", "button")->on_click([panel] { panel.toggle(); });
}
Node* example() {
  return div("flex h-36 w-[460px] overflow-hidden rounded-lg border border-border",
      SidebarProvider({},
          Sidebar({.label = "Navigation"},
              SidebarContent({},
                  SidebarGroup({},
                      SidebarMenu({},
                          SidebarMenuItem({}, SidebarMenuButton({.active = true}, "Overview")),
                          SidebarMenuItem({}, SidebarMenuButton({}, "Settings")))))),
          SidebarInset({.classes = "justify-start p-4"}, component(toggle_panel))));
}
```

Defines a `toggle_panel` component calling `use_sidebar()` to read `panel.open` for its button label (`"Collapse sidebar"` or `"Expand sidebar"`) and call `panel.toggle()` on click inside a `SidebarProvider` layout.

```cpp
struct SidebarActionProps {
  Str label;
  bool show_on_hover = false;
  Fn<void()> on_click;
  Str classes;
};
```

Configuration shared by `SidebarGroupAction` and `SidebarMenuAction`.

- `label` (`Str`): applied as `aria-label` when non-empty; provide a descriptive label for icon-only actions.
- `show_on_hover` (`bool`, default `false`): honored by `SidebarMenuAction` only (ignored by `SidebarGroupAction`); when `true`, applies `md:opacity-0` so the action stays hidden at rest on viewports `768px` and wider until its `SidebarMenuItem` is hovered, has `focus-within`, or the action itself has `data-state="open"`.
- `on_click` (`Fn<void()>`): optional click handler attached to the rendered `<button type="button">`.
- `classes` (`Str`): extra utility classes merged onto the action button.

```cpp
template<typename... C> Node* SidebarGroupAction(const SidebarActionProps& p, C&&... children);
```

Plain builder returning `<button type="button" data-slot="sidebar-group-action">` positioned at `top-3.5 end-3` inside a `SidebarGroup` header. Uses a `w-5 aspect-square` icon-button layout (`kSidebarAction`), hides when the sidebar collapses to icons (`group-data-[collapsible=icon]/sidebar:hidden`), and ignores `SidebarActionProps::show_on_hover`. Although `kSidebarAction` attaches `after:absolute after:-inset-2 md:after:hidden`, layout and paint do not currently generate `::after` boxes (`ui/cascade.h`), so the hit target matches the `w-5` button box.

```cpp
template<typename... C> Node* SidebarMenuAction(const SidebarActionProps& p, C&&... children);
```

Plain builder returning `<button type="button" data-slot="sidebar-menu-action">` positioned at the trailing end of a `SidebarMenuItem` (`end-1`), vertically aligned to its sibling `SidebarMenuButton` size (`top-1` for `Sm`, `top-1.5` for `Default`, `top-2.5` for `Lg`). Hides in icon-collapsed mode, and when `p.show_on_hover` is `true`, stays hidden at rest on `768px+` viewports until hover, focus within the item, or `data-state="open"`. As with `SidebarGroupAction`, `kSidebarAction`'s `after:` hit-area classes do not generate a separate pseudo-element box in layout/paint.

```cpp
inline Node* SidebarInput(const InputProps& p);
```

Plain builder wrapping `Input(q)` with `kSidebarInput` (`h-8 w-full bg-background shadow-none`) merged before `p.classes` and tagging the returned element with `data-slot="sidebar-input"`. Use inside `SidebarHeader` or `SidebarContent` to place a compact search or filter box aligned with sidebar spacing.

```cpp
inline Node* SidebarSeparator(const SidebarPartProps& p = {});
```

Plain builder taking `SidebarPartProps` (default `{}`) and returning a horizontal `Separator({.classes = ...})` styled with `kSidebarSeparator` (`mx-2 w-auto bg-sidebar-border`) plus `p.classes` and tagged with `data-slot="sidebar-separator"`. Separates headers, search inputs, or navigation groups inside `Sidebar`.

```cpp
enum class SidebarMenuSubButtonSize : u8 {
  Sm, Md
};
```

`u8` enum selecting the typography scale of `SidebarMenuSubButton`: `Sm` (`text-xs`, `data-size="sm"`) or `Md` (`text-sm`, `data-size="md"`, the default). Both sizes share the `h-7` sub-item row height and hide when collapsed to icons.

```cpp
struct SidebarMenuSubButtonProps {
  SidebarMenuSubButtonSize size = SidebarMenuSubButtonSize::Md;
  bool active = false;
  bool disabled = false;
  Str label;
  Str href;
  Fn<void()> on_click;
  Str classes;
};
```

Configuration passed to `SidebarMenuSubButton`. Mirrors the link, activation, and state fields of `SidebarMenuButtonProps` without `variant`, using `SidebarMenuSubButtonSize` for compact submenu rows.

- `size` (`SidebarMenuSubButtonSize`, default `SidebarMenuSubButtonSize::Md`): selects `text-xs` (`Sm`) or `text-sm` (`Md`).
- `active` (`bool`, default `false`): sets `data-active="true"` (`bg-sidebar-accent`), plus `aria-current="page"` when `href` is non-empty.
- `disabled` (`bool`, default `false`): disables activation and dims via `disabled:opacity-50` / `aria-disabled:opacity-50`; on the `href` branch, omits `href` and adds `role="link"` and `aria-disabled="true"`.
- `label` (`Str`): optional `aria-label`.
- `href` (`Str`): renders `<a data-slot="sidebar-menu-sub-button">` with router navigation when non-empty, or `<button type="button">` when empty.
- `on_click` (`Fn<void()>`): activation callback (skipped when `disabled = true`; overrides router navigation when `href` is set).
- `classes` (`Str`): extra utility classes merged onto the anchor or button.

```cpp
template<typename... C> Node* SidebarMenuSubButton(const SidebarMenuSubButtonProps& p, C&&... children);
```

Nested navigation row builder inside `SidebarMenuSubItem`. Shares the `<a>` (with `href`) versus `<button type="button">` (without `href`) implementation of `SidebarMenuButton`, applying `h-7`, `-translate-x-px`, `disabled:pointer-events-none`, `aria-disabled:pointer-events-none`, truncation on `[&>span:last-child]`, and automatic hiding in icon-collapsed mode (`group-data-[collapsible=icon]/sidebar:hidden`).

Example (`reading.inc`):

```cpp
#include "ui/components/sidebar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("flex h-56 w-[440px] overflow-hidden rounded-lg border border-border",
      SidebarProvider({},
          Sidebar({.label = "Reading"},
              SidebarHeader({}, SidebarInput({.placeholder = "Filter titles"})),
              SidebarSeparator(),
              SidebarContent({},
                  SidebarGroup({},
                      SidebarGroupLabel({}, "Catalog"),
                      SidebarGroupAction({.label = "Add shelf"}, "+"),
                      SidebarMenu({},
                          SidebarMenuItem({},
                              SidebarMenuButton({.active = true}, "Shelves"),
                              SidebarMenuAction({.label = "Edit shelf", .show_on_hover = true}, "Edit"),
                              SidebarMenuSub({},
                                  SidebarMenuSubItem({},
                                      SidebarMenuSubButton({.size = SidebarMenuSubButtonSize::Sm, .href = "#west"}, "West")),
                                  SidebarMenuSubItem({},
                                      SidebarMenuSubButton({.size = SidebarMenuSubButtonSize::Sm, .href = "#east"}, "East")))))))),
          SidebarInset({.classes = "p-4"}, txt("text-sm text-muted-foreground", "West wing shelf"))));
}
```

Demonstrates `SidebarInput`, `SidebarSeparator`, `SidebarGroupAction` (`+`), `SidebarMenuAction` (`show_on_hover = true`, so `"Edit"` stays hidden at rest on desktop until hovered or focused), and `SidebarMenuSubButton` (`Sm` links `"West"` and `"East"`) inside one `SidebarProvider` layout.
