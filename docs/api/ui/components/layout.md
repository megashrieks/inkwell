# `ui/components/layout.h`

Dividers and scrollable containers: `Separator` draws a horizontal section rule
or a vertical inline hairline, and `ScrollArea` wraps children in a keyboard-focusable
overlay-scrollbar viewport sized by the outer container.

Both builders are plain functions that return their `Node*` directly (no `component`
needed). `Separator` takes a `SeparatorProps` struct (defaulting to `{}`);
`ScrollArea` takes a `ScrollAreaProps` struct for root sizing/surface classes
and any number of child nodes. Put padding or layout classes on a wrapper
inside `ScrollArea`'s children rather than on the root, because the root wraps
a single full-size viewport child. The examples below compose both builders
with `div`, `txt` and `repeat`.

```cpp
struct SeparatorProps {
  Orientation orientation = Orientation::Horizontal;  // Unset: horizontal
  bool decorative = true;  // no role (role none); false: role separator, aria-orientation when vertical
  Str classes;
};
```

Configuration for `Separator`:

- `orientation` (`Orientation`, default `Orientation::Horizontal`): line
  direction from `ui/components/common.h` (`Unset` and `Horizontal` draw a
  full-width horizontal rule; `Vertical` draws a full-height vertical rule).
- `decorative` (`bool`, default `true`): when `true`, sets `role="none"` so
  assistive technologies skip visual hairlines; when `false`, sets
  `role="separator"` (plus `aria-orientation="vertical"` when vertical).
- `classes` (`Str`, default empty): extra utility classes merged last over the
  default rule classes (`"my-2.5"` or `"h-px bg-border"`).

```cpp
inline Node* Separator(const SeparatorProps& p = {});
```

Builds a divider `<div data-slot="separator">` with `data-orientation` set to
`"horizontal"` (`Orientation::Horizontal` or `Orientation::Unset`, default) or
`"vertical"` (`Orientation::Vertical`). Horizontal rules default to
`kSectionRule` (`h-0.5 w-full shrink-0 bg-muted-foreground/60`, 2 px tall
across the container); vertical rules default to `kInlineRule` (`h-full w-px
shrink-0 bg-muted-foreground/60`, a 1 px hairline that fills a sized flex row
such as `h-5`). Any `p.classes` merge last over that default via
`detail::merge`.

When `p.decorative` is `true` (default), `Separator` sets `role="none"` so
screen readers skip visual hairlines. Pass `{.decorative = false}` for a
semantic section break: it sets `role="separator"`, and adds
`aria-orientation="vertical"` when `p.orientation == Orientation::Vertical`.

Example (`Separator.inc`):

```cpp
#include "ui/components/layout.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return div(
      "w-64 rounded-md border bg-card p-3 text-sm",
      div("font-medium", "Workspace guide"),
      div("mt-0.5 text-xs text-muted-foreground", "Layout helpers for sections and inline rows."),
      Separator({.decorative = false, .classes = "my-2.5"}),
      div("flex h-5 items-center gap-3 text-xs text-muted-foreground",
             txt("", "Docs"),
             Separator({.orientation = Orientation::Vertical}),
             txt("", "Reference"),
             Separator({.orientation = Orientation::Vertical}),
             txt("", "Changelog")));
}
```

Shows both orientations inside a `bg-card` panel: a semantic horizontal section
rule (`{.decorative = false, .classes = "my-2.5"}`) separates the header from
a 20 px (`h-5`) flex row whose three `txt` labels are divided by
decorative vertical hairlines (`{.orientation = Orientation::Vertical}`).

```cpp
inline Str scroll_area_viewport_classes();
```

Returns the compile-time-joined class string used on `ScrollArea`'s inner
viewport element (`class_literals::join` of `kScrollAreaViewport` and
`kScrollAreaRails`). Use it only when building a custom scroll container that
should share `ScrollArea`'s focus ring and overlay scrollbar styling without
the outer wrapper.

The viewport part sets `size-full rounded-[inherit] transition-[color,box-shadow]
outline-none focus-visible:ring-[3px] focus-visible:ring-ring/50
focus-visible:outline-1`. The rail part enables both axes (`overflow-auto`) with
hover-revealed overlay scrollbars (`scrollbar-overlay scrollbar-show-hover`), a
10 px track (`scrollbar-size-2.5`, transparent background), 1 px padding around
the pill thumb (`scrollbar-p-px scrollbar-thumb-border
scrollbar-thumb-rounded-full`) and an extra 1 px transparent inset on the
content-facing edge (`scrollbar-pl-[2px]`, rotated automatically for horizontal
rails).

Example (`scroll_area_viewport_classes.inc`):

```cpp
#include "ui/components/layout.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return scroll_area_viewport_classes();
}
```

Calls `scroll_area_viewport_classes()` directly to obtain the combined viewport
and overlay-rail utility string as a `Str` with zero runtime allocation, ready
to pass to `detail::merge` or a custom `div` viewport element.

```cpp
struct ScrollAreaProps {
  Str classes;  // the root's: its size, border and radius
};
```

Configuration for `ScrollArea`. Its single `classes` field (default empty)
sets the outer `<div data-slot="scroll-area">` sizing, border, and corner
radius (such as `"h-44 w-56 rounded-md border"`), merged after `relative`. Put
inner padding on a wrapper inside the children rather than on `classes` so the
overlay scrollbar stays flush against the border.

```cpp
template<typename... C> Node* ScrollArea(const ScrollAreaProps& p, C&&... children);
```

Builds an outer `<div data-slot="scroll-area">` (merging `p.classes` over
`kScrollArea`, `"relative"`) around a single `<div data-slot="scroll-area-viewport">`
with `tabindex="0"` and `scroll_area_viewport_classes()`, placing `children...`
inside that viewport.

Give `ScrollAreaProps::classes` an explicit size such as `"h-44 w-56 rounded-md
border"`: the inner viewport fills it (`size-full`), inherits its corner radius
(`rounded-[inherit]`), owns scrolling on both axes without extra rail nodes or
handlers, and shows its focus ring when reached by keyboard navigation.

Example (`ScrollArea.inc`):

```cpp
#include "ui/components/layout.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  static constexpr Str kTags[] = {
      "v1.18.0", "v1.17.2", "v1.17.1", "v1.17.0",
      "v1.16.4", "v1.16.3", "v1.16.2", "v1.16.1",
  };
  return ScrollArea({.classes = "h-44 w-56 rounded-md border bg-card"},
      div("p-3",
             div("mb-2 text-xs font-medium text-muted-foreground", "Release tags"),
             repeat(IW_COUNT(kTags), [&](u32 i) {
               Str tag = kTags[i];
               return div("flex flex-col",
                             div("py-1.5 text-sm", tag),
                             i + 1 < IW_COUNT(kTags) ? Separator({.classes = "h-px bg-border"}) : nullptr)
                   ->key(tag);
             })));
}
```

A 176 px by 224 px (`h-44 w-56`) bordered `ScrollArea` listing eight release
tags built with `repeat` (using `IW_COUNT` and `->key(tag)`) and separated by
1 px `Separator` rules (`{.classes = "h-px bg-border"}`). Padding (`p-3`) lives
on the inner `div` so the overlay scrollbar stays flush against the card's
border; hovering the viewport reveals the rounded scrollbar thumb along the
right edge.
