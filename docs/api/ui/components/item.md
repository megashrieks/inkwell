# `ui/components/item.h`

Index rows and structured list items composed from `ItemGroup`, `Item` (or
`ItemAs`), `ItemMedia`, `ItemContent`, `ItemTitle`, `ItemDescription`,
`ItemActions`, `ItemHeader`, `ItemFooter`, and `ItemSeparator`. Outlined rows
carry a 2 px primary-colored leading rule; compact `ItemSize::Sm` rows tighten
padding and spacing without shrinking media badges or action buttons.

Every builder takes a props struct (`ItemProps`, `ItemMediaProps`, or
`ItemPartProps`), and its children, returning a mutable `Node*` and marking
its `data-slot` so sibling and parent selectors work automatically: `ItemGroup`
gives direct `Item` divs `role="listitem"`, wraps non-div children (such as
anchor rows from `ItemAs`) in a `<div class="contents" role="listitem">`, and
leaves `ItemSeparator` unwrapped. Examples below combine `Item` parts with
`Button` (`ButtonVariant`, `ButtonSize`), `Badge` (`BadgeVariant`), `Avatar`
(`AvatarFallback`), `icon`, `el`, `div`, `txt`, `repeat`, and
`fragment`.

```cpp
enum class ItemVariant : u8 {
  Default, Outline, Muted, Count
};
```

Visual treatment for an `Item` or `ItemAs` row (written to `data-variant`):

- `Default` (`"default"`): unbordered row with a transparent 2 px leading
  rule (`border-s-2 border-transparent`).
- `Outline` (`"outline"`): 1 px `border-border` frame accented by a 2 px
  primary leading rule (`border-s-2 border-s-primary`).
- `Muted` (`"muted"`): subdued `bg-muted text-muted-foreground` fill with a
  transparent 2 px leading rule.
- `Count`: sentinel enumerator (`3`) sizing internal class tables; not a
  valid variant.

```cpp
enum class ItemSize : u8 {
  Default, Sm, Count
};
```

Padding and spacing density for an item row (written to `data-size`):

- `Default` (`"default"`): 12 px gap (`gap-3`), 16 px horizontal padding
  (`px-4`), and 12 px vertical padding (`py-3`).
- `Sm` (`"sm"`): compact 8 px gap (`gap-2`), 12 px horizontal padding
  (`px-3`), and 6 px vertical padding (`py-1.5`), keeping media and action
  targets full size.
- `Count`: sentinel enumerator (`2`) sizing internal class tables; not a
  valid size.

Example (`type_ItemVariant.inc`):

```cpp
#include "ui/components/item.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return item_classes(ItemVariant::Outline, ItemSize::Sm);
}
```

Calls `item_classes(ItemVariant::Outline, ItemSize::Sm)` at compile time or
runtime to fetch the merged utility string for a compact outlined item row
without constructing a node. Useful when attaching item styling to a custom
element or inspecting the resolved class string.

```cpp
enum class ItemMediaVariant : u8 {
  Default, Icon, Image, Count
};
```

Container style for `ItemMedia` (written to `data-variant`):

- `Default` (`"default"`): unboxed leading slot (`text-inherit`) for bare
  icons or an `Avatar` that brings its own shape.
- `Icon` (`"icon"`): 36x36 px circular secondary badge (`size-9 rounded-full
  bg-secondary text-secondary-foreground`) sizing child SVGs to 16 px.
- `Image` (`"image"`): 44x44 px rounded thumbnail container (`size-11
  overflow-hidden rounded-[6px]`) that fits child `<img>` elements with
  `size-full object-cover`.
- `Count`: sentinel enumerator (`3`) sizing internal class tables; not a
  valid media variant.

Example (`type_ItemMediaVariant.inc`):

```cpp
#include "ui/components/item.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return item_media_classes(ItemMediaVariant::Icon);
}
```

Calls `item_media_classes(ItemMediaVariant::Icon)` to retrieve the merged
utility string for the circular 36 px icon badge style, useful when building
a custom element that matches `ItemMedia` without creating a separate media
wrapper node.

```cpp
inline constexpr Str item_classes(ItemVariant variant, ItemSize size);
```

Returns the `constexpr Str` combining `kItemBase` (6 px corners, `flex-wrap`,
focus-visible ring, and `[a]:hover:bg-accent` hover highlight for anchor
rows), `kItemVariants[variant]`, and `kItemSizes[size]`. Both indices must be
valid enumerators strictly less than `Count`.

Example: `type_ItemVariant.inc`, above.

```cpp
inline constexpr Str item_media_classes(ItemMediaVariant variant);
```

Returns the `constexpr Str` combining `kItemMediaBase` (`flex shrink-0
items-center justify-center gap-1.5`, with `pointer-events-none` on nested
SVG icons) and `kItemMediaVariants[variant]`. Pass `Default`, `Icon`, or
`Image` (strictly less than `ItemMediaVariant::Count`).

Example: `type_ItemMediaVariant.inc`, above.

```cpp
struct ItemPartProps {
  Str classes;
};
```

Props shared by `ItemGroup`, `ItemSeparator`, `ItemContent`, `ItemTitle`,
`ItemDescription`, `ItemActions`, `ItemHeader`, and `ItemFooter`. Its single
`classes` field (default empty) appends utility classes after each part's
built-in styles so yours win on conflict. Pass `{}` for defaults or
`{.classes = "..."}` to customize alignment, grids, or borders.

```cpp
template<typename... C> Node* ItemGroup(const ItemPartProps& p, C&&... children);
```

Vertical list container (`<div role="list" data-slot="item-group">`, named
`group/item-group`, `flex flex-col gap-1`). Walks its children (recursing
into `fragment` results from `repeat`): `Item` divs get
`role="listitem"` directly, `ItemSeparator` children stay unwrapped, and any
other element (including `ItemAs` with `Tag::A`) is wrapped in a `contents`
`role="listitem"` div (preserving its reconciliation key) so semantic roles
stay intact.

Example (`ItemGroup.inc`):

```cpp
#include "ui/components/button.h"
#include "ui/components/item.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  struct Person {
    Str name, email;
  };
  static constexpr Person kPeople[] = {
      {"Nora Kim", "nora@example.com"},
      {"Devon Park", "devon@example.com"},
      {"Tessa Reid", "tessa@example.com"},
  };
  return ItemGroup({},
      repeat(3, [&](u32 i) {
        return fragment(
            Item({},
                 ItemMedia({.variant = ItemMediaVariant::Icon}, icon("", icons::User)),
                 ItemContent({}, ItemTitle({}, kPeople[i].name),
                             ItemDescription({}, kPeople[i].email)),
                 ItemActions({},
                             Button({.variant = ButtonVariant::Ghost, .size = ButtonSize::IconSm},
                                    icon("", icons::Plus))
                                 ->aria("label", "Invite"))),
            i + 1 < 3 ? ItemSeparator() : nullptr);
      }));
}
```

Builds a three-row directory inside `ItemGroup` using `repeat` and
`fragment`: each entry combines `Item`, circular `ItemMediaVariant::Icon`
(`icons::User`), `ItemContent`, and a ghost `Button` (`icons::Plus`) inside
`ItemActions`, separated by `ItemSeparator` between adjacent entries.

```cpp
inline Node* ItemSeparator(const ItemPartProps& p = {});
```

Horizontal hairline divider (`data-slot="item-separator"`) delegating to
`Separator({.classes = ...})` (`ui/components/layout.h`, decorative
`role="none"` by default) with `my-0 opacity-75`. `ItemGroup` recognizes its
`data-slot` value and leaves it unwrapped outside `role="listitem"`.

Example (`ItemSeparator.inc`):

```cpp
#include "ui/components/item.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return ItemGroup({},
      Item({.size = ItemSize::Sm},
             ItemMedia({}, icon("size-4 text-muted-foreground", icons::FileText)),
             ItemContent({}, ItemTitle({}, "All notes")),
             ItemActions({.classes = "text-xs text-muted-foreground"}, "128")),
      ItemSeparator(),
      Item({.size = ItemSize::Sm},
             ItemMedia({}, icon("size-4 text-muted-foreground", icons::Star)),
             ItemContent({}, ItemTitle({}, "Starred")),
             ItemActions({.classes = "text-xs text-muted-foreground"}, "14")),
      ItemSeparator(),
      Item({.size = ItemSize::Sm},
             ItemMedia({}, icon("size-4 text-muted-foreground", icons::Archive)),
             ItemContent({}, ItemTitle({}, "Archive")),
             ItemActions({.classes = "text-xs text-muted-foreground"}, "42")));
}
```

Places `ItemSeparator` between three compact `ItemSize::Sm` rows (`All notes`,
`Starred`, `Archive`) inside an `ItemGroup`, separating rows with horizontal
hairlines while keeping right-aligned counts aligned and dividers outside
listitem semantics.

```cpp
struct ItemProps {
  ItemVariant variant = ItemVariant::Default;
  ItemSize size = ItemSize::Default;
  Str classes;
};
```

Configuration for `Item` and `ItemAs`:

- `variant` (`ItemVariant`, default `ItemVariant::Default`): selects unbordered
  `Default`, primary-ruled `Outline`, or subdued `Muted` surface styling.
- `size` (`ItemSize`, default `ItemSize::Default`): selects standard padding
  (`px-4 py-3`, 12 px gap) or compact `ItemSize::Sm` (`px-3 py-1.5`, 8 px gap).
- `classes` (`Str`, default empty): extra utility classes merged last after
  `item_classes(variant, size)`.

Example (`Item.inc`):

```cpp
#include "ui/components/button.h"
#include "ui/components/item.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return ItemGroup({.classes = "gap-2"},
      Item({},
           ItemContent({}, ItemTitle({}, "Default variant"),
                       ItemDescription({}, "Unbordered row with a transparent leading rule.")),
           ItemActions({}, Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm}, "Open"))),
      Item({.variant = ItemVariant::Outline},
           ItemContent({}, ItemTitle({}, "Outline variant"),
                       ItemDescription({}, "Bordered row accented with a 2 px primary leading rule.")),
           ItemActions({}, Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm}, "Open"))),
      Item({.variant = ItemVariant::Muted},
           ItemContent({}, ItemTitle({}, "Muted variant"),
                       ItemDescription({}, "Subdued fill for secondary or archived entries.")),
           ItemActions({}, Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm}, "Open"))));
}
```

Compares all three `ItemVariant` values (`Default`, `Outline`, `Muted`) at
`ItemSize::Default` inside an `ItemGroup`, contrasting the unbordered default
surface, the primary-ruled outline border, and the muted surface fill with a
trailing `"Open"` button on every row.

```cpp
template<typename... C> Node* ItemAs(Tag tag, const ItemProps& p, C&&... children);
```

Renders an item row with an explicit element `Tag` (such as `Tag::A` or
`Tag::Button`), taking `tag`, `ItemProps`, and children. It applies
`item_classes(p.variant, p.size)` plus `data-slot="item"`, `data-variant`,
and `data-size`. When `tag` is `Tag::A`, `kItemBase`'s
`[a]:hover:bg-accent [a]:hover:text-accent-foreground` classes highlight the
whole row on pointer hover; inside `ItemGroup`, non-`Div` items are wrapped
in a `contents` `role="listitem"` container automatically.

Example (`ItemAs.inc`):

```cpp
#include "ui/components/item.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return ItemGroup({.classes = "gap-2"},
      ItemAs(Tag::A, {.variant = ItemVariant::Outline, .size = ItemSize::Sm},
             ItemMedia({}, icon("size-4 text-primary", icons::BadgeCheck)),
             ItemContent({}, ItemTitle({}, "Release notes v2.4")),
             ItemActions({}, icon("size-4 text-muted-foreground", icons::ChevronRight)))
          ->attr("id", "item-link")
          ->attr("href", "#release-notes"),
      ItemAs(Tag::A, {.variant = ItemVariant::Outline, .size = ItemSize::Sm},
             ItemMedia({}, icon("size-4 text-muted-foreground", icons::ExternalLink)),
             ItemContent({}, ItemTitle({}, "Keyboard shortcuts")),
             ItemActions({}, icon("size-4 text-muted-foreground", icons::ChevronRight)))
          ->attr("href", "#shortcuts"));
}
```

Renders two link rows with `ItemAs(Tag::A, {...}, ...)` and
`->attr("href", ...)`: hovering the top link (`#item-link`) activates the
built-in `[a]:hover` accent background and foreground contrast while the
second link stays at rest.

```cpp
template<typename... C> Node* Item(const ItemProps& p, C&&... children);
```

Renders a `Tag::Div` item row by delegating to `ItemAs(Tag::Div, p, ...)`.
Pass `{}` for an unbordered `Default` row, or set any combination of
`ItemProps::variant` (`Default`, `Outline`, `Muted`), `ItemProps::size`
(`Default`, `Sm`), and `ItemProps::classes`.

Example: `Item.inc`, above.

```cpp
struct ItemMediaProps {
  ItemMediaVariant variant = ItemMediaVariant::Default;
  Str classes;
};
```

Configuration for `ItemMedia`:

- `variant` (`ItemMediaVariant`, default `ItemMediaVariant::Default`): selects
  unboxed `Default` (for bare icons or an `Avatar`), 36 px circular `Icon`
  badge, or 44 px rounded-square `Image` thumbnail container.
- `classes` (`Str`, default empty): extra utility classes merged last after
  `item_media_classes(variant)`.

```cpp
template<typename... C> Node* ItemMedia(const ItemMediaProps& p, C&&... children);
```

Leading media slot (`<div data-slot="item-media" data-variant="...">`,
`shrink-0`) taking `ItemMediaProps` and children. Pass `{}` for an
unboxed slot (such as an `Avatar` or bare icon) or set `.variant` to `Icon`
or `Image`. Child SVGs get `pointer-events-none` so clicks pass through to
interactive link or button rows.

Example (`ItemMedia.inc`):

```cpp
#include "ui/components/item.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return ItemGroup({.classes = "gap-2"},
      Item({.variant = ItemVariant::Outline},
           ItemMedia({}, icon("size-5 text-primary", icons::Bell)),
           ItemContent({}, ItemTitle({}, "Default media"),
                       ItemDescription({}, "Unboxed leading slot that inherits text color."))),
      Item({.variant = ItemVariant::Outline},
           ItemMedia({.variant = ItemMediaVariant::Icon}, icon("", icons::Folder)),
           ItemContent({}, ItemTitle({}, "Icon media"),
                       ItemDescription({}, "36 px circular secondary badge around a 16 px icon."))),
      Item({.variant = ItemVariant::Outline},
           ItemMedia({.variant = ItemMediaVariant::Image},
                     div("flex size-full items-center justify-center bg-secondary text-secondary-foreground",
                            icon("size-5", icons::FileText))),
           ItemContent({}, ItemTitle({}, "Image media"),
                       ItemDescription({}, "44 px rounded thumbnail container with overflow clipping."))));
}
```

Compares all three `ItemMediaVariant` styles in a vertical stack: bare `Default`
media inheriting color, the 36 px circular `Icon` badge, and the 44 px
rounded `Image` thumbnail frame (which crops `<img>` children with
`object-cover`).

```cpp
template<typename... C> Node* ItemContent(const ItemPartProps& p, C&&... children);
```

Main text column (`<div data-slot="item-content">`, `flex min-w-0 flex-1
flex-col gap-0.5`). When two `ItemContent` elements sit adjacent inside one
`Item`, `[&+[data-slot=item-content]]:flex-none` automatically shrinks the
second column to its intrinsic width so right-aligned metadata columns do not
steal space from the primary title and description.

Example (`ItemContent.inc`):

```cpp
#include "ui/components/item.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return Item({.variant = ItemVariant::Outline},
      ItemMedia({.variant = ItemMediaVariant::Icon}, icon("", icons::Archive)),
      ItemContent({}, ItemTitle({}, "Release 2.4 archive"),
                  ItemDescription({}, "Build artifacts and checksums.")),
      ItemContent({.classes = "items-end"}, ItemTitle({}, "48.2 MB"),
                  ItemDescription({}, "Jun 8")));
}
```

Places two `ItemContent` columns side by side inside one `Item`: the first
stretches (`flex-1 min-w-0`) for the archive title and summary, while the
adjacent second `ItemContent` (`"items-end"`) automatically collapses to
`flex-none` for `"48.2 MB"` and `"Jun 8"`.

```cpp
template<typename... C> Node* ItemTitle(const ItemPartProps& p, C&&... children);
```

Row heading (`<div data-slot="item-title">`, `flex w-fit items-center gap-1.5
text-sm leading-tight font-semibold`, 14 px semibold with 1.25 line height).
Because it is a flex row with a 6 px gap, inline badges or status icons can
be passed directly as additional children beside the title text.

Example (`ItemTitle.inc`):

```cpp
#include "ui/components/badge.h"
#include "ui/components/item.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return Item({.variant = ItemVariant::Outline},
      ItemMedia({.variant = ItemMediaVariant::Icon}, icon("", icons::Settings)),
      ItemContent({},
                  ItemTitle({}, "Workspace sync",
                            Badge({.variant = BadgeVariant::Secondary}, "Beta")),
                  ItemDescription({}, "Mirrors local folders across devices.")));
}
```

Passes a secondary `Badge` (`BadgeVariant::Secondary`, `"Beta"`) directly
inside `ItemTitle` next to `"Workspace sync"`, leveraging its inline flex
layout and 6 px gap above the `ItemDescription` below.

```cpp
template<typename... C> Node* ItemDescription(const ItemPartProps& p, C&&... children);
```

Secondary paragraph (`<p data-slot="item-description">`, `line-clamp-2
text-sm leading-snug text-muted-foreground`, 1.375 line height). Direct
`<a>` children are automatically underlined (`underline-offset-2`) and shift
to `text-primary-text` on hover. Because child text nodes do not inherit `line-clamp-2`
from `<p>` in the cascade, wrap multi-line copy in `txt("line-clamp-2",
...)` when you want two-line clamping.

Example (`ItemDescription.inc`):

```cpp
#include "ui/components/item.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return ItemGroup({.classes = "gap-2"},
      Item({.variant = ItemVariant::Outline},
           ItemContent({}, ItemTitle({}, "Clamped summary"),
               ItemDescription({},
                   txt("line-clamp-2",
                           "Descriptions clamp cleanly at two lines when line-clamp-2 sits on the "
                           "text leaf, keeping dense index rows aligned across long summaries.")))),
      Item({.variant = ItemVariant::Outline},
           ItemContent({}, ItemTitle({}, "Inline link"),
                       ItemDescription({},
                                       el(Tag::A, "", "Retention policy")->attr("href", "#policy"),
                                       ", updated monthly."))));
}
```

Demonstrates both `ItemDescription` patterns inside an `ItemGroup`: passing
`txt("line-clamp-2", ...)` to clamp multi-sentence copy at two lines with
an ellipsis, and styling a direct `Tag::A` child (`el`) with the built-in
underlined link treatment.

```cpp
template<typename... C> Node* ItemActions(const ItemPartProps& p, C&&... children);
```

Trailing non-shrinking action container (`<div data-slot="item-actions">`,
`flex shrink-0 items-center gap-1.5`) aligned vertically with the row's
content. Holds buttons, icon actions, counts, or navigation chevrons without
compressing when `ItemContent` wraps across lines.

Example (`ItemActions.inc`):

```cpp
#include "ui/components/button.h"
#include "ui/components/item.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return Item({.variant = ItemVariant::Outline},
      ItemContent({}, ItemTitle({}, "Export bundle"),
                  ItemDescription({}, "JSON snapshot of 142 notes.")),
      ItemActions({},
          Button({.variant = ButtonVariant::Ghost, .size = ButtonSize::IconSm},
                 icon("", icons::Download))
              ->aria("label", "Download"),
          Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm}, "Share")));
}
```

Places two trailing controls inside `ItemActions`: a ghost `IconSm` download
button (`icons::Download` with `aria-label`) beside an outline `Sm` `"Share"`
button, keeping both action targets aligned and unshrunk at the trailing edge.

```cpp
template<typename... C> Node* ItemHeader(const ItemPartProps& p, C&&... children);
```

Full-width header strip (`<div data-slot="item-header">`, `flex basis-full
items-center justify-between gap-3`). Because `Item` uses `flex-wrap`,
`basis-full` forces `ItemHeader` onto its own line spanning the entire row
above media, content, and actions, which works well for card grids.

Example (`ItemHeader.inc`):

```cpp
#include "ui/components/badge.h"
#include "ui/components/item.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return ItemGroup({.classes = "grid grid-cols-2 gap-3"},
      Item({.variant = ItemVariant::Outline},
           ItemHeader({},
                      el(Tag::Span, "text-xs font-medium text-muted-foreground", "Template"),
                      Badge({.variant = BadgeVariant::Secondary}, "Draft")),
           ItemContent({}, ItemTitle({}, "Release checklist"),
                       ItemDescription({}, "Pre-flight tasks for each cut."))),
      Item({.variant = ItemVariant::Outline},
           ItemHeader({},
                      el(Tag::Span, "text-xs font-medium text-muted-foreground", "Guide"),
                      Badge({.variant = BadgeVariant::Outline}, "Ready")),
           ItemContent({}, ItemTitle({}, "Keyboard map"),
                       ItemDescription({}, "Default bindings and chords."))));
}
```

Lays out two outlined `Item` cards in a two-column `ItemGroup` grid
(`"grid grid-cols-2 gap-3"`), each using `ItemHeader` to place a category
label and `Badge` across the full top edge above `ItemContent`.

```cpp
template<typename... C> Node* ItemFooter(const ItemPartProps& p, C&&... children);
```

Full-width footer strip (`<div data-slot="item-footer">`, `flex basis-full
items-center justify-between gap-3`). Like `ItemHeader`, `basis-full` wraps
it onto its own line below the main row for timestamps, status summaries,
metadata pairs, or secondary action links.

Example (`ItemFooter.inc`):

```cpp
#include "ui/components/button.h"
#include "ui/components/item.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return Item({.variant = ItemVariant::Outline},
      ItemMedia({.variant = ItemMediaVariant::Icon}, icon("", icons::Clock)),
      ItemContent({}, ItemTitle({}, "Nightly backup"),
                  ItemDescription({}, "Encrypted snapshot stored locally.")),
      ItemFooter({.classes = "border-t pt-2.5 text-xs text-muted-foreground"},
                 el(Tag::Span, "", "Last run 02:00 UTC"),
                 Button({.variant = ButtonVariant::Link, .size = ButtonSize::Sm, .classes = "h-auto p-0"},
                        "Run now")));
}
```

Adds an `ItemFooter` with a top hairline (`"border-t pt-2.5"`) below the
main `Nightly backup` row, spreading `"Last run 02:00 UTC"` and a `"Run now"`
link `Button` cleanly across the full row width.
