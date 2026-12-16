Horizontal site navigation landmark (`<nav aria-label="...">`) supporting dropdown content panels, top-level links, an optional shared morphing viewport, and an active-trigger pointer indicator. Only one item can be open at a time.

Hovering a trigger opens its item after `delay_ms` (or immediately while another item is already open or within `skip_delay_ms` after closing); leaving the trigger and content closes after 150 ms unless the pointer moves back onto a trigger or panel. Clicking, Enter, or Space toggles the item, and a click that closes an item suppresses hover-reopen until the pointer leaves the trigger. Arrow keys, Home, and End move focus across triggers and top-level links (without wrapping); ArrowDown on an open trigger focuses the first tabbable link inside its content, where arrow keys, Home, and End move between links; Escape closes the menu and restores focus to the trigger if focus was inside its panel. Selecting a link inside content closes the menu unless `on_select` calls `e.prevent_default()`. All `NavigationMenu*` functions wrap `component(...)` internally, so call them directly without `component`. The examples below use `div`, `Str`, `String`, `Route` (`ui/router.h`), `Event::prevent_default`, and `f64`.

## NavigationMenuViewportAlign

Horizontal alignment of the shared viewport when `NavigationMenuProps::viewport` is `true`:

- `NavigationMenuViewportAlign::Start`: aligns the shared viewport with the start edge of the navigation list (default).
- `NavigationMenuViewportAlign::Trigger`: centers the shared viewport beneath the open trigger while clamping it inside the list's horizontal bounds.

## NavigationMenuProps

Root configuration for `NavigationMenu`:

- `value`: `overlay::Controlled<Str>` (unset by default); assign an item's
  value (or `""` to close all items) to control open state from parent state,
  or leave unset for uncontrolled state.
- `default_value`: item value opened initially when `value` is unset.
- `on_value_change`: called with the newly opened item's `Str` value or an empty `Str` on close. The view is borrowed for the duration of the call; copy it into a `String` (`String(v)`) to retain it.
- `delay_ms`: hover delay in milliseconds before opening from a closed state (`200` by default).
- `skip_delay_ms`: window in milliseconds after closing during which hovering another trigger opens immediately (`300` by default).
- `viewport`: when `true` (default), `NavigationMenuList` renders one shared popover viewport below the list that morphs its size and position over 300 ms when switching items (`--ui-navigation-menu-viewport-{width,height,left}`); when `false`, each `NavigationMenuContent` renders directly beneath its own `NavigationMenuItem`.
- `viewport_align`: `NavigationMenuViewportAlign` controlling shared viewport placement (`NavigationMenuViewportAlign::Start` by default).
- `label`: accessible landmark name applied as `aria-label` on `<nav>` (`"Main"` by default).
- `classes`: utility classes merged after `kNavigationMenu`.

## NavigationMenuPartProps

Props shared by `NavigationMenuList` and `NavigationMenuContent`. Its single
`classes` field (default empty) appends utility classes after the part's
built-in list or dropdown panel classes so yours win on conflict. Pass `{}` for
defaults or `{.classes = "..."}` to override layout or spacing.

## NavigationMenuItemProps

Configuration for `NavigationMenuItem`:

- `value`: string identifier matching `NavigationMenuProps::value`, `default_value`, and `on_value_change`. When left empty, `NavigationMenuItem` assigns a generated value scoped to the enclosing menu.
- `classes`: utility classes merged after `"relative static"` (`static`) when `viewport` is `true` (default), or after `kNavigationMenuItem` (`relative`) when `viewport` is `false`.

## NavigationMenuTriggerProps

Configuration for `NavigationMenuTrigger`:

- `disabled`: disables the trigger button (`disabled` attribute, `pointer-events-none opacity-50`) and skips hover, click, and keyboard opening while keeping the trigger in layout (`false` by default).
- `classes`: utility classes merged after `kNavigationMenuTriggerStyle`.

## NavigationMenuLinkProps

Props for `NavigationMenuLink`:

- `to`: router target path (absolute or relative, forwarded to `use_link` in `ui/router.h`). When set alongside a router, `NavigationMenuLink` automatically sets `data-active="true"` and `aria-current="page"` while matched.
- `route`: optional `const Route*` target for a parameterless route (`nullptr` by default).
- `end`: when `true`, a router link is active only on an exact path match (`false` by default).
- `href`: plain link destination used when no router target is given (`"#"` when empty).
- `active`: marks a plain link as the current page (`data-active="true"`, `aria-current="page"`; `false` by default).
- `on_select`: `Fn<void(Event&)>` invoked on click or Enter; call `e.prevent_default()` to keep the open menu panel from closing on selection.
- `classes`: utility classes merged after `kNavigationMenuLink` (pass `kNavigationMenuTriggerStyle` for top-level navigation links).

## NavigationMenuIndicatorProps

Configuration for `NavigationMenuIndicator`:

- `classes`: utility classes merged after `kNavigationMenuIndicatorPlaced`, which positions the rotated diamond pointer directly below the currently open trigger using `--ui-navigation-menu-indicator-offset` and `--ui-navigation-menu-indicator-size` and animates visibility on open and close.

## kNavigationMenuTriggerStyle

Shared trigger button class string (`inline-flex h-9 w-max items-center justify-center rounded-md bg-background px-4 py-2 text-sm font-medium ...`) used by `NavigationMenuTrigger`. Pass it to `NavigationMenuLinkProps::classes` so top-level links match the height, padding, hover/focus surfaces, and typography of dropdown triggers.

## NavigationMenu

Root component emitting `<nav aria-label="..." data-slot="navigation-menu" data-viewport="true|false">` with the `group/navigation-menu` container scope. Manages controlled or uncontrolled open state, hover and close timers, item-switch slide direction (`data-motion`), resize remeasurement, and CSS geometry variables for the viewport and indicator.

## NavigationMenuList

List wrapper emitting `<ul data-slot="navigation-menu-list">` styled with `kNavigationMenuList`. When `NavigationMenuProps::viewport` is `true`, also renders the shared popover viewport below the list (`data-slot="navigation-menu-viewport"`) that morphs size and position across item switches.

## NavigationMenuItem

List item emitting `<li data-slot="navigation-menu-item">`, styled with `"relative static"` (`static`) when `viewport` is `true` (default, so content anchors against the list) and `kNavigationMenuItem` (`relative`) when `viewport` is `false`. Provides the per-item context that links one `NavigationMenuTrigger` and one `NavigationMenuContent` (with a generated ID when `value` is empty), or wraps a standalone top-level `NavigationMenuLink`.

## NavigationMenuTrigger

Trigger button inside `NavigationMenuItem` (`<button type="button" data-slot="navigation-menu-trigger">`, `aria-expanded`, `aria-controls`, `data-state="open"|"closed"`). Appends a trailing `ChevronDown` icon that rotates 180 degrees while open and supports hover-delay opening, click/Enter/Space toggling, and ArrowDown entry into the open panel.

## NavigationMenuContent

Dropdown panel inside `NavigationMenuItem` (`data-slot="navigation-menu-content"`, `data-state`, `data-motion`). Stays in the item right after its trigger so Tab order flows naturally without focus proxies, clips inside a frame mirroring the shared viewport when `viewport` is `true`, slides horizontally (`from-start`/`from-end`/`to-start`/`to-end`, RTL-mirrored) on item switches, and stays mounted inertly while animating out. Because its built-in classes apply `md:w-auto`, size desktop panels on an inner wrapper container (or with `md:w-*`).

## NavigationMenuLink

Anchor element (`<a data-slot="navigation-menu-link">`) supporting both router navigation (`to` / `route` / `end`) and plain links (`href` / `active`). Sets `data-active="true"` and `aria-current="page"` when active, supports arrow/Home/End navigation inside panels or across top-level links, and closes the enclosing panel on selection unless `on_select` calls `e.prevent_default()`.

## NavigationMenuIndicator

Visual pointer placed inside `NavigationMenuList` (`<div aria-hidden="true" data-slot="navigation-menu-indicator" data-state="visible|hidden">`). Measures the open trigger's offset and width and renders a small rotated diamond caret (`kNavigationMenuIndicatorArrow`) centered beneath it while any dropdown item is open.

## collection.inc alt="Horizontal navigation bar with open Catalog dropdown highlighted, Guides trigger, and Changelog link, with a caret indicator and shared viewport below showing active Fiction and Essays cards with descriptions" screen size=800x260

Renders a `NavigationMenu` with `default_value = "catalog"`, `viewport_align = NavigationMenuViewportAlign::Trigger`, two dropdown items (`Catalog` and `Guides`), a top-level `Changelog` link styled with `kNavigationMenuTriggerStyle`, and `NavigationMenuIndicator` pointing to the open trigger.

## top_link.inc alt="Horizontal Documentation navigation bar with four top-level links styled as trigger buttons: highlighted active Overview, Components, Themes, and Changelog" width=460

Builds a flat top-level `NavigationMenu` bar by passing `kNavigationMenuTriggerStyle` to `NavigationMenuLinkProps::classes` on each `NavigationMenuItem`. Setting `active = true` on `Overview` applies `data-active="true"` and `aria-current="page"` so the current section stands out.
