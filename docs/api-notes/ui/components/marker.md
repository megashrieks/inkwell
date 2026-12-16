Inline notes and timeline dividers for conversation feeds and activity logs:
for example, a date rule between messages, a deployment note or a pinned status
line. `Marker` (or `MarkerAs` when a specific HTML tag is needed) builds the
row, with an optional `MarkerIcon` and a `MarkerContent` text span inside it.

All four builders are plain functions that return their `Node*` immediately
without `component`. Every marker renders in muted 14 px text (`text-sm
text-muted-foreground`) with an 8 px gap between children (`gap-2`), and sets
the named group `group/marker` plus `data-variant` so `MarkerContent` can adapt
automatically to the chosen `MarkerVariant`. Examples below pair markers with
`div`, `el` and `icon` (from `ui/icons.h`).

## MarkerVariant

Selects how a `Marker` separates itself from surrounding items:

| Variant | Looks like | Use it for |
|---|---|---|
| `Default` | A plain muted flex row with no rule or border | Inline system events and status notes |
| `Separator` | Attaches 1 px `bg-border` `before:` and `after:` hairline classes (with 4 px extra margin beyond the 8 px gap); layout and paint do not currently generate `::before`/`::after` boxes, so content renders left-aligned without flanking rules unless explicit dividers or alignment classes are added | Date stamps such as Today or Unread messages |
| `Border` | A muted row with a 1 px bottom border (`border-b border-border`) and 8 px bottom padding (`pb-2`) | Section headings or summary notes above a group |

`Count` is the number of variants (3), not a visual option; pass `Default`,
`Separator` or `Border`.

## type_MarkerVariant.inc

Passes `MarkerVariant::Separator` to `marker_classes` to fetch the compile-time
class string combining `kMarkerBase` with the flanking `before:` and `after:`
1 px border rules so a custom element can wear the separator style directly.

## MarkerProps

Configuration struct for `Marker` and `MarkerAs`:

- `variant`: visual style from `MarkerVariant`; defaults to
  `MarkerVariant::Default`.
- `classes`: utility classes merged last over `marker_classes(p.variant)` via
  `detail::merge` (for example extra vertical margins or text alignment).

## type_MarkerProps.inc alt="Three muted timeline markers stacked vertically: a circle-check icon beside Build 204 deployed to staging, a plain left-aligned Today label, and a clock icon beside Thread archived after 7 days of inactivity above a thin bottom border"

Stacks all three `MarkerVariant` looks inside a 320 px (`w-80`) column: a
`Default` deployment note with `icons::CircleCheck`, a `Separator` date label
(`Today`; `kMarkerVariants[1]` attaches `before:` and `after:` hairline classes,
but layout and paint do not currently generate `::before`/`::after` boxes, so
`Today` renders left-aligned without flanking rules), and a `Border` archive
note with `icons::Clock` over a bottom rule.

## marker_classes

`constexpr` lookup returning the full utility class string for a
`MarkerVariant`, prebuilt at compile time in `kMarkerClasses` via
`class_literals::variants<kMarkerBase, kMarkerVariants>()`. Includes the named
group `group/marker`, muted 14 px flex layout, 16 px default icon sizing
(`[&_svg:not([class*='size-'])]:size-4`) and anchor styling (`[a]:underline
[a]:underline-offset-3 [a]:hover:text-foreground`, applied when the marker
itself is rendered as `Tag::A`). Pass `Default`, `Separator` or `Border`, not
`Count`.

## MarkerAs

Builds `<tag data-slot="marker" data-variant="...">` for any `Tag` (`Tag::Div`,
`Tag::Li`, `Tag::P`, `Tag::A`, etc.), merging `p.classes` over
`marker_classes(p.variant)`. Emits `data-variant` as `"default"`, `"separator"`
or `"border"`. When rendered as `Tag::A`, `kMarkerBase`'s `[a]:` rules
automatically underline the marker 3 px below the baseline and shift it to
`text-foreground` on hover.

## MarkerAs.inc alt="Two muted timeline rows stacked vertically inside a list: a pin icon beside Pinned by Priya at 09:15, and an underlined link row with a link icon beside Jump to the release checklist above a thin bottom border"

Uses `MarkerAs` inside an unstyled `Tag::Ul` list: the first row renders as a
`Tag::Li` item with `icons::Pin`, and the second renders as a `Tag::A` link
inside a list item with `MarkerVariant::Border` and `href="#checklist"`, picking
up `kMarkerBase`'s underline styling automatically.

## Marker

Shorthand `Marker(p, children...)` that forwards directly to
`MarkerAs(Tag::Div, p, children...)`. Use it when a plain `<div>` container
fits the surrounding layout.

## MarkerPartProps

Props shared by `MarkerIcon` and `MarkerContent`. Its single `classes` field
(default empty) appends utility classes after the part's built-in sizing or
wrapping classes so yours win on conflict. Pass `{}` for defaults or
`{.classes = "..."}` to override color or spacing.

## MarkerIcon

Builds `<span data-slot="marker-icon" aria-hidden="true">` with `size-4
shrink-0 [&_svg:not([class*='size-'])]:size-4` merged with `p.classes`. Sizes
any bare icon child to 16 px without shrinking in flex rows, and marks the icon
decorative for assistive technology via `aria-hidden="true"`.

## MarkerIcon.inc alt="Two muted status markers stacked vertically: a gray lock icon beside End-to-end encryption turned on, and a green shield-check icon beside All status checks passed"

Pairs `MarkerIcon` with two icons from `ui/icons.h`: a default muted
`icons::Lock` icon on the first line, and an `icons::ShieldCheck` tinted with
`{.classes = "text-primary-text"}` on the second.

## MarkerContent

Builds `<span data-slot="marker-content">` with `min-w-0 wrap-break-word`,
`group-data-[variant=separator]/marker:flex-none`,
`group-data-[variant=separator]/marker:text-center` and direct-child link rules
(`*:[a]:underline *:[a]:underline-offset-3 *:[a]:hover:text-foreground`),
merged with `p.classes`. Inside a `MarkerVariant::Separator` marker, `flex-none`
and `text-center` size the span to its natural width for flanking `before:` and
`after:` hairlines (because layout and paint do not currently generate
`::before`/`::after` boxes, the span renders left-aligned without flanking
rules today).

## MarkerContent.inc alt="Two stacked muted marker rows inside a 320 px column: an info icon beside Release notes, published for v2.4. with Release notes underlined above a bottom border, and an info icon beside a wrapped two-line sync status note"

Demonstrates both inline link styling and word wrapping in `MarkerContent` inside a 320 px (`w-80`) column: the first `MarkerVariant::Border` row underlines its direct `Tag::A` child (`Release notes`) via `*:[a]:`, while the second row wraps a long unspaced archive token cleanly across two lines via `min-w-0 wrap-break-word`.
