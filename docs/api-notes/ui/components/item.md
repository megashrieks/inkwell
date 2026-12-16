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

## ItemVariant

Visual treatment for an `Item` or `ItemAs` row (written to `data-variant`):

- `Default` (`"default"`): unbordered row with a transparent 2 px leading
  rule (`border-s-2 border-transparent`).
- `Outline` (`"outline"`): 1 px `border-border` frame accented by a 2 px
  primary leading rule (`border-s-2 border-s-primary`).
- `Muted` (`"muted"`): subdued `bg-muted text-muted-foreground` fill with a
  transparent 2 px leading rule.
- `Count`: sentinel enumerator (`3`) sizing internal class tables; not a
  valid variant.

## ItemSize

Padding and spacing density for an item row (written to `data-size`):

- `Default` (`"default"`): 12 px gap (`gap-3`), 16 px horizontal padding
  (`px-4`), and 12 px vertical padding (`py-3`).
- `Sm` (`"sm"`): compact 8 px gap (`gap-2`), 12 px horizontal padding
  (`px-3`), and 6 px vertical padding (`py-1.5`), keeping media and action
  targets full size.
- `Count`: sentinel enumerator (`2`) sizing internal class tables; not a
  valid size.

## type_ItemVariant.inc

Calls `item_classes(ItemVariant::Outline, ItemSize::Sm)` at compile time or
runtime to fetch the merged utility string for a compact outlined item row
without constructing a node. Useful when attaching item styling to a custom
element or inspecting the resolved class string.

## ItemMediaVariant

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

## type_ItemMediaVariant.inc

Calls `item_media_classes(ItemMediaVariant::Icon)` to retrieve the merged
utility string for the circular 36 px icon badge style, useful when building
a custom element that matches `ItemMedia` without creating a separate media
wrapper node.

## item_classes

Returns the `constexpr Str` combining `kItemBase` (6 px corners, `flex-wrap`,
focus-visible ring, and `[a]:hover:bg-accent` hover highlight for anchor
rows), `kItemVariants[variant]`, and `kItemSizes[size]`. Both indices must be
valid enumerators strictly less than `Count`.

## item_media_classes

Returns the `constexpr Str` combining `kItemMediaBase` (`flex shrink-0
items-center justify-center gap-1.5`, with `pointer-events-none` on nested
SVG icons) and `kItemMediaVariants[variant]`. Pass `Default`, `Icon`, or
`Image` (strictly less than `ItemMediaVariant::Count`).

## ItemPartProps

Props shared by `ItemGroup`, `ItemSeparator`, `ItemContent`, `ItemTitle`,
`ItemDescription`, `ItemActions`, `ItemHeader`, and `ItemFooter`. Its single
`classes` field (default empty) appends utility classes after each part's
built-in styles so yours win on conflict. Pass `{}` for defaults or
`{.classes = "..."}` to customize alignment, grids, or borders.

## ItemGroup

Vertical list container (`<div role="list" data-slot="item-group">`, named
`group/item-group`, `flex flex-col gap-1`). Walks its children (recursing
into `fragment` results from `repeat`): `Item` divs get
`role="listitem"` directly, `ItemSeparator` children stay unwrapped, and any
other element (including `ItemAs` with `Tag::A`) is wrapped in a `contents`
`role="listitem"` div (preserving its reconciliation key) so semantic roles
stay intact.

## ItemGroup.inc alt="Three contact rows stacked in a list with hairline separators between them: Nora Kim (nora@example.com), Devon Park (devon@example.com), and Tessa Reid (tessa@example.com), each with a circular user icon on the left and a plus icon button on the right" width=380

Builds a three-row directory inside `ItemGroup` using `repeat` and
`fragment`: each entry combines `Item`, circular `ItemMediaVariant::Icon`
(`icons::User`), `ItemContent`, and a ghost `Button` (`icons::Plus`) inside
`ItemActions`, separated by `ItemSeparator` between adjacent entries.

## ItemSeparator

Horizontal hairline divider (`data-slot="item-separator"`) delegating to
`Separator({.classes = ...})` (`ui/components/layout.h`, decorative
`role="none"` by default) with `my-0 opacity-75`. `ItemGroup` recognizes its
`data-slot` value and leaves it unwrapped outside `role="listitem"`.

## ItemSeparator.inc alt="Three compact unbordered navigation rows separated by subtle horizontal hairlines: All notes (128), Starred (14), and Archive (42), each with a muted leading icon and right-aligned count" width=380

Places `ItemSeparator` between three compact `ItemSize::Sm` rows (`All notes`,
`Starred`, `Archive`) inside an `ItemGroup`, separating rows with horizontal
hairlines while keeping right-aligned counts aligned and dividers outside
listitem semantics.

## ItemProps

Configuration for `Item` and `ItemAs`:

- `variant` (`ItemVariant`, default `ItemVariant::Default`): selects unbordered
  `Default`, primary-ruled `Outline`, or subdued `Muted` surface styling.
- `size` (`ItemSize`, default `ItemSize::Default`): selects standard padding
  (`px-4 py-3`, 12 px gap) or compact `ItemSize::Sm` (`px-3 py-1.5`, 8 px gap).
- `classes` (`Str`, default empty): extra utility classes merged last after
  `item_classes(variant, size)`.

## ItemAs

Renders an item row with an explicit element `Tag` (such as `Tag::A` or
`Tag::Button`), taking `tag`, `ItemProps`, and children. It applies
`item_classes(p.variant, p.size)` plus `data-slot="item"`, `data-variant`,
and `data-size`. When `tag` is `Tag::A`, `kItemBase`'s
`[a]:hover:bg-accent [a]:hover:text-accent-foreground` classes highlight the
whole row on pointer hover; inside `ItemGroup`, non-`Div` items are wrapped
in a `contents` `role="listitem"` container automatically.

## ItemAs.inc alt="Two compact outlined link rows stacked vertically: Release notes v2.4 on top highlighted with the accent hover background and a primary badge-check icon, and Keyboard shortcuts below in its resting state with an external-link icon, both ending with a right chevron" hover=#item-link width=380

Renders two link rows with `ItemAs(Tag::A, {...}, ...)` and
`->attr("href", ...)`: hovering the top link (`#item-link`) activates the
built-in `[a]:hover` accent background and foreground contrast while the
second link stays at rest.

## Item

Renders a `Tag::Div` item row by delegating to `ItemAs(Tag::Div, p, ...)`.
Pass `{}` for an unbordered `Default` row, or set any combination of
`ItemProps::variant` (`Default`, `Outline`, `Muted`), `ItemProps::size`
(`Default`, `Sm`), and `ItemProps::classes`.

## Item.inc alt="Three full-size item rows stacked vertically showing each ItemVariant: Default variant (no border), Outline variant (thin border with a 2 px primary accent line along the left edge), and Muted variant (tinted muted background), each with a title, description, and an Open outline button on the right" width=400

Compares all three `ItemVariant` values (`Default`, `Outline`, `Muted`) at
`ItemSize::Default` inside an `ItemGroup`, contrasting the unbordered default
surface, the primary-ruled outline border, and the muted surface fill with a
trailing `"Open"` button on every row.

## ItemMediaProps

Configuration for `ItemMedia`:

- `variant` (`ItemMediaVariant`, default `ItemMediaVariant::Default`): selects
  unboxed `Default` (for bare icons or an `Avatar`), 36 px circular `Icon`
  badge, or 44 px rounded-square `Image` thumbnail container.
- `classes` (`Str`, default empty): extra utility classes merged last after
  `item_media_classes(variant)`.

## ItemMedia

Leading media slot (`<div data-slot="item-media" data-variant="...">`,
`shrink-0`) taking `ItemMediaProps` and children. Pass `{}` for an
unboxed slot (such as an `Avatar` or bare icon) or set `.variant` to `Icon`
or `Image`. Child SVGs get `pointer-events-none` so clicks pass through to
interactive link or button rows.

## ItemMedia.inc alt="Three outlined item rows demonstrating each ItemMediaVariant: Default media with a bare primary bell icon, Icon media with a 36 px circular secondary badge holding a folder icon, and Image media with a 44 px rounded-square tinted thumbnail holding a document icon" width=400

Compares all three `ItemMediaVariant` styles in a vertical stack: bare `Default`
media inheriting color, the 36 px circular `Icon` badge, and the 44 px
rounded `Image` thumbnail frame (which crops `<img>` children with
`object-cover`).

## ItemContent

Main text column (`<div data-slot="item-content">`, `flex min-w-0 flex-1
flex-col gap-0.5`). When two `ItemContent` elements sit adjacent inside one
`Item`, `[&+[data-slot=item-content]]:flex-none` automatically shrinks the
second column to its intrinsic width so right-aligned metadata columns do not
steal space from the primary title and description.

## ItemContent.inc alt="An outlined item row with an archive icon badge on the left, a stretching main content column showing Release 2.4 archive and Build artifacts and checksums., and a right-aligned second content column hugging 48.2 MB over Jun 8" width=400

Places two `ItemContent` columns side by side inside one `Item`: the first
stretches (`flex-1 min-w-0`) for the archive title and summary, while the
adjacent second `ItemContent` (`"items-end"`) automatically collapses to
`flex-none` for `"48.2 MB"` and `"Jun 8"`.

## ItemTitle

Row heading (`<div data-slot="item-title">`, `flex w-fit items-center gap-1.5
text-sm leading-tight font-semibold`, 14 px semibold with 1.25 line height).
Because it is a flex row with a 6 px gap, inline badges or status icons can
be passed directly as additional children beside the title text.

## ItemTitle.inc alt="An outlined item row with a circular settings icon badge on the left, and Workspace sync paired inline with a muted Beta badge above Mirrors local folders across devices." width=380

Passes a secondary `Badge` (`BadgeVariant::Secondary`, `"Beta"`) directly
inside `ItemTitle` next to `"Workspace sync"`, leveraging its inline flex
layout and 6 px gap above the `ItemDescription` below.

## ItemDescription

Secondary paragraph (`<p data-slot="item-description">`, `line-clamp-2
text-sm leading-snug text-muted-foreground`, 1.375 line height). Direct
`<a>` children are automatically underlined (`underline-offset-2`) and shift
to `text-primary-text` on hover. Because child text nodes do not inherit `line-clamp-2`
from `<p>` in the cascade, wrap multi-line copy in `txt("line-clamp-2",
...)` when you want two-line clamping.

## ItemDescription.inc alt="Two outlined item rows stacked vertically: Clamped summary with a two-line muted description clipped with an ellipsis, and Inline link with underlined Retention policy followed by , updated monthly. on the same line" width=380

Demonstrates both `ItemDescription` patterns inside an `ItemGroup`: passing
`txt("line-clamp-2", ...)` to clamp multi-sentence copy at two lines with
an ellipsis, and styling a direct `Tag::A` child (`el`) with the built-in
underlined link treatment.

## ItemActions

Trailing non-shrinking action container (`<div data-slot="item-actions">`,
`flex shrink-0 items-center gap-1.5`) aligned vertically with the row's
content. Holds buttons, icon actions, counts, or navigation chevrons without
compressing when `ItemContent` wraps across lines.

## ItemActions.inc alt="An outlined item row showing Export bundle and JSON snapshot of 142 notes. on the left, and a ghost download icon button next to an outline Share button on the right" width=400

Places two trailing controls inside `ItemActions`: a ghost `IconSm` download
button (`icons::Download` with `aria-label`) beside an outline `Sm` `"Share"`
button, keeping both action targets aligned and unshrunk at the trailing edge.

## ItemHeader

Full-width header strip (`<div data-slot="item-header">`, `flex basis-full
items-center justify-between gap-3`). Because `Item` uses `flex-wrap`,
`basis-full` forces `ItemHeader` onto its own line spanning the entire row
above media, content, and actions, which works well for card grids.

## ItemHeader.inc alt="Two outlined item cards side by side in a two-column grid: the left card has a top header row with Template on the left and a secondary Draft badge on the right above Release checklist and Pre-flight tasks for each cut.; the right card has Guide and an outline Ready badge above Keyboard map and Default bindings and chords." width=440

Lays out two outlined `Item` cards in a two-column `ItemGroup` grid
(`"grid grid-cols-2 gap-3"`), each using `ItemHeader` to place a category
label and `Badge` across the full top edge above `ItemContent`.

## ItemFooter

Full-width footer strip (`<div data-slot="item-footer">`, `flex basis-full
items-center justify-between gap-3`). Like `ItemHeader`, `basis-full` wraps
it onto its own line below the main row for timestamps, status summaries,
metadata pairs, or secondary action links.

## ItemFooter.inc alt="An outlined item row with a circular clock icon badge beside Nightly backup and Encrypted snapshot stored locally., separated by a top hairline from a full-width footer showing Last run 02:00 UTC on the left and a Run now link button on the right" width=400

Adds an `ItemFooter` with a top hairline (`"border-t pt-2.5"`) below the
main `Nightly backup` row, spreading `"Last run 02:00 UTC"` and a `"Run now"`
link `Button` cleanly across the full row width.
